# Experimental RTL monitoring (Linux)

Headless experimental RTL only. The Docker image defaults to
DSD_LOG_MODE=summary and DSD_STATS_INTERVAL=60. Native runs without these
variables keep the original stderr. Set DSD_LOG_MODE=full to retain individual
messages as well as statistics. DSD_STATS_INTERVAL=0 restores unfiltered
stderr without statistics. Valid nonzero intervals are 1–86400 seconds.

The reader counts diagnostic lines, not unique packets. sync_err counts Sync
lines containing ERR. fec_err and crc_err include separate messages, so do not
divide their sum by sync. no_sync counts notifications. positions counts Lat
lines, not confirmed file writes. partial=1 denotes the last incomplete interval.
In summary mode, after the first Sync, only periodic counters and selected
warnings/errors are forwarded. Use full mode for troubleshooting. The filter
does not reduce formatting work inside the decoder.

When experimental AFC is enabled, the latest centroid estimate (including
rejected candidates), correction and noise-subtracted spectral power within
+/-24 kHz are reported. Power is relative to ADC full scale, not calibrated RSSI.
IQ block and PCM sample discard counters are cumulative and include queue resets.

The runtime image includes tzdata. Set TZ=Europe/Rome for local time in the
two append-only files. Docker timestamps remain UTC. Record the deployment
boundary when combining older UTC rows with local rows. LRRP positions are
written immediately to event history using the same reception time as TSV.
The two file appends are independent, not transactional.
