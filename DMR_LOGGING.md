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
