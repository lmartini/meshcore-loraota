struct Contact {
  uint8_t type=RouteRepeater,out_path_len=255,out_path[64]{};
  bool favorite=true;
  bool isFav() const { return favorite; }
  char name[32]{};
  struct { uint8_t pub_key[32]{}; } id;
};
struct Book {
  Contact people[12];
  int getTotalContactSlots() { return 12; }
  bool getContactByIdx(int j,Contact& contact) { contact=people[j]; return contact.id.pub_key[0]!=0; }
};
struct Row {
  struct { uint8_t pub_key[32]{}; } id;
  uint32_t heard_timestamp=1;
  int8_t snr=40;
};

static RouteSettings saved;
static bool writable=true;
static bool commitSettings(const RouteSettings& next) {
  if (writable) saved=next;
  return writable;
}

static void routing() {
  now=which=0;
  Book book;
  for (unsigned i=0;i<9;i++) {
    auto& c=book.people[i]; c.id.pub_key[0]=i+1;
    snprintf(c.name,sizeof(c.name),"Site%u",i+1);
  }
  book.people[1].favorite=book.people[5].favorite=false;
  book.people[7].type=RouteSensor;
  book.people[8].type=1;
  Controller cli;
  RouteSettings temp;
  assert(cli.configure(commitSettings,temp));
  char out[160];
  auto run=[&](const char* cmd) {
    assert(cli.command<Contact>(cmd,out,site[0].app,book));
    return std::string(out);
  };
  assert(run("hsm freq 912")=="OK");
  assert(run("hsm admin default shared")=="OK");
  assert(run("hsm admin set Site2 override")=="OK");
  assert(run("hsm admin set Site8")=="OK");
  assert(run("hsm admin set Site2 1234567890123456").find("ERR")==0);
  assert(run("hsm loraota Site9").find("ERR")==0);
  assert(run("hsm hop Site8").find("ERR")==0);
  assert(!strcmp(saved.password(book.people[0].id.pub_key),"shared"));
  assert(!strcmp(saved.password(book.people[1].id.pub_key),"override"));
  assert(!*saved.password(book.people[7].id.pub_key));
  strcpy(book.people[1].name,"Renamed");
  Controller restored;
  RouteSettings boot=saved;
  assert(restored.configure(commitSettings,boot));
  assert(!boot.used && !boot.common[0]);
  assert(restored.command<Contact>("hsm admin list",out,site[0].app,book));
  assert(strstr(out,"Renamed set") && strstr(out,"Site8 ACL"));
  assert(!strstr(out,"override") && !strstr(out,"shared"));
  writable=false;
  assert(run("hsm clear").find("ERR")==0 && saved.used==2);
  writable=true;
  assert(run("hsm route Site7").find("OK")==0 && cli.discovering());
  assert(run("hsm cancel")=="OK" && !cli.busy());
  assert(run("hsm hop Site1")=="OK");
  assert(run("hsm route clear")=="OK" && cli.automatic() && saved.used==2);
  hsm::survey::Settings cfg;
  cfg.enabled=cfg.password=1; assert(cfg.list("912"));
  uint8_t owner[32]={32};
  // Site1 has a weak direct target link. Prefer Site2 over a strong
  // reciprocal link. Ignore a stale, one-way, denied and untrusted site.
  AutoRoute graph;
  assert(graph.init(book.people[6],book,saved));
  RouteProbe probe[9];
  unsigned seq=0,logins=0,pages=0;
  auto local=[&](const uint8_t* req,unsigned len) {
    assert(len==6);
    uint8_t resp[38]={0x92,44}; memcpy(resp+2,req+2,4);
    resp[6]=1; graph.observe(resp,38,40);
    resp[6]=6; graph.observe(resp,38,40);
    resp[6]=7; graph.observe(resp,38,40);
    return true;
  };
  auto remote=[&](const uint8_t* id,bool login,const char* cmd) {
    unsigned i=id[0]; assert(i>=1 && i<=5);
    if (login) {
      assert(!strcmp(cmd,i==2 ? "override" : "shared")); ++logins;
      assert(!graph.login(owner,true));
      return graph.login(id,i!=5);
    }
    std::string tag(cmd,3); cmd+=3;
    if (!strncmp(cmd,"hsm scan ",9)) {
      uint8_t resp[38]={0x92,48};
      assert(probe[i].begin(cmd+9,owner,cfg,[&](const uint8_t* req,unsigned len) {
        assert(len==6 && req[1]==4); memcpy(resp+2,req+2,4); return true;
      }));
      resp[6]=7; resp[3]^=1; assert(!probe[i].observe(resp,38,44)); resp[3]^=1;
      assert(!probe[i].observe(resp,14,44));
      assert(probe[i].observe(resp,38,i==1 ? -32 : 44));
      assert(!graph.reply(owner,(tag+"OK scan").c_str()));
      return graph.reply(id,(tag+"OK scan").c_str());
    }
    assert(!strncmp(cmd,"hsm links ",10)); ++pages;
    Row rows[4];
    for (unsigned j=0;j<4;j++) {
      rows[j].id.pub_key[0]=i==1 ? j+2 : 1;
      rows[j].heard_timestamp=10000;
    }
    if (i==3) rows[0].heard_timestamp=6300;
    if (i==4) rows[0].heard_timestamp=0;
    assert(!probe[i].page(cmd+10,id,rows,4,10000,out));
    assert(probe[i].page(cmd+10,owner,rows,i==1 ? 4 : 1,10000,out));
    assert(!graph.reply(id,"??|OK"));
    return graph.reply(id,(tag+out).c_str());
  };
  for (unsigned t=0;t<1500 && !graph.done();t++,now+=100)
    graph.tick(saved,false,seq,remote,local);
  assert(graph.done() && logins==5 && pages==5);
  Path a,b;
  assert(graph.best(a) && a.count==2 && a.via[1].id[0]==2 && a.finalQ==44);
  assert(graph.alternate(a,b) && b.count==1 && b.finalQ==-32);
  now+=3600000;
  assert(!graph.best(a));
  assert(run("hsm admin remove Renamed")=="OK" && saved.used==1);
  assert(!strcmp(saved.password(book.people[1].id.pub_key),"shared"));
  assert(run("hsm clear")=="OK" && !saved.used && !saved.common[0] && !saved.pool[0]);
  assert(run("hsm route Site7").find("ERR")==0);
  saved.format=0;
  assert(!cli.configure(commitSettings,saved));
  puts("PASS routing, fallback, credential persistence and redaction");
}
