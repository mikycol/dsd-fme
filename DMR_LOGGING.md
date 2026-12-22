# DMR console verbosity

Set DSD_LOG_MODE in the container environment. Unset, empty or unknown values
use full. Unknown nonempty values also print a warning.

- full: original DMR decoder diagnostics.
- normal: DMR sync transitions and short LRRP notifications, without the
  routine per-burst trace. A position notification indicates decoding, not
  successful persistence. Check for file errors separately.
- quiet: suppress those notifications as well as DMR traces.

Startup messages, file errors, other protocols and shared subsystems retain
their ordinary output. This is not a global stderr filter or a privacy filter.
Statistics are opt-in. The -J and -L files are independent of verbosity.
Use 'sh tests/dmr_log_test.sh' to exercise the logging helpers.

## DMR_STATS

Set DSD_STATS_INTERVAL to 1..86400 seconds, e.g. 60. Unset, empty or 0
disables reporting. Independent of full/normal/quiet. The decoder polls a
monotonic clock while scanning and processing bursts. No extra thread:
a blocked input or long decoder call can delay a report. elapsed_ms is
the observed interval. partial=1 denotes a final report at orderly shutdown.

- sync: data burst processing attempts plus voice sync entries (not every
  voice continuation). data_sync counts only the data path.
- sync_err: data bursts flagged by CACH/slot or burst FEC/CRC, once per
  burst. Use data_sync as denominator, only when positive.
- fec_err, crc_err: diagnostic occurrences including control checks
  (SLCO, FLCO, multi-block and late entry). Several can occur per burst.
- no_sync: first search timeout after DMR activity. Repeated idle scans
  do not inflate this counter. Lock state persists across reports.
- lrrp: reports reaching the LRRP notification stage. positions is the
  subset passing the TSV coordinate condition, independent of file I/O.

Counters reset each interval. They are not counts of raw console lines,
file appends, unique devices or missed transmissions.

## Optional experimental RTL telemetry

Set DSD_RTL_TELEMETRY=1 and DSD_STATS_INTERVAL=60. Default off.
DMR_STATS keeps its existing fields and appends:

- afc_enabled, afc_samples (complete estimates), accepted, rejected and
  afc_changes (actual changes of the correction, not just accepted estimates).
- last_offset_hz is the most recent pre-correction centroid, even if rejected.
  Check last_accepted before interpreting it. correction_hz is the applied
  digital correction at the last estimate, not a tuner PPM setting.
- excess_dbfs is mean noise-subtracted spectral power across estimates in
  +/-24 kHz before channel filtering. Average in linear units, then convert
  to dBFS. Includes other signals in the span. Not calibrated RSSI.
  No excess gives na. These last-estimate and power fields are omitted
  entirely when afc_samples=0 (including AFC off).
- iq_drops_total (input blocks) and pcm_drops_total (output samples) are
  cumulative since the RTL stream opened, including software queue resets.
  They cannot detect all USB or RF losses.

No additional FFT, thread or logging pipe. The existing demodulator and
decoder share a short lock only to update/copy the measurement window.

### AFC diagnostics in DMR_STATS

Each rejected estimate counts once. afc_reject_no_power means the
noise subtraction left no measurable excess. Otherwise the first failed
gate wins, in order afc_reject_offset (absolute offset above 8000 Hz),
afc_reject_snr (below 6 dB), afc_reject_concentration (below 0.90).
Their sum equals rejected. afc_unstable counts accepted estimates still
waiting for three consistent readings, including initial acquisition.
A stable estimate may leave the correction unchanged.

snr_avg_db, snr_min_db, snr_max_db and concentration_avg use all powered
estimates, including rejected ones. Means are arithmetic in the printed
units. Values are na without such estimates. afc_age_sec is whole monotonic
seconds since the last actual correction change across reporting intervals.
It is na before the first change, after an AFC reset or when disabled.

### Experimental AFC thresholds

With DSD_RTL_AFC=1 the startup log prints effective thresholds. Omit
variables to keep the previous behavior. Invalid values stop startup.

| Environment variable | Default | Inclusive range |
| --- | ---: | ---: |
| DSD_RTL_AFC_MIN_SNR_DB | 6 | -100 to 100 dB |
| DSD_RTL_AFC_MIN_CONCENTRATION | 0.90 | 0 to 1 |
| DSD_RTL_AFC_MAX_OFFSET_HZ | 8000 | 0 to 24000 Hz |
| DSD_RTL_AFC_INITIAL_HZ | 0 | minus to plus DSD_RTL_AFC_MAX_OFFSET_HZ |

With experimental AFC enabled, initial_hz seeds both the controller and
digital mixer before the first block and after a stream discontinuity.
A positive value removes a positive offset. For example, use 7500 for a
measured +7.5 kHz offset. Normal tracking then uses absolute estimates.
The seed does not count as an AFC change or a valid estimate. Hardware
tuning and PPM are unchanged. Set 0 to restore the previous startup.

For a first trial change only DSD_RTL_AFC_MIN_SNR_DB to 4.0.
The interval counters afc_would_accept_3db through afc_would_accept_6db
use the same powered measurements and configured offset and concentration
limits. Only the SNR threshold varies. Counts should decrease or stay equal
as the threshold rises. The counter matching the configured SNR equals
accepted. These counts precede the stability check and do not simulate
correction changes or successful packet decoding. No extra FFT is used.

## Docker configuration and latest snapshot

The image banner shows the first 12 characters of the CI commit. A local
source build without revision metadata falls back to unversioned.

| Variable | Default | Purpose |
| --- | --- | --- |
| DSD_RTL_DSP | legacy | Select experimental for the 48 kHz DSP |
| DSD_RTL_FILTER_HZ | 12500 | Experimental channel width, 4000–24000 Hz |
| DSD_RTL_AFC | 0 | Enable digital tracking with 1 on experimental DSP |
| DSD_LOG_MODE | full | full, normal or quiet |
| DSD_STATS_INTERVAL | 0 | Seconds between reports, 0 disables |
| DSD_RTL_TELEMETRY | 0 | Append RTL metrics with 1 |
| DSD_RTL_AFC_COMPARE | 1 | Set 0 to omit all four simulated acceptance counters |
| DSD_STATS_FILE | unset | Dedicated .json path for the latest snapshot |

For Portainer add the following under environment and set both variables in .env.

```yaml
DSD_STATS_FILE: "${DSD_STATS_FILE}"
DSD_RTL_AFC_COMPARE: "${DSD_RTL_AFC_COMPARE}"
```

```dotenv
DSD_STATS_FILE=/data/stats.json
DSD_RTL_AFC_COMPARE=1
```

Use DSD_STATS_INTERVAL=60 and DSD_RTL_TELEMETRY=1. Use a separate,
writable directory mount, never a single-file bind mount. The snapshot
replaces its destination. Never reuse the TSV or event log path. One writer
per path. Each report, including final partial reports, publishes a sibling
temporary file followed by atomic rename. Readers must reopen the pathname
and check freshness. A failed write emits a warning and leaves the previous
snapshot in place. No history or independent heartbeat is provided.

The JSON object contains timestamp (UTC ISO 8601, end of window) and
values (numeric DMR_STATS fields with na mapped to null). There are no
coordinates or radio IDs. noise_floor_dbfs_bin uses the mean linear
power of the per-estimate median FFT bin within +/-24 kHz, converted to
dBFS per bin at the existing 8192-point resolution. This is an estimate,
not calibrated dBm or integrated channel noise. Without estimates it is null.

The deployment uses TZ=Europe/Rome. Compose interpolates DSD_MODE=-ft,
DSD_OUTPUT=null, RTL_DEVICE=0, RTL_FREQ=460.2125M, RTL_GAIN=19, RTL_PPM=0,
RTL_BW=12, RTL_SQUELCH=0 and RTL_VOLUME=2 into the existing command.
The tested experimental settings use filter width 12500 Hz, AFC enabled,
initial offset +7500 Hz, SNR 4 dB, concentration 0.90 and limit 8000 Hz.
These settings describe one installation. Initial offset is receiver specific.

## Rollback reference for the 24-hour test

- Git commit `f29fd575af6ccb0c07a0321da52e6493e69abf68`
- Docker tag `experimental-rtl-dsp-20261221-142953`
- Registry digest `sha256:f0cc76f3fc4ea2fd971b1cb7441e06ab8ecf529e2f9d905c9bb9d70420a73747`

Build 37 does not update stats.json. Check the timestamp before consuming
a snapshot after rolling back or disabling statistics.

## Optional Linux rotation for -L and -J

The experimental Docker image builds with `-DDSD_FILE_ROTATION=ON`
(C++17, Linux renameat2, threads and zlib). Runtime rotation is off unless
explicitly enabled. Pass the following environment to the dsd-fme service:

```dotenv
DSD_ROTATION_ENABLED=1
DSD_ROTATION_TIME=00:00
DSD_ROTATION_COMPRESS=1
DSD_ARCHIVE_DIR=/data/archive
DSD_LRRP_RETENTION_DAYS=30
DSD_LRRP_MAX_SIZE_MB=10
DSD_EVENTS_RETENTION_DAYS=15
DSD_EVENTS_MAX_SIZE_MB=20
DSD_ARCHIVE_MAX_SIZE_MB=500
```

All values except the enable switch above are the defaults. Use positive
integers for sizes (MiB) and retention days. Use local HH:MM and set TZ,
for example Europe/Rome. Invalid settings disable rotation with a diagnostic.
Use a dedicated absolute archive directory on the same filesystem as both
outputs, a single decoder per directory and fixed command-line paths.
Do not run external rotation on these files. Avoid symlinks.

The live scanner checks nonempty files before startup messages and then
roughly once per second. It rolls at the local boundary or size threshold.
After restart the last write time determines the initial period. A writer
finishes its record before rename and recreation. Readers should drain
the old descriptor and reopen the new inode from offset zero. The active
path can briefly be missing. There is no copytruncate or archive manifest.
An offline reader that skips archives can miss positions across rotations.

The maintenance thread compresses closed files outside the writer lock,
publishing gzip only after a successful close and sync. It retries unfinished
raw files. Archives are named lrrp/lrrp-YYYYMMDD-NNNNNN.tsv[.gz] and
events/events-YYYYMMDD-NNNNNN.log[.gz] under the configured directory.
Those names are reserved for automatic deletion. Every minute and after
rotation, retention uses file mtime (preserved during compression), then
the oldest archives across both streams are removed until within budget.
Active files, temporary compression space and Docker console logs are
outside the quota. These are polling thresholds, not hard disk quotas.
Monitor rotation warnings and free space, especially on filesystem errors.
The atomic stats.json snapshot is unaffected.
