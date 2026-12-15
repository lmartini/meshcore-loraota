#include <gtest/gtest.h>
#include <helpers/RouteCache.h>
#include <helpers/SimpleMeshTables.h>

using mesh::RouteCache;

namespace {
struct Contact {
  struct { uint8_t pub_key[32] = {0x12,0x34}; } id;
  uint8_t out_path_len = 1, out_path[64] = {0xAB};
};
class Routes : public testing::Test {
protected:
  RouteCache cache;
  Contact c;
  uint8_t* key = c.id.pub_key;
  int writes = 0, changes = 0;
  bool writable = true;
  std::string command(const char* input, bool admin=true) {
    char text[128] = {};
    EXPECT_TRUE(cache.command(input,text,admin,100,1,[this](int){return &c;},
        [this](bool) { ++writes; return writable; }));
    return text;
  }
  mesh::Packet packet(uint8_t n=3, int snr=5) {
    mesh::Packet p;
    p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_REQ << PH_TYPE_SHIFT);
    p.payload_len = 20;
    memset(p.payload,0x31,sizeof(p.payload));
    p.path_len = n;
    memset(p.path,n,sizeof(p.path));
    p._snr = snr*4;
    return p;
  }
  void tick(uint32_t now) {
    cache.tick(now,[this](const uint8_t* k) { return memcmp(k,key,32) ? nullptr : &c; },
        [this](Contact&){ ++changes; });
  }
  void miss(uint32_t now) {
    cache.track(c,RouteCache::MSG_ACK,now,now,10);
    tick(now+10);
  }
};

TEST_F(Routes, StatusStartsWithSavedRouteEvenWhenDisabled) {
  EXPECT_NE(command("autoroute status").find("autoroute off rows=1"),std::string::npos);
  EXPECT_NE(command("autoroute status 1").find("TX 1x1 AB"),std::string::npos);
  EXPECT_EQ(command("autoroute status 2"),"ERR no such route");
  EXPECT_EQ(command("autoroute on",false),"ERR admin only");
  EXPECT_EQ(writes,0);
  writable = false;
  EXPECT_EQ(command("autoroute on"),"ERR saving autoroute setting");
  EXPECT_FALSE(cache.enabled);
  writable = true;
  EXPECT_EQ(command("autoroute on"),"OK autoroute on");
  EXPECT_EQ(command("autoroute on"),"OK autoroute on");
  EXPECT_EQ(writes,2);
  EXPECT_EQ(command("autoroute off"),"OK autoroute off");
}

TEST_F(Routes, AliasSharesStateStatsPermissionsAndPaging) {
  EXPECT_EQ(command("ar on",false),"ERR admin only");
  EXPECT_EQ(command("ar on"),"OK autoroute on");
  EXPECT_EQ(command("ar status"),command("autoroute status"));
  EXPECT_EQ(command("ar stats"),command("autoroute stats"));
  EXPECT_EQ(command("autoroute off"),"OK autoroute off");
  c.out_path_len=0x60;
  EXPECT_EQ(command("ar status 1 2"),command("autoroute status 1 2"));
  EXPECT_EQ(command("ar off"),"OK autoroute off");
  EXPECT_EQ(writes,2);
}

TEST_F(Routes, RecognizeOnlySupportedReadCommands) {
  EXPECT_TRUE(RouteCache::isReadCommand("ar stats"));
  EXPECT_FALSE(RouteCache::isReadCommand("ar cost"));
  EXPECT_TRUE(RouteCache::isReadCommand("autoroute status 2 2"));
  EXPECT_TRUE(RouteCache::isReadCommand("ar status"));
  EXPECT_FALSE(RouteCache::isReadCommand("ar statusx"));
  EXPECT_FALSE(RouteCache::isReadCommand("ar on"));
  EXPECT_FALSE(RouteCache::isReadCommand("autoroute cost"));
  EXPECT_EQ(RouteCache::arguments("route status"),nullptr);
  EXPECT_EQ(RouteCache::arguments("area status"),nullptr);
  EXPECT_EQ(command("ar cost"),command("autoroute cost"));
  EXPECT_EQ(command("ar cost").find("cost"),std::string::npos);
  EXPECT_EQ(command("ar cost").find("Use autoroute"),0u);
}

TEST_F(Routes, PassiveModeCountsImprovementsButDoesNotHoldSwitchOrModify) {
  auto a=packet(), b=packet(1);
  EXPECT_FALSE(cache.begin(&a,key,0,true));
  cache.duplicate(b,10);
  EXPECT_EQ(cache.stats.improved,1u);
  EXPECT_EQ(a.path_len,3);
  EXPECT_FALSE(cache.pending());
  miss(20); miss(40);
  EXPECT_EQ(c.out_path_len,1);
  EXPECT_EQ(changes,0);
  EXPECT_NE(command("autoroute status").find("rows=3"),std::string::npos);
  EXPECT_NE(command("autoroute status 2").find("RX"),std::string::npos);
  EXPECT_NE(command("autoroute stats").find("miss=2"),std::string::npos);
}

TEST_F(Routes, ScopeWidthPayloadAndWindowMustMatch) {
  cache.set(true);
  auto a=packet(0x43), b=packet(0x41);
  a.header = b.header = ROUTE_TYPE_TRANSPORT_FLOOD | (PAYLOAD_TYPE_REQ<<PH_TYPE_SHIFT);
  a.transport_codes[0] = 1; a.transport_codes[1] = 0;
  b.transport_codes[0] = 2; b.transport_codes[1] = 0;
  ASSERT_TRUE(cache.begin(&a,key,0xfffffff0u,true));
  cache.duplicate(b,10);
  b.transport_codes[0]=1; b.payload[5]++;
  cache.duplicate(b,20);
  b.payload[5]--; b.path_len=1;
  cache.duplicate(b,30);
  EXPECT_EQ(cache.stats.duplicates,0u);
  b.path_len=0x41;
  cache.duplicate(b,40);
  EXPECT_EQ(a.path_len,0x41);
  EXPECT_EQ(a.path[1],0x41);
  b.path_len=0x40;
  cache.duplicate(b,1600);
  EXPECT_EQ(a.path_len,0x41);
  EXPECT_TRUE(cache.resume(&a));
  EXPECT_FALSE(cache.resume(&a));
}

TEST_F(Routes, SnrAndHopOrderingAndBoundedPool) {
  cache.set(true);
  auto a=packet(3,2), b=packet(1,-10), d=packet(2,0), e=packet(2,7);
  ASSERT_TRUE(cache.begin(&a,key,0,true));
  cache.duplicate(b,20);
  EXPECT_EQ(a.path_len,3);
  cache.duplicate(d,30);
  cache.duplicate(e,40);
  EXPECT_EQ(a.path_len,2); EXPECT_EQ(a._snr,28);
  EXPECT_TRUE(cache.begin(&b,key,50,true));
  EXPECT_FALSE(cache.begin(&d,key,60,true));
  EXPECT_EQ(cache.stats.busy,1u);
  ASSERT_TRUE(cache.resume(&a));
  ASSERT_TRUE(cache.resume(&b));
  EXPECT_FALSE(cache.begin(&e,key,70,false));
  auto z=packet(0);
  EXPECT_FALSE(cache.begin(&z,key,80,true));
}

TEST_F(Routes, TwoMissesUseOnlyConfirmedDirectionAndSuccessResetsCount) {
  cache.set(true);
  uint8_t alt[]={0x34,0x56};
  cache.learn(key,alt,0x41,0);
  miss(10);
  cache.track(c,RouteCache::MSG_ACK,17,30,10);
  cache.success(RouteCache::MSG_ACK,17,key);
  tick(40);
  miss(60);
  EXPECT_EQ(changes,0);
  miss(80);
  EXPECT_EQ(changes,1);
  EXPECT_EQ(c.out_path_len,0x41);
  EXPECT_EQ(memcmp(c.out_path,alt,2),0);
  miss(100); miss(120);
  EXPECT_EQ(c.out_path_len,0xFF);
}

TEST_F(Routes, ExpiredOrInboundCandidateNeverReversedForFailover) {
  cache.set(true);
  uint8_t alt[]={0xCC};
  cache.learn(key,alt,1,0);
  auto a=packet(1);
  cache.begin(&a,key,RouteCache::FRESH,false);
  miss(RouteCache::FRESH+100); miss(RouteCache::FRESH+120);
  EXPECT_EQ(c.out_path_len,0xFF);
}

TEST_F(Routes, LateTimeoutCannotInvalidateNewPathOrDeletedContact) {
  cache.set(true);
  miss(0);
  cache.track(c,RouteCache::REQ_REPLY,123,50,10);
  c.out_path[0]=0xAA;
  tick(60);
  EXPECT_EQ(changes,0);
  miss(70);
  cache.track(c,RouteCache::REQ_REPLY,124,90,10);
  cache.cancel(key);
  tick(101);
  EXPECT_EQ(changes,0);
}

TEST_F(Routes, MaxEncodedRoutePagesAndZeroHop) {
  c.out_path_len=0x60;
  memset(c.out_path,0xCD,64);
  EXPECT_NE(command("autoroute status 1 3").find(std::string("CDCDCDCDCDCDCDCDCDCDCDCDCDCDCDCD")),std::string::npos);
  EXPECT_EQ(command("autoroute status 1 4"),"ERR autoroute status [index [page]]");
  c.out_path_len=0x80;
  EXPECT_NE(command("autoroute status 1").find("zero-hop"),std::string::npos);
}
}
int main(int argc,char** argv) {
  testing::InitGoogleTest(&argc,argv);
  return RUN_ALL_TESTS();
}
