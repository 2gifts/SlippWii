/* slippi_online/so_sched.h
 * Poll-window scheduling helper, 5-stage pad send timing (with urgent-ACK
 * split), and B0-to-next-EXI inter-arrival histogram (platform-independent,
 * unit-tested on PC).
 */
#ifndef SO_SCHED_H
#define SO_SCHED_H

#include "global.h"

/* Hollywood timer constants for the rollback engine's VI-line pad reads
 * (rollback.c, T_POLL_HW; 16683 us at 526.7 ns/tick). */
#define SO_HW_TICKS_PER_FIELD 31675u	/* 16683 us at 526.7 ns */
#define SO_HW_POLL_EARLY 380u		/* 200 us */
#define SO_HW_POLL_LATE 1900u		/* 1 ms */
#define SO_HW_WATCH_EARLY 114u		/* 60 us */
#define SO_HW_WATCH_LATE 190u		/* 100 us */
#define SO_HW_PAD_SOON 3800u		/* 2 ms */
#define SO_PAD_OUT_US 600u		/* a pad's way from its read to the sender, at most as a rule */

/* Returns 1 while a refresh's 0xB0 poll is expected: from SO_HW_POLL_EARLY
 * before the pad read until either 0xB0 for this poll_hw is serviced
 * (done_hw == poll_hw) or SO_HW_POLL_LATE passes. If a full refresh elapses
 * without poll_hw changing (elapsed >= SO_HW_TICKS_PER_FIELD - SO_HW_POLL_EARLY),
 * re-arms automatically for the next refresh. Returns 0 when poll_hw == 0. */
int so_hw_poll_due(u32 now_hw, u32 poll_hw, u32 done_hw);
/* The ticks left of the time in which that poll's command comes, if the game is on time: from SO_HW_WATCH_EARLY before the
 * pad read to SO_HW_WATCH_LATE after it. 0: not now, or it has been, or poll_hw is 0. */
u32 so_hw_watch(u32 now_hw, u32 poll_hw, u32 done_hw);
/* How long until that starts again, in ticks (0: it has, or poll_hw is 0). */
u32 so_hw_poll_in(u32 now_hw, u32 poll_hw);
/* How long, in us, until the pad about to be read is with the sender: 0 when that is more than SO_HW_PAD_SOON away, or the
 * game has not read one for two refreshes. */
u32 so_hw_pad_soon(u32 now_hw, u32 poll_hw);

/* 5-stage pad send timing (zero per-frame logging, summarized once per game):
 *   Stage 0: pad enqueued in pad_queue (so_client_queue_pad)
 *   Stage 1: NetworkThread dequeues pad (send_queued_pads)
 *   Stage 2: ENet/socket enqueues datagram in tx_ring (send_on)
 *   Stage 3: SenderThread enters IOS_Ioctlv(SENDTO)
 *   Stage 4: SenderThread returns from IOS_Ioctlv(SENDTO)
 * Deltas: [0] 0->1 (q->net), [1] 1->2 (enet), [2] 2->3 (txq),
 *         [3] 3->4 (sendto), [4] 0->4 (total).
 * txq_split: [0] idle (no urgent ACK busy or preempting), [1] ack_busy. */
#define SO_SEND_STAGE_COUNT 5

typedef struct {
	u32 count;
	u64 sum_us[SO_SEND_STAGE_COUNT];
	u32 max_us[SO_SEND_STAGE_COUNT];
	u32 txq_count[2];
	u64 txq_sum_us[2];
	u32 txq_max_us[2];
} SoSendStages;

void so_send_stages_reset(SoSendStages *s);
void so_send_stages_record(SoSendStages *s, u64 t0, u64 t1, u64 t2, u64 t3, u64 t4, int ack_busy);

/* B0-to-next-EXI-command inter-arrival histogram:
 *   [0] <250 us, [1] 250-500, [2] 500-1000, [3] 1000-2000, [4] 2000+ us. */
#define SO_B0_GAP_BUCKETS 5

typedef struct {
	u64 b0_us;
	u32 hist[SO_B0_GAP_BUCKETS];
	u32 count;
	u32 min_us;
	u8 min_cmd;
	u8 armed;
} SoB0GapHist;

void so_b0_gap_reset(SoB0GapHist *h);
void so_b0_gap_mark_b0(SoB0GapHist *h, u64 now_us);
void so_b0_gap_on_exi(SoB0GapHist *h, u64 now_us, u8 cmd);

#endif
