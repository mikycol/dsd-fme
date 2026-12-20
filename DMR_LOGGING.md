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
No statistics timer is enabled. The -J and -L files are independent of verbosity.
Use 'sh tests/dmr_log_test.sh' to exercise the logging helpers.
