// g++ -std=c++11 -pthread -Iinclude tests/rtl_status_test.cpp -o /tmp/status-test
#include <cassert>
#include <cstdint>
#include <atomic>
static std::atomic<uint64_t> dropped_blocks{0}, output_drops{0};
#include "rtl_status.hpp"

int main() {
  rtl_status::Counts c;
  c.add("Sync: +DMR | CACH/Burst FEC ERR");
  c.add("Sync: +DMR | IDLE");
  c.add("SLCO CRC ERR");
  c.add("Sync: no sync");
  c.add("UDP Protocol; LRRP;");
  c.add(" Lat: 0");
  assert(c.sync==2 && c.bad==1 && c.fec==1 && c.crc==1);
  assert(c.lost==1 && c.lrrp==1 && c.fixes==1);
  setenv("DSD_LOG_MODE","summary",1);
  setenv("DSD_STATS_INTERVAL","1",1);
  FILE *capture=tmpfile();
  assert(capture && dup2(fileno(capture),2)>=0);
  rtl_status::start();
  fputs("Sync: +DMR | IDLE\nERROR: test\n",stderr);
  usleep(1250000);
  rtl_status::stop();
  rewind(capture);
  char data[4096]={};
  fread(data,1,sizeof data-1,capture);
  assert(!strstr(data,"IDLE") && strstr(data,"ERROR: test"));
  assert(strstr(data,"RTL_STATS partial=0 sync=1 sync_err=0"));
  fclose(capture);
}
