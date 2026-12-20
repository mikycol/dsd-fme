#!/bin/sh
set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -Iinclude -Isrc -x c -o "$d/probe" - <<'C'
#include <time.h>
#include "dmr_log.h"
enum dmr_log_mode dmr_logging;
static long tick;
static int fake_clock(clockid_t id,struct timespec *t) {
  if(id!=CLOCK_MONOTONIC) return -1;
  t->tv_sec=tick; t->tv_nsec=0; return 0;
}
#define clock_gettime fake_clock
#include "dmr_stats.c"
int main(void) {
  dmr_logging=dmr_log_parse(getenv("DSD_LOG_MODE"));
  dmr_stats_init(getenv("DSD_STATS_INTERVAL"));
  tick=59; dmr_stats_poll();
  tick=60; dmr_stats_poll();
  dmr_stats_sync(1); dmr_stats_fec(1); dmr_stats_crc(1);
  dmr_stats_sync(1); dmr_stats_crc(0); dmr_stats_sync(0);
  dmr_stats_lrrp(1); dmr_stats_lrrp(0);
  tick=120; dmr_stats_poll();
  dmr_stats_loss(); dmr_stats_loss();
  tick=121; dmr_stats_finish(); dmr_stats_finish();
}
C
for mode in normal quiet full; do
  DSD_LOG_MODE="$mode" DSD_STATS_INTERVAL=60 "$d/probe" 2>"$d/$mode"
  DSD_LOG_MODE="$mode" DSD_STATS_INTERVAL=0 "$d/probe" 2>"$d/off"
  test ! -s "$d/off"
done
cmp "$d/normal" "$d/full"
cmp "$d/normal" "$d/quiet"
cat <<'EXPECTED' | cmp - "$d/normal"
DMR stats: interval=60s
DMR_STATS partial=0 elapsed_ms=60000 sync=0 data_sync=0 sync_err=0 fec_err=0 crc_err=0 no_sync=0 lrrp=0 positions=0
DMR_STATS partial=0 elapsed_ms=60000 sync=3 data_sync=2 sync_err=1 fec_err=1 crc_err=2 no_sync=0 lrrp=2 positions=1
DMR_STATS partial=1 elapsed_ms=1000 sync=0 data_sync=0 sync_err=0 fec_err=0 crc_err=0 no_sync=1 lrrp=0 positions=0
EXPECTED
DSD_STATS_INTERVAL=60x "$d/probe" 2>"$d/invalid"
grep -q WARNING "$d/invalid"
