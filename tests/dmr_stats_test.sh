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

DSD_STATS_INTERVAL=60 DSD_STATS_FILE="$d/stats.json" "$d/probe" 2>"$d/jsonlog"
cmp "$d/normal" "$d/jsonlog"
python3 - "$d/stats.json" <<'PY'
import json,sys,datetime
with open(sys.argv[1]) as f:
    data=json.load(f)
datetime.datetime.strptime(data["timestamp"],"%Y-%m-%dT%H:%M:%SZ")
assert data["values"] == dict(partial=1, elapsed_ms=1000, sync=0, data_sync=0,
    sync_err=0, fec_err=0, crc_err=0, no_sync=1, lrrp=0, positions=0)
PY
DSD_STATS_INTERVAL=60 DSD_STATS_FILE="$d/missing/stats.json" "$d/probe" 2>"$d/errors"
test "$(grep -c 'WARNING: cannot publish' "$d/errors")" -eq 3
test "$(grep -c '^DMR_STATS ' "$d/errors")" -eq 3
cc -std=gnu11 -Wall -Wextra -Werror -Iinclude -x c -o "$d/atomic" - <<'C'
#include <assert.h>
#include "dmr_snapshot.h"
int main(int argc,char **argv) {
  assert(argc==2);
  char good[]="snr_avg_db=4.75 noise_floor_dbfs_bin=-56.73 afc_age_sec=na";
  assert(!dmr_snapshot(argv[1],good));
  char bad[]="sync=5 invalid";
  assert(dmr_snapshot(argv[1],bad)<0);
}
C
"$d/atomic" "$d/stats.json"
python3 -c 'import json,sys; assert json.load(open(sys.argv[1]))["values"]==dict(snr_avg_db=4.75,noise_floor_dbfs_bin=-56.73,afc_age_sec=None)' "$d/stats.json"
test -z "$(find "$d" -name '*.tmp.*')"
