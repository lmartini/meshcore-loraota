#include <gtest/gtest.h>
#include <helpers/TransitRoutes.h>

namespace {
struct Queue : public mesh::PacketManager {
  mesh::Packet pkt;
  bool queued = true;
  mesh::Packet* allocNew() override { ADD_FAILURE(); return nullptr; }
  void free(mesh::Packet*) override { ADD_FAILURE(); }
  void queueOutbound(mesh::Packet*,uint8_t,uint32_t) override { ADD_FAILURE(); }
  mesh::Packet* getNextOutbound(uint32_t) override { ADD_FAILURE(); return nullptr; }
  int getOutboundCount(uint32_t) const override { return 0; }
  int getOutboundTotal() const override { return queued ? 1 : 0; }
  int getFreeCount() const override { return 0; }
  mesh::Packet* getOutboundByIdx(int i) override { return queued && !i ? &pkt : nullptr; }
  mesh::Packet* removeOutboundByIdx(int) override { ADD_FAILURE(); return nullptr; }
  void queueInbound(mesh::Packet*,uint32_t) override { ADD_FAILURE(); }
  mesh::Packet* getNextInbound(uint32_t) override { return nullptr; }
};
class Transit : public testing::Test {
 protected:
  mesh::TransitRoutes stats;
  uint8_t self[3]={'X','Y','Z'};
  Queue queue;
  mesh::Packet& tx=queue.pkt;
  mesh::Packet rx;
  void setup(int width=1) {
    tx.header=(PAYLOAD_TYPE_TXT_MSG << PH_TYPE_SHIFT) | ROUTE_TYPE_FLOOD;
    tx.payload_len=40;
    memset(tx.payload,42,tx.payload_len);
    tx._snr=8;
    tx.setPathHashSizeAndCount(width,4);
    memset(tx.path,'A',3*width);
    memcpy(tx.path+3*width,self,width);
    rx=tx;
    rx.setPathHashSizeAndCount(width,1);
    memset(rx.path,'B',width);
  }
  void SetUp() override { setup(); }
  void offer(bool allowed=true) {
    stats.consider(queue,rx,self,[allowed](){return allowed;});
  }
};

TEST_F(Transit, ReplacesOnlyPathAndSnrForEveryWidth) {
  for (int w=1;w<=3;w++) {
    setup(w);
    rx._snr=0;
    offer();
    EXPECT_EQ(tx.getPathHashSize(),w);
    EXPECT_EQ(tx.getPathHashCount(),2);
    EXPECT_EQ(memcmp(tx.path,rx.path,w),0);
    EXPECT_EQ(memcmp(tx.path+w,self,w),0);
    EXPECT_EQ(tx._snr,0);
    EXPECT_EQ(tx.header,rx.header);
    EXPECT_EQ(tx.payload_len,rx.payload_len);
    EXPECT_EQ(memcmp(tx.payload,rx.payload,rx.payload_len),0);
  }
  EXPECT_EQ(stats.swaps,3u);
}

TEST_F(Transit, ExactPayloadScopeHeaderAndWidthRequired) {
  rx.payload[39]^=1; offer();
  setup(); rx.payload_len--; offer();
  setup(); rx.setPathHashSizeAndCount(2,1); offer();
  setup(); rx.header^=(1<<PH_TYPE_SHIFT); offer();
  setup(); rx.header=(PAYLOAD_TYPE_TXT_MSG<<PH_TYPE_SHIFT)|ROUTE_TYPE_TRANSPORT_FLOOD;
  offer(); tx.header=rx.header;
  rx.transport_codes[0]=tx.transport_codes[0]=123;
  rx.transport_codes[1]=0; tx.transport_codes[1]=7;
  offer();
  EXPECT_EQ(stats.matches,0u);
  rx.transport_codes[1]=7; offer();
  EXPECT_EQ(stats.swaps,1u);
}

TEST_F(Transit, RejectsDirectLocalLoopedDeniedAndLatePackets) {
  tx.header=rx.header=ROUTE_TYPE_DIRECT; offer();
  setup(); tx.path_len=0; offer();
  setup(); tx.path[3]='Q'; offer();
  setup(); rx.path[0]='X'; offer();
  setup(); offer(false);
  setup(); queue.queued=false; offer();
  EXPECT_EQ(stats.matches,0u);
  EXPECT_EQ(stats.swaps,0u);
}

TEST_F(Transit, PathMustFitIncludingLocalHop) {
  rx.path_len=63; offer();
  setup(2); rx.setPathHashCount(32); offer();
  setup(3); rx.setPathHashCount(21); offer();
  EXPECT_EQ(stats.swaps,0u);
  setup(2); rx.setPathHashCount(31); memset(rx.path,'D',62);
  tx._snr=-40; offer();
  EXPECT_EQ(tx.getPathByteLen(),64);
  EXPECT_EQ(memcmp(tx.path+62,self,2),0);
  EXPECT_EQ(stats.swaps,1u);
}

TEST_F(Transit, ScoringExcludesAlreadyAppendedLocalHop) {
  rx._snr=-33; offer();
  EXPECT_EQ(stats.swaps,0u);
  rx._snr=-32; offer();
  EXPECT_EQ(stats.swaps,1u);
  rx.path[0]='C'; rx._snr=-32; offer();
  EXPECT_EQ(tx.path[0],'B');
  rx._snr=4; offer();
  EXPECT_EQ(tx.path[0],'C');
  rx.path_len=0; offer();
  EXPECT_EQ(tx.path_len,1);
  EXPECT_EQ(tx.path[0],'X');
  EXPECT_EQ(stats.matches,5u);
  EXPECT_EQ(stats.swaps,3u);
}

TEST_F(Transit, AdminStatusUsesBothAliases) {
  char out[128];
  offer();
  EXPECT_TRUE(stats.command(mesh::RouteCache::arguments("ar transit"),out,true,true));
  EXPECT_STREQ(out,"transit on match=1 swap=1");
  EXPECT_TRUE(stats.command(mesh::RouteCache::arguments("autoroute transit"),out,true,false));
  EXPECT_STREQ(out,"transit off match=1 swap=1");
  EXPECT_TRUE(stats.command("transit",out,false,true));
  EXPECT_STREQ(out,"ERR admin only");
  EXPECT_FALSE(stats.command("stats",out,true,true));
}
}
int main(int argc,char** argv) {
  testing::InitGoogleTest(&argc,argv);
  return RUN_ALL_TESTS();
}
