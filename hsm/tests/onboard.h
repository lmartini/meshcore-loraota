// Two reservations, 32-bit length and offset, ten RF links plus LoRaOTA.
struct LocalImage : lora_sender::ImageReader {
  std::vector<uint8_t> bin;
  LocalImage() : bin(71003) {
    for (unsigned j=0;j<size();j++) bin[j]=uint8_t(j*71);
    bin[0]=0xe9; bin[1]=4; bin[12]=9; bin[13]=0;
    lota_put32(&bin[32],0xabcd5432);
    memcpy(&bin[256],"MeshCoreLoRaOTA1",16);
    lota_put32(&bin[272],1); lota_put32(&bin[276],2902);
    lota_put32(&bin[280],0x10000); lota_put32(&bin[284],0);
  }
  uint32_t size() const override { return bin.size(); }
  bool read(uint32_t at,uint8_t* out,size_t n) override {
    if (at>size() || n>size()-at) return false;
    memcpy(out,bin.data()+at,n); return true;
  }
};
static std::vector<uint8_t> flash;
static bool startWrite(void*,const lota_manifest_t* m) { flash.resize(m->size); return true; }
static bool writeBlock(void*,uint32_t o,const uint8_t* p,size_t n) {
  memcpy(flash.data()+o,p,n); return true;
}
static bool same(void*,uint32_t o,const uint8_t* p,size_t n) {
  return !memcmp(flash.data()+o,p,n);
}
static bool finishWrite(void*,const lota_manifest_t* m) {
  return verifyObject(flash.data(),flash.size(),m->sha256);
}
static void temporaryPolicy() {
  auto& relay=site[1];
  relay=Site(); which=1; now=0; radio=TestRadio();
  uint8_t admin[32]={1},other[32]={2};
  hsm::survey::Settings cfg;
  cfg.enabled=cfg.password=1;
  assert(cfg.list("912"));
  char out[160];
  auto invoke=[&](const char* text,const uint8_t* sender) {
    assert(relay.app.command(text,out,relay.own,relay.id,&cfg,false,sender));
    return std::string(out);
  };
  const char* offer="hsm budget temporary 180";
  const char* plan="hsm flowtmp 42 1 2 1 0 1000000 180 912000000 0 0";
  assert(invoke(offer,nullptr).find("ERR")==0 && invoke(plan,nullptr).find("ERR")==0);
  cfg.enabled=0;
  assert(invoke(offer,admin).find("ERR")==0 && invoke(plan,admin).find("ERR")==0);
  cfg.enabled=1; cfg.maxSession=59;
  assert(invoke(offer,admin).find("ERR")==0);
  cfg.maxSession=120;
  assert(invoke(offer,admin)=="OK temporary 120" && invoke(plan,admin).find("ERR")==0);
  cfg.maxSession=180;
  assert(invoke("hsm budget temporary 180x",admin).find("ERR")==0);
  assert(invoke(offer,admin)=="OK temporary 180");
  assert(!relay.own.reserved() && !relay.app.temporaryActive());
  // An offer cannot authorize a regular flow or lift another user's limits.
  assert(invoke("hsm budget continuous 180",admin).find("ERR")==0);
  assert(invoke("hsm flow 42 1 2 1 0 1000000 180 912000000 0 0",admin).find("ERR")==0);
  assert(invoke(plan,admin).find("READY ")==0);
  assert(invoke(plan,other).find("ERR")==0);
  assert(invoke("hsm digest 0000000000000000000000000000000000000000000000000000000000000000",other).find("ERR")==0);
  assert(invoke("hsm cancel",admin)=="OK");
  assert(invoke(plan,other).find("READY ")==0);
  now+=1800001;
  relay.app.tick(relay.own,false,true,0,24);
  assert(invoke("hsm state",admin).find("HSM expired ")==0);
  assert(invoke("hsm budget continuous 180",admin).find("ERR")==0);
  assert(invoke("hsm budget 180",admin)=="OK ready");
  assert(!relay.own.reserved() && !relay.app.temporaryActive());
  puts("PASS admin scope, cap, cancellation, expiry and unchanged regular policy");
}

enum class Trial { Normal, Legacy, Denied, Cancel, Shorter, Provision };
static void onboard(bool single=false,bool alternate=false,Trial trial=Trial::Normal) {
  LocalImage image;
  if (benchHops) image.bin.resize(1000000,0x5a);
  const char* path=single || stall ? nullptr : getenv("HSM_TEST_BIN");
  if (path) {
    FILE* f=fopen(path,"rb"); assert(f && !fseek(f,0,SEEK_END));
    long n=ftell(f); assert(n>0 && n<=long(MaxImage)); rewind(f);
    image.bin.resize(n);
    assert(fread(image.bin.data(),1,n,f)==size_t(n)); fclose(f);
  }
  lora_sender::ImageInfo info{};
  const char* why=nullptr;
  assert(lora_sender::inspectImage(image,info,why));
  uint8_t key[16]; memset(key,0x11,sizeof(key));
  lota_storage_t store={startWrite,writeBlock,same,finishWrite};
  lota_receiver_init(&targetRadio,info.board,key,store,nullptr);
  auto& src=site[0];
  hsm::survey::Settings cfg;
  cfg.enabled=cfg.password=1;
  if (!benchHops) cfg.maxHour=cfg.maxUser=cfg.maxSession=3600;
  assert(cfg.list("912,917,922"));
  Book book;
  RouteSettings empty;
  Controller c;
  assert(c.configure([](const RouteSettings&){return true;},empty));
  char out[160];
  auto cli=[&](std::string s) {
    assert(c.command<Contact>(("hsm "+s).c_str(),out,src.app,book));
    assert(!strcmp(out,"OK"));
  };
  now=which=lastActivity=configs=statusFrames=acksLost=fallbacks=firstWrite=0;
  hops=benchHops ? benchHops : single ? 1 : 10;
  for(unsigned i=0;i<=hops;i++) {
    site[i]=Site(); hw[i]=TestRadio(); site[i].id[0]=i+1;
  }
  radio=hw[0];
  for(unsigned i=1;i<=hops+1;i++){
    auto& entry=book.people[i-1];
    entry.id.pub_key[0]=i+1;
    snprintf(entry.name,sizeof(entry.name),"R%u",i);
  }
  auto reject=[&](const char* s) {
    assert(c.command<Contact>(s,out,src.app,book) && !strncmp(out,"ERR",3));
  };
  book.people[hops].type=single ? RouteRepeater : RouteSensor;
  book.people[11].id.pub_key[0]=30;
  strcpy(book.people[11].name,"R1");
  reject("hsm hop R1");
  reject("hsm hop Missing");
  reject("hsm hop r2");
  reject("hsm hop R2 1234567890123456");
  strcpy(book.people[11].name,"Other");
  if (alternate) book.people[11].id.pub_key[0]=4;
  uint8_t legacy[32]={2}; char pub[65]; hex(pub,legacy,32);
  cli(std::string("hop ")+pub);
  assert(c.continuousMode());
  cli("continuous off"); assert(!c.continuousMode());
  cli("continuous on"); assert(c.continuousMode());
  cli("continuous off");
  cli("clear"); assert(c.continuousMode());
  strcpy(book.people[hops-1].name,"Ridge RAK");
  for(unsigned i=1;i<hops;i++) cli("hop R"+std::to_string(i));
  if (!single) reject("hsm hop R2");
  reject("hsm hop \"Ridge RAK");
  cli("hop \"Ridge RAK\"");
  std::string target="R"+std::to_string(hops+1);
  reject("hsm freq 912,912.1,922");
  reject("hsm hop 00");
  const bool oneFreq=benchHops && getenv("HSM_BENCH_SINGLE_FREQ");
  cli(oneFreq ? "freq 912" : "freq 912,917,922");
  cli("admin default pass");
  cli("admin set \"Ridge RAK\" change");
  reject("hsm loraota \"Ridge RAK\"");
  reject("hsm send");
  reject("hsm retry");
  reject(("hsm loraota retry "+target).c_str());
  if (hops==10) reject("hsm hop R11");
  if (!single || alternate) cli("route clear");
  strcpy(book.people[0].name,"renamed");
  if (benchHops) {
    if (stall) cli("limits 60 8192");
    if (trial==Trial::Provision) {
      cli("allowance 300");
      cli("provision test-password");
    }
    assert(c.command<Contact>("hsm continuous",out,src.app,book) && strstr(out,"on, lease"));
  } else {
    cli("continuous off");
    if (!alternate) cli("provision test-password");
    cli(path ? "limits 3600 150000" : "limits 1800 66000");
    cli("allowance 3600");
  }
  unsigned offers=0,plans=0;
  unsigned arms=0,parts=0,settings=0,armedAt=0;
  RouteProbe probes[11];
  unsigned denied=0;
  auto discover=[&](const uint8_t* data,unsigned len) {
    assert(len==6 && data[0]==0x80 && data[1]==4);
    uint8_t resp[38]={0x92,38}; memcpy(resp+2,data+2,4); resp[6]=2;
    c.observe(resp,38,alternate ? 12 : 40);
    if (alternate) { resp[6]=4; c.observe(resp,38,40); }
    return true;
  };
  auto management=[&](const uint8_t* id,bool login,const char* text) {
    unsigned i=id[0]-1;
    if (login) {
      if (trial==Trial::Legacy || trial==Trial::Denied) assert(i<=hops);
      assert(!strcmp(text,i==hops ? "change" : "pass"));
      if (alternate && i==3 && !c.discovering()) {
        assert(!arms && !denied); ++denied;
        return c.login(id,false);
      }
      return c.login(id,true);
    }
    std::string tag(text,3),body(text+3);
    assert(text[2]=='|' && strlen(text)<=160);
    if (!body.compare(0,9,"hsm scan ")) {
      assert((i<=hops && !single) || alternate);
      assert(probes[i].begin(body.c_str()+9,src.id,cfg,[&](const uint8_t* data,unsigned len){
        assert(len==6 && data[0]==0x80 && data[1]==(alternate ? 4 : 20));
        return true;
      }));
      // Responses arrive after the request has been accepted.
      uint32_t cookie=strtoul(body.c_str()+9,nullptr,10);
      uint8_t resp[38]={0x94,38}; memcpy(resp+2,&cookie,4); resp[6]=hops+2;
      if (alternate) resp[0]=0x92;
      resp[37]=!alternate && i!=hops; // same prefix, wrong full key
      assert(probes[i].observe(resp,38,40)==alternate);
      return c.reply(id,(tag+"OK scan").c_str());
    }
    if (!body.compare(0,10,"hsm links ")) {
      Row rows[2]; unsigned n=0;
      if (!alternate && i>1) rows[n++].id.pub_key[0]=i;
      if (i<hops) rows[n++].id.pub_key[0]=i+2;
      for (auto& row:rows) row.heard_timestamp=now/1000+1;
      assert(probes[i].page(body.c_str()+10,src.id,rows,2,now/1000+1,out));
      return c.reply(id,(tag+out).c_str());
    }
    if (!body.compare(0,8,"set hsm.")) {
      assert(i<=hops);
      if (benchHops) {
        assert(trial==Trial::Provision);
        assert(body.find("set hsm.password ")==0 || body.find("set hsm.freq ")==0 ||
               body=="set hsm.enable on");
      }
      ++settings;
      return c.reply(id,(tag+"OK").c_str());
    }
    if (i==hops+1) {
      assert(body=="start loraota 912.000 600" && !targetRadio.started);
      if (benchHops) assert(offers==hops && plans==hops);
      ++arms; armedAt=now;
      return c.reply(id,(tag+"OK loraota 912.000000 600s; starts in 10s; key="+std::string(32,'1')).c_str());
    }
    if (site[i].own.held()) return true;
    which=i;radio=hw[i];
    auto& dst=site[i];
    if (!body.compare(0,11,"hsm append ")) ++parts;
    auto policy=cfg;
    if (trial==Trial::Shorter && i==2) policy.maxSession=120;
    if (trial==Trial::Denied && i==hops) policy.maxSession=50;
    if (body.find("hsm budget temporary ")==0) {
      ++offers;
      if (trial==Trial::Legacy && i==hops) {
        which=0; radio=hw[0]; return c.reply(id,(tag+"OK ready").c_str());
      }
    }
    if (body.find("hsm flowtmp ")==0) {
      ++plans;
      if (trial==Trial::Shorter) assert(body.find(" 120 912000000 ")!=std::string::npos);
    }
    assert(dst.app.command(text+3,out,dst.own,dst.id,&policy,dst.own.reserved(),src.id));
    if (benchHops && body.find("hsm fire ")==0) assert(dst.app.temporaryActive());
    if (benchHops) assert(policy.maxHour==600 && policy.maxUser==300);
    auto response=tag+out;
    which=0;radio=hw[0];
    assert(!c.reply(src.id,response.c_str()));
    return c.reply(id,response.c_str());
  };
  auto plan=[&](bool view){
    std::string cmd=std::string(view ? "hsm route " : "hsm loraota ")+target;
    assert(c.command<Contact>(cmd.c_str(),out,src.app,book) && strncmp(out,"ERR",3));
    assert(c.discovering()==(!single || alternate));
    while(c.discovering() && now<900000) {
      c.tick(src.app,src.own,src.id,management,discover); now+=100;
    }
    assert(!arms && !settings && c.hops()==hops && c.destination()[0]==hops+2);
    assert(c.activeMode()==(oneFreq || hops<3 ? 1u : 3u) && c.menuReady()==view);
    assert(c.command<Contact>("hsm route page 1",out,src.app,book));
    if (alternate) assert(strstr(out,"Other"));
    assert(!strncmp(out,single && !alternate ? "Manual" : "Auto",single && !alternate ? 6 : 4));
  };
  if (!benchHops) plan(true);
  assert(!c.busy());
  plan(false); assert(c.picking());
  unsigned picked=now; c.select(image,info);
  auto drive=[&]() {
    unsigned displayed=0;
    while(now<180000000 && !c.result()) {
      unsigned current=c.displayBytes(src.app);
      assert(c.imageSize()==info.size && current>=displayed && current<=info.size);
      if (!c.displayPhase()) assert(c.transferring());
      displayed=current;
      which=0; radio=hw[0];
      c.tick(src.app,src.own,src.id,management,discover);
      if (trial==Trial::Cancel && firstWrite && !c.result()) {
        assert(src.app.temporaryActive());
        cli("cancel");
        c.tick(src.app,src.own,src.id,management,discover);
      }
      if (src.app.busy() || site[hops].app.busy()) advance(now+20,4);
      else now+=100;
    }
    assert(c.result());
  };
  if (!benchHops && !path && !single) {
    // A changed local file produces valid part digests but a bad whole
    // digest. Never send END. The bootloader cannot take a second login.
    image.bin.back()^=1;
    drive();
    assert(targetRadio.started && !targetRadio.done && arms==1 && parts==2);
    assert(targetRadio.next<image.size() && cmd(hops,"ota").find("OTA failed ")==0);
    c.dismiss(); cli("loraota retry "+target);
    lora_sender::ImageInfo different=info; different.sha[0]^=1;
    c.select(image,different); assert(c.result()); c.dismiss();
    image.bin.back()^=1;
    cli("loraota retry "+target); c.select(image,info);
    parts=0;
  }
  drive();
  c.status(out,src.app);
  fprintf(stderr,"Onboard: %s time=%u parts=%u arms=%u\n",out,now,parts,arms);
  if (trial==Trial::Legacy || trial==Trial::Denied) {
    assert(offers==hops && !arms && !settings && !plans && !targetRadio.started);
    for (unsigned i=0;i<=hops;i++) assert(!site[i].own.reserved() && !site[i].app.temporaryActive());
    puts("PASS refused or legacy offer stops before target login and OTA");
    return;
  }
  if (trial==Trial::Cancel) {
    assert(firstWrite && !targetRadio.done && strstr(out,"Cancelled") && !c.succeeded());
    advance(now+200000,0);
    for (unsigned i=0;i<=hops;i++) {
      assert(!site[i].app.busy() && !site[i].app.temporaryActive() && !site[i].own.reserved());
      assert(hw[i].freqMHz==915);
    }
    puts("PASS active companion cancellation releases temporary grants");
    return;
  }
  if (stall) {
    assert(lost && !targetRadio.done && !firstWrite && arms==1 && parts==1 && c.result());
    advance(now+30000,0);
    for (unsigned i=0;i<=hops;i++) {
      assert(!site[i].app.busy() && !site[i].app.temporaryActive() && !site[i].app.renewals() && !site[i].own.reserved());
      assert(hw[i].freqMHz==915);
    }
    puts("PASS stalled continuous transfer releases without renewal");
    return;
  }
  if(!targetRadio.done)for(unsigned i=0;i<=hops;i++)fprintf(stderr,"%s\n",cmd(i,"state").c_str());
  assert(denied==unsigned(alternate));
  unsigned writes=trial==Trial::Provision ? 3*hops : (alternate || benchHops) ? 0 : 6*hops;
  assert(settings==writes && targetRadio.done && flash==image.bin && arms==1);
  assert(parts==(benchHops ? 1 : path ? (info.size+149855)/149856 : 2));
  assert(!strncmp(out,"LoRaOTA complete",16));
  assert(c.succeeded() && c.displayBytes(src.app)==info.size);
  if (info.size>10000) {
    assert(acksLost==1 && configs && (benchHops || statusFrames) && firstWrite-armedAt<200000);
    if (parts>1) assert(fallbacks>=parts-1);
  }
  if (benchHops) {
    for (unsigned i=0;i<=hops;i++) {
      assert(!site[i].app.temporaryActive());
      if (now-picked>240000) assert(site[i].app.renewals()>0);
      assert(!site[i].own.reserved() && hw[i].freqMHz==915);
    }
    if (trial==Trial::Shorter) {
      assert(c.command<Contact>("hsm continuous",out,src.app,book) && strstr(out,"lease 180 s, grant 120 s"));
      which=1; radio=hw[1];
      assert(site[1].app.command("hsm budget temporary 180",out,site[1].own,site[1].id,&cfg,false,src.id));
      assert(!strcmp(out,"OK wait"));  // cooldown still applies
      assert(site[1].app.command("hsm budget continuous 180",out,site[1].own,site[1].id,&cfg,false,src.id));
      assert(!strncmp(out,"ERR",3));
      unsigned savedNow=now;
      now+=61000;
      assert(site[1].app.command("hsm budget 180",out,site[1].own,site[1].id,&cfg,false,src.id));
      assert(!strcmp(out,"OK wait"));  // ordinary charge still enforced
      assert(site[1].app.command("hsm budget temporary 180",out,site[1].own,site[1].id,&cfg,false,src.id));
      assert(!strcmp(out,"OK temporary 180"));
      now=savedNow;
    }
    printf("BENCH hops=%u bytes=%u setup_ms=%u data_ms=%u total_ms=%u renewals=%u lost=%u\n",
           hops,info.size,firstWrite-picked,now-firstWrite,now,src.app.renewals(),lost);
  }
  assert(cmd(hops,"ota").find("OTA done ")==0);
  c.dismiss(); reject(("hsm loraota retry "+target).c_str());
  assert(hw[hops].freqMHz==915 && !site[hops].own.held());
  assert(site[hops].app.command("hsm discard",out,site[hops].own,site[hops].id,&cfg,false));
  assert(!strcmp(out,"OK"));
}
