#!/bin/sh
# Run from the repository root.
set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cc -std=c11 -Iinclude -Wall -Wextra -Werror -x c -o "$d/probe" - <<'C'
#include "dmr_log.h"
enum dmr_log_mode dmr_logging;
int main(void) {
  dmr_logging=dmr_log_parse(getenv("DSD_LOG_MODE"));
  int active=0, calls=0;
  dmr_trace("Sync: +DMR %d\n",++calls);
  dmr_log_sync(&active,1);
  dmr_log_sync(&active,1);
  dmr_log_event("position",1);
  dmr_log_sync(&active,0);
  fprintf(stderr,"ERROR: test\n");
  return calls!=1;
}
C
for mode in full normal quiet invalid; do
  DSD_LOG_MODE="$mode" "$d/probe" 2>"$d/$mode"
done
printf 'Sync: +DMR 1\nERROR: test\n' | cmp - "$d/full"
printf 'DMR sync acquired\nLRRP position slot=2\nDMR sync lost\nERROR: test\n' | cmp - "$d/normal"
printf 'ERROR: test\n' | cmp - "$d/quiet"
grep -q WARNING "$d/invalid"
tail -n 2 "$d/invalid" | cmp - "$d/full"
