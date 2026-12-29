/* slippi_online/so_sched.c
 * Poll-window scheduling helper, 5-stage pad send timing (with urgent-ACK
 * split), and B0-to-next-EXI inter-arrival histogram (see so_sched.h).
 */
#include "so_sched.h"
#include "string.h"

int so_hw_poll_due(u32 now_hw, u32 poll_hw, u32 done_hw)
{
	u32 elapsed, phase;
	if (!poll_hw)
		return 0;
	elapsed = now_hw - poll_hw;
	if (poll_hw == done_hw && elapsed < SO_HW_TICKS_PER_FIELD - SO_HW_POLL_EARLY)
		return 0;
	phase = elapsed % SO_HW_TICKS_PER_FIELD;
	return phase >= SO_HW_TICKS_PER_FIELD - SO_HW_POLL_EARLY || phase <= SO_HW_POLL_LATE;
}

u32 so_hw_watch(u32 now_hw, u32 poll_hw, u32 done_hw)
{
	u32 elapsed = now_hw - poll_hw, phase;
	if (!poll_hw || (poll_hw == done_hw && elapsed < SO_HW_TICKS_PER_FIELD - SO_HW_WATCH_EARLY))
		return 0;
	phase = (elapsed + SO_HW_WATCH_EARLY) % SO_HW_TICKS_PER_FIELD;
	return phase < SO_HW_WATCH_EARLY + SO_HW_WATCH_LATE ? SO_HW_WATCH_EARLY + SO_HW_WATCH_LATE - phase : 0;
}

u32 so_hw_pad_soon(u32 now_hw, u32 poll_hw)
{
	u32 elapsed = now_hw - poll_hw, left = SO_HW_TICKS_PER_FIELD - elapsed % SO_HW_TICKS_PER_FIELD;
	if (!poll_hw || elapsed >= 2 * SO_HW_TICKS_PER_FIELD || left > SO_HW_PAD_SOON)
		return 0;
	return left * 10 / 19 + SO_PAD_OUT_US;	/* 526.7 ns */
}

u32 so_hw_poll_in(u32 now_hw, u32 poll_hw)
{
	u32 phase;
	if (!poll_hw)
		return 0;
	phase = (now_hw - poll_hw) % SO_HW_TICKS_PER_FIELD;
	return phase < SO_HW_TICKS_PER_FIELD - SO_HW_WATCH_EARLY ? SO_HW_TICKS_PER_FIELD - SO_HW_WATCH_EARLY - phase : 0;
}

void so_send_stages_reset(SoSendStages *s)
{
	memset(s, 0, sizeof(*s));
}

static u32 diff_clamped(u64 a, u64 b)
{
	return b >= a ? (u32)(b - a) : 0u;
}

void so_send_stages_record(SoSendStages *s, u64 t0, u64 t1, u64 t2, u64 t3, u64 t4, int ack_busy)
{
	u32 d[SO_SEND_STAGE_COUNT];
	int i, k = ack_busy ? 1 : 0;
	d[0] = diff_clamped(t0, t1);
	d[1] = diff_clamped(t1, t2);
	d[2] = diff_clamped(t2, t3);
	d[3] = diff_clamped(t3, t4);
	d[4] = diff_clamped(t0, t4);
	for (i = 0; i < SO_SEND_STAGE_COUNT; i++) {
		s->sum_us[i] += d[i];
		if (d[i] > s->max_us[i])
			s->max_us[i] = d[i];
	}
	s->txq_count[k]++;
	s->txq_sum_us[k] += d[2];
	if (d[2] > s->txq_max_us[k])
		s->txq_max_us[k] = d[2];
	s->count++;
}

void so_b0_gap_reset(SoB0GapHist *h)
{
	memset(h, 0, sizeof(*h));
}

void so_b0_gap_mark_b0(SoB0GapHist *h, u64 now_us)
{
	h->b0_us = now_us;
	h->armed = 1;
}

void so_b0_gap_on_exi(SoB0GapHist *h, u64 now_us, u8 cmd)
{
	u32 gap;
	int b;
	if (!h->armed)
		return;
	h->armed = 0;
	gap = diff_clamped(h->b0_us, now_us);
	b = gap < 250 ? 0 : gap < 500 ? 1 : gap < 1000 ? 2 : gap < 2000 ? 3 : 4;
	h->hist[b]++;
	if (h->count == 0 || gap < h->min_us) {
		h->min_us = gap;
		h->min_cmd = cmd;
	}
	h->count++;
}
