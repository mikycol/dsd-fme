// Linux headless RTL diagnostics. Only the optional reader thread parses logs.
// Counters describe printed lines, not over-the-air packet error rates.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <unistd.h>
#include <poll.h>
#include <pthread.h>
#include <cerrno>

namespace rtl_status {
struct Counts {
  unsigned sync=0, bad=0, fec=0, crc=0, lost=0, lrrp=0, fixes=0;
  void add(const std::string &line) {
    if (line.find("Sync: +DMR")!=std::string::npos ||
        line.find("Sync: -DMR")!=std::string::npos) {
      ++sync;
      bad+=line.find("ERR")!=std::string::npos;
    }
    fec+=line.find("FEC ERR")!=std::string::npos;
    crc+=line.find("CRC ERR")!=std::string::npos;
    lost+=line.find("Sync: no sync")!=std::string::npos;
    lrrp+=line.find("LRRP;")!=std::string::npos;
    fixes+=line.find(" Lat:")!=std::string::npos;
  }
};
static std::atomic<int> offset{0}, correction{0}, power{0};
static std::atomic<unsigned> estimates{0}, accepted{0};
static int saved=-1, input=-1;
static pthread_t thread;
static int interval=60;
static bool summary=false;
static void report(const Counts &c, bool partial) {
  unsigned n=estimates.exchange(0), valid=accepted.exchange(0);
  char rf[180]="afc_samples=0";
  if(n) snprintf(rf,sizeof rf,
    "afc_samples=%u accepted=%u last_offset_hz=%d correction_hz=%d excess_dbfs=%.1f",
    n,valid,offset.load(),correction.load(),power.load()/10.0);
  dprintf(saved,"RTL_STATS partial=%d sync=%u sync_err=%u fec_err=%u crc_err=%u no_sync=%u lrrp=%u positions=%u iq_drops_total=%llu pcm_drops_total=%llu %s\n",
    int(partial),c.sync,c.bad,c.fec,c.crc,c.lost,c.lrrp,c.fixes,
    (unsigned long long)dropped_blocks.load(),(unsigned long long)output_drops.load(),rf);
}
static void *reader(void *) {
  using Clock=std::chrono::steady_clock;
  auto period=std::chrono::seconds(interval);
  auto next=Clock::now()+period;
  std::string line;
  Counts c;
  bool decoding=false;
  auto consume=[&]() {
    c.add(line);
    if(line.find("Sync:")!=std::string::npos) decoding=true;
    if(summary) {
      bool keep=!decoding;
      for(const char *key: {"ERROR","Error","error","WARN","Warning","failed","Failed",
                            "fatal","Fatal","FATAL","RTL ","USB","usb","overflow","cleaning up"})
        if(line.find(key)!=std::string::npos) keep=true;
      if(keep && !line.empty()) dprintf(saved,"%s\n",line.c_str());
    }
    line.clear();
  };
  for(;;) {
    auto now=Clock::now();
    if(now>=next) { report(c,false); c=Counts{}; next=now+period; }
    pollfd fd{input,POLLIN,0};
    int ready=poll(&fd,1,int(std::chrono::duration_cast<std::chrono::milliseconds>(next-now).count())+1);
    if(ready<0 && errno==EINTR) continue;
    if(ready<0) break;
    if(!ready) continue;
    char buf[8192];
    ssize_t n=read(input,buf,sizeof buf);
    if(n<0 && errno==EINTR) continue;
    if(n<=0) break;
    if(!summary) {
      for(ssize_t i=0;i<n;) {
        ssize_t written=write(saved,buf+i,n-i);
        if(written<0 && errno==EINTR) continue;
        if(written<=0) break;
        i+=written;
      }
    }
    for(ssize_t i=0;i<n;++i) {
      if(buf[i]=='\n' || buf[i]=='\r') consume();
      else if(line.size()<16384) line+=buf[i];
    }
  }
  if(!line.empty()) consume();
  report(c,true);
  return nullptr;
}
static void stop() {
  if(saved<0) return;
  fflush(stderr);
  if(dup2(saved,STDERR_FILENO)<0) return;
  pthread_join(thread,nullptr);
  close(input); close(saved); saved=input=-1;
}
static void start() {
  if(saved>=0) return;
  const char *mode=getenv("DSD_LOG_MODE"), *value=getenv("DSD_STATS_INTERVAL");
  summary=mode && !strcmp(mode,"summary");
  if(mode && !summary && strcmp(mode,"full")) {
    fprintf(stderr,"WARNING: invalid DSD_LOG_MODE, keeping full logs\n"); return;
  }
  if(!value && !summary) return;
  char *end=nullptr;
  long seconds=value?strtol(value,&end,10):60;
  if(value && (value==end || *end || seconds<0 || seconds>86400)) {
    fprintf(stderr,"WARNING: invalid DSD_STATS_INTERVAL, using 60\n"); seconds=60;
  }
  if(!seconds) return;
  interval=int(seconds);
  int fds[2];
  if(pipe(fds)<0) { perror("RTL status pipe"); return; }
  saved=dup(STDERR_FILENO);
  input=fds[0];
  if(saved<0 || dup2(fds[1],STDERR_FILENO)<0) {
    perror("RTL status redirect");
    close(input); close(fds[1]); if(saved>=0) close(saved); saved=-1; return;
  }
  close(fds[1]);
  if(pthread_create(&thread,nullptr,reader,nullptr)!=0) {
    dup2(saved,STDERR_FILENO); close(input); close(saved); saved=-1;
    fprintf(stderr,"ERROR: RTL status thread unavailable\n"); return;
  }
  dprintf(saved,"RTL status: mode=%s interval=%ds\n",summary?"summary":"full",interval);
}
}
