#include "Simulation.h"
#include <cstdlib>
#include <iostream>

using namespace sim;
const char* reasons[]={"none","released","setup-timeout","start-timeout","no-progress",
  "lease","revoked","cancelled","clock-loss","plan-loss","overload","budget","fault"};
void usage() {
  std::cout<<"hsm-sim [--mode 1|3] [--reverse] [--bytes N] [--resume bytes] [--seed N]\n"
    "        [--loss %] [--ack-loss %] [--drift ppm] [--gfsk] [--trace]\n"
    "        [--service seconds] [--critical] [--backlog packets/period] [--lease seconds]\n"
    "        [--fault data|ack|weak|slow|probe|blackout|stall|sync|rejoin|partition|\n"
    "                 prepare|ready|commit|cancel|reset|revoke|legacy|login|\n"
    "                 setup|test|arm|initial-commit|start|release|\n"
    "                 interference|no-channel]\n";
}
int main(int argc, char** argv) try {
  Options o;
  for (int i=1; i<argc; ++i) {
    std::string arg=argv[i];
    if (arg=="--help") { usage(); return 0; }
    if (arg=="--trace") o.trace=true;
    else if (arg=="--reverse") o.reverse=true;
    else if (arg=="--gfsk") o.gfsk=true;
    else if (arg=="--critical") o.critical=true;
    else if (++i>=argc) throw std::runtime_error("missing argument");
    else if (arg=="--fault") {
      o.fault=argv[i];
      std::string names=" data ack weak slow probe blackout stall sync rejoin partition prepare ready commit cancel reset revoke legacy login setup test arm initial-commit start release interference no-channel ";
      if (o.fault.empty() || o.fault.find(' ')!=std::string::npos || names.find(" "+o.fault+" ")==std::string::npos)
        throw std::runtime_error("unknown fault");
    } else {
      char* end;
      unsigned long v=std::strtoul(argv[i],&end,10);
      if (!*argv[i] || *end || v>100000000) throw std::runtime_error("bad number");
      if (arg=="--mode" && (v==1 || v==3)) o.mode=Mode(v);
      else if (arg=="--bytes" && v) o.bytes=v;
      else if (arg=="--resume") o.resume=v;
      else if (arg=="--lease" && v && v<=3600) o.lease=v;
      else if (arg=="--seed") o.seed=v;
      else if (arg=="--loss" && v<=100) o.loss=v;
      else if (arg=="--ack-loss" && v<=100) o.ackLoss=v;
      else if (arg=="--drift" && v<=10000) o.drift=v;
      else if (arg=="--service" && v && v<=5) o.service=v;
      else if (arg=="--backlog") o.backlog=v;
      else throw std::runtime_error("invalid option or value");
    }
  }
  Stats s=Network(o).run();
  printf("HSM-%d %s %s  %u bytes  %.3f s  %.1f B/s  verified=%d restored=%d\n",
    int(s.mode),o.reverse ? "F->A" : "A->F",reasons[s.reason],s.delivered,
    double(s.elapsed)/Second,s.rate(),s.verified,s.restored);
  printf("retries=%u duplicates=%u peak=%u/16 revisions=%u recoveries=%u "
    "missed_sync=%u suppressed=%u max_residual=%uus service=%.3fs idle=%.3fs\n",
    s.retries,s.duplicates,s.peak,s.changes,s.recoveries,s.missed,s.suppressed,
    s.maxResidual,double(s.service)/Second,double(s.idle)/Second);
  printf("setup=%.3fs release_receipt=%d probes=%u zero_credit=%u backlog_peak=%u dropped=%u\n",
         double(s.setup)/Second,s.receipt,s.probes,s.blocked,s.backlogPeak,s.drops);
  if (o.trace) for (unsigned n=0;n<Nodes;++n)
    printf("%c away=%.3fs tx=%.3fs\n",'A'+n,double(s.away[n])/Second,double(s.tx[n])/Second);
  return s.verified && s.restored && s.receipt ? 0 : 1;
} catch (const std::exception& e) {
  std::cerr<<e.what()<<"\n";
  usage();
  return 2;
}
