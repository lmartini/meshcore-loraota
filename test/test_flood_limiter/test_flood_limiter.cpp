#include <gtest/gtest.h>
#include <helpers/FloodLimiter.h>
#include <helpers/RouteCache.h>
#include <deque>
#include <string>

namespace {
class Flood : public testing::Test {
protected:
  mesh::FloodLimiter limiter;
  uint8_t limit = 0;
  unsigned writes = 0;
  bool writable = true;

  std::string cli(const char* cmd, bool admin=true) {
    char reply[128] = {};
    EXPECT_TRUE(limiter.command(mesh::RouteCache::arguments(cmd),reply,admin,limit,
        [this]() { ++writes; return writable; }));
    return reply;
  }
  mesh::Packet packet(uint8_t src, int type=PAYLOAD_TYPE_REQ, int route=ROUTE_TYPE_FLOOD) {
    mesh::Packet p;
    p.header = (type << PH_TYPE_SHIFT) | route;
    p.payload_len = 104;
    memset(p.payload,0,p.payload_len);
    p.payload[type==PAYLOAD_TYPE_ADVERT ? 0 : 1] = src;
    return p;
  }
};

TEST_F(Flood, CommandsAndSaveFailure) {
  EXPECT_EQ(cli("ar flood 4",false),"ERR admin only");
  EXPECT_EQ(cli("autoroute flood",false),"ERR admin only");
  EXPECT_NE(cli("autoroute flood").find("0/10s"),std::string::npos);
  for (auto cmd : {"ar flood -1","ar flood 12a","autoroute flood 256",
                   "ar flood 4294967297","ar flood 1 2","ar flood +1"}) {
    EXPECT_EQ(cli(cmd),"ERR autoroute flood [0-255]");
  }
  EXPECT_EQ(writes,0u);
  EXPECT_EQ(cli("autoroute flood 1"),"OK autoroute flood 1/10s");
  ASSERT_TRUE(limiter.allow(packet(42),100,limit));
  EXPECT_EQ(cli("ar flood  1 "),"OK autoroute flood 1/10s");
  EXPECT_EQ(writes,1u);
  EXPECT_FALSE(limiter.allow(packet(42),101,limit));
  writable=false;
  EXPECT_EQ(cli("ar flood 0"),"ERR saving flood limit");
  EXPECT_EQ(limit,1);
  EXPECT_FALSE(limiter.allow(packet(42),102,limit));
  writable=true;
  EXPECT_EQ(cli("ar flood 0"),"OK autoroute flood off");
  EXPECT_TRUE(limiter.allow(packet(42),103,limit));
  EXPECT_EQ(cli("ar flood 1"),"OK autoroute flood 1/10s");
  EXPECT_TRUE(limiter.allow(packet(42),104,limit));
  EXPECT_EQ(cli("ar flood"),"autoroute flood 1/10s pass=2 drop=2 unknown=0 overflow=0");
  EXPECT_EQ(cli("autoroute flood 255"),"OK autoroute flood 255/10s");
  EXPECT_EQ(cli("ar flood"),cli("autoroute flood"));
  EXPECT_EQ(mesh::RouteCache::arguments("route flood 3"),nullptr);
  EXPECT_FALSE(mesh::RouteCache::isReadCommand("route flood"));
  EXPECT_TRUE(mesh::RouteCache::isReadCommand("ar flood"));
  EXPECT_TRUE(mesh::RouteCache::isReadCommand("autoroute flood"));
  EXPECT_FALSE(mesh::RouteCache::isReadCommand("ar flood 1"));
}

TEST_F(Flood, SlidingWindowAndClockWrap) {
  for (uint32_t t : {0u,64000u,0xfffffff0u}) {
    mesh::FloodLimiter f;
    auto a=packet(0);
    EXPECT_TRUE(f.allow(a,t,2));
    EXPECT_TRUE(f.allow(a,t+9999,2));
    EXPECT_FALSE(f.allow(a,t+9999,2));
    EXPECT_TRUE(f.allow(a,t+10000,2));
    EXPECT_FALSE(f.allow(a,t+10001,2));
    EXPECT_FALSE(f.allow(a,t+19998,2));
    EXPECT_TRUE(f.allow(a,t+19999,2));
    EXPECT_TRUE(f.allow(a,t+19999+65536,2));
  }
}

TEST_F(Flood, SourceIndependentOfPathDestinationAndScope) {
  ASSERT_TRUE(limiter.allow(packet(42),0,1));
  for (int type : {PAYLOAD_TYPE_REQ,PAYLOAD_TYPE_RESPONSE,PAYLOAD_TYPE_PATH,
                   PAYLOAD_TYPE_TXT_MSG,PAYLOAD_TYPE_ADVERT,PAYLOAD_TYPE_ANON_REQ}) {
    auto p=packet(42,type,ROUTE_TYPE_TRANSPORT_FLOOD);
    p.path_len=1;
    p.path[0]=type;
    if (type!=PAYLOAD_TYPE_ADVERT) p.payload[0]=uint8_t(type+1);
    EXPECT_FALSE(limiter.allow(p,1,1));
    EXPECT_TRUE(limiter.allow(packet(type,type),1,1));
  }
  EXPECT_TRUE(limiter.allow(packet(255),1,1));
  EXPECT_FALSE(limiter.allow(packet(255),2,1));
}

TEST_F(Flood, UnattributedDirectAndDisabledDoNotSpendQuota) {
  for (int type : {PAYLOAD_TYPE_GRP_TXT,PAYLOAD_TYPE_GRP_DATA,PAYLOAD_TYPE_ACK,PAYLOAD_TYPE_MULTIPART})
    EXPECT_TRUE(limiter.allow(packet(0,type),1,1));
  auto p=packet(0);
  p.payload_len=1;
  EXPECT_TRUE(limiter.allow(p,1,1));
  for (int route : {ROUTE_TYPE_DIRECT,ROUTE_TYPE_TRANSPORT_DIRECT})
    EXPECT_TRUE(limiter.allow(packet(0,PAYLOAD_TYPE_REQ,route),1,1));
  EXPECT_TRUE(limiter.allow(packet(0),1,0));
  EXPECT_TRUE(limiter.allow(packet(0),1,1));
  EXPECT_FALSE(limiter.allow(packet(0),1,1));
  EXPECT_NE(cli("ar flood").find("pass=1 drop=1 unknown=5"),std::string::npos);
}

TEST_F(Flood, AllSourceIdsRetainTheirQuotaWhenHistoryIsFull) {
  for (int id=0; id<256; ++id) EXPECT_TRUE(limiter.allow(packet(id),100,1));
  for (int id=0; id<256; ++id) EXPECT_FALSE(limiter.allow(packet(id),10099,1));
  EXPECT_NE(cli("ar flood").find("overflow=128"),std::string::npos);
  for (int id=0; id<128; ++id) EXPECT_TRUE(limiter.allow(packet(id),10100,1));
  // Only the 128 spill admissions use coarse expiration.
  for (int id=128; id<256; ++id) EXPECT_FALSE(limiter.allow(packet(id),20099,1));
  for (int id=128; id<256; ++id) EXPECT_TRUE(limiter.allow(packet(id),20100,1));
}

TEST_F(Flood, SustainedOverflowNeverAdmitsMoreThanConfigured) {
  std::deque<uint32_t> h[16];
  uint32_t now=0xffff1000;
  for (unsigned i=0; i<60000; ++i) {
    now+=3;
    auto id=i%16;
    auto& q=h[id];
    while (!q.empty() && now-q.front()>=10000) q.pop_front();
    if (limiter.allow(packet(id),now,40)) {
      ASSERT_LT(q.size(),40u);
      q.push_back(now);
    }
  }
  EXPECT_EQ(cli("ar flood").find("overflow=0"),std::string::npos);
  for (int i=0;i<255;++i) EXPECT_TRUE(limiter.allow(packet(7),now+10000,255));
  EXPECT_FALSE(limiter.allow(packet(7),now+10000,255));
}

TEST_F(Flood, RollingWindowMatchesReferenceAcrossRingWraps) {
  std::deque<uint32_t> history[8];
  uint32_t now=0xfffff000;
  for (unsigned i=0;i<10000;++i) {
    now+=90+(i%37);
    unsigned id=(i*i+5*i+3)%8;
    auto& h=history[id];
    while (!h.empty() && now-h.front()>=10000) h.pop_front();
    bool expected=h.size()<12;
    ASSERT_EQ(limiter.allow(packet(id),now,12),expected) << i;
    if (expected) h.push_back(now);
  }
}
}

int main(int argc,char** argv) {
  testing::InitGoogleTest(&argc,argv);
  return RUN_ALL_TESTS();
}
