#include "dmr_stats.h"
#ifdef USE_RTLSDR
#include "rtl_telemetry.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <stdint.h>
#include "dmr_snapshot.h"

struct counts {
  unsigned long long sync, data, bad, fec, crc, lost, lrrp, positions;
};
static struct counts count;
static unsigned interval;
static int locked, pending;
static int64_t start_ms;

static int64_t monotonic_ms(void)
{
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC,&ts)) return -1;
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void dmr_stats_init(const char *value)
{
#ifdef USE_RTLSDR
  rtl_telemetry_enable(0);
#endif
  interval = 0;
  count = (struct counts){0};
  locked = pending = 0;
  if (!value || !*value) return;
  if (strspn(value,"0123456789") != strlen(value) || strtoul(value,NULL,10)>86400) {
    fprintf(stderr,"WARNING: invalid DSD_STATS_INTERVAL (0..86400), statistics off\n");
    return;
  }
  interval = (unsigned)strtoul(value,NULL,10);
  if (!interval) return;
  start_ms = monotonic_ms();
  if (start_ms < 0) {
    interval = 0;
    fprintf(stderr,"WARNING: monotonic clock unavailable, statistics off\n");
  } else {
    fprintf(stderr,"DMR stats: interval=%us\n",interval);
#ifdef USE_RTLSDR
    const char *telemetry=getenv("DSD_RTL_TELEMETRY");
    if (telemetry && !strcmp(telemetry,"1")) rtl_telemetry_enable(1);
    else if (telemetry && strcmp(telemetry,"0"))
      fprintf(stderr,"WARNING: invalid DSD_RTL_TELEMETRY (0 or 1), telemetry off\n");
#endif
  }
}

static void report(int final)
{
  if (!interval) return;
  int64_t now = monotonic_ms();
  if (now < start_ms) return;
  int64_t elapsed = now-start_ms;
  if (!final && elapsed < 1000LL*interval) return;
  char rtl[1024]="";
#ifdef USE_RTLSDR
  rtl_telemetry_report(rtl,sizeof rtl);
#endif
  char metrics[1536];
  int size=snprintf(metrics,sizeof metrics,"partial=%d elapsed_ms=%lld sync=%llu data_sync=%llu sync_err=%llu "
          "fec_err=%llu crc_err=%llu no_sync=%llu lrrp=%llu positions=%llu%s",
          final,(long long)elapsed,count.sync,count.data,count.bad,count.fec,
          count.crc,count.lost,count.lrrp,count.positions,rtl);
  if(size<0 || (size_t)size>=sizeof metrics) {
    fprintf(stderr,"ERROR: DMR_STATS formatting failed\n");
  } else {
    fprintf(stderr,"DMR_STATS %s\n",metrics);
    const char *path=getenv("DSD_STATS_FILE");
    if(path && *path && dmr_snapshot(path,metrics))
      fprintf(stderr,"WARNING: cannot publish DSD_STATS_FILE %s (%s)\n",path,strerror(errno));
  }
  count = (struct counts){0};
  pending = 0; // lock persists across intervals
  start_ms = now;
}

void dmr_stats_poll(void) { report(0); }
void dmr_stats_finish(void) { report(1); interval=0; }

void dmr_stats_sync(int data)
{
  if (!interval) return;
  ++count.sync;
  if (data) ++count.data;
  pending = data;
  locked = 1;
}
void dmr_stats_loss(void)
{
  if (locked) ++count.lost;
  locked = pending = 0;
}
static void mark_bad(int burst)
{
  if (burst && pending) { ++count.bad; pending=0; }
}
void dmr_stats_fec(int burst)
{
  if (interval) { ++count.fec; mark_bad(burst); }
}
void dmr_stats_crc(int burst)
{
  if (interval) { ++count.crc; mark_bad(burst); }
}
void dmr_stats_lrrp(int position)
{
  if (interval) { ++count.lrrp; if (position) ++count.positions; }
}
