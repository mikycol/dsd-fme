#ifndef DSD_FME_DMR_STATS_H
#define DSD_FME_DMR_STATS_H
// All calls belong to the decoder thread. No timers, signals or RTL callbacks.
void dmr_stats_init(const char *value);
void dmr_stats_poll(void);
void dmr_stats_finish(void);
void dmr_stats_sync(int data);
void dmr_stats_loss(void);
void dmr_stats_fec(int burst);
void dmr_stats_crc(int burst);
void dmr_stats_lrrp(int position);
#endif
