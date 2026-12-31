/* slippi_online/so_pads.c
 * Pad exchange bookkeeping (see so_pads.h).
 */
#include "so_pads.h"
#include "so_util.h"
#include "string.h"

#define MSG_PAD 0x80
#define PAD_HEADER_SIZE 14	/* id, frame, player index, checksum frame, checksum */

u8 so_pad_wire = SO_PAD_INPUT;

/* ---- local pads ---------------------------------------------------------- */

void so_local_pads_reset(SoLocalPads *q)
{
	q->head = 0;
	q->count = 0;
}

int so_local_pads_push(SoLocalPads *q, const SoLocalPad *pad)
{
	if (q->count && pad->frame <= q->ring[(q->head - 1) % SO_LOCAL_PAD_RING].frame)
		return 0;
	q->ring[q->head % SO_LOCAL_PAD_RING] = *pad;
	q->head++;
	if (q->count < SO_LOCAL_PAD_RING)
		q->count++;
	return 1;
}

const SoLocalPad *so_local_pads_at(const SoLocalPads *q, u32 i)
{
	if (i >= q->count)
		return NULL;
	return &q->ring[(q->head - 1 - i) % SO_LOCAL_PAD_RING];
}

const SoLocalPad *so_local_pads_newest(const SoLocalPads *q)
{
	return so_local_pads_at(q, 0);
}

void so_local_pads_drop_acked(SoLocalPads *q, s32 min_acked_frame)
{
	const SoLocalPad *newest = so_local_pads_newest(q);
	if (!newest)
		return;
	if (min_acked_frame < newest->frame - SO_PADS_MAX_PER_PACKET)
		min_acked_frame = newest->frame - SO_PADS_MAX_PER_PACKET;
	while (q->count > 0 && so_local_pads_at(q, q->count - 1)->frame < min_acked_frame)
		q->count--;
}

/* (the pads from the `first`th newest on) */
static int encode_from(const SoLocalPads *q, u32 first, u8 player_idx, u8 *out, int size)
{
	const SoLocalPad *newest = so_local_pads_at(q, first);
	u32 i, n = q->count - first;
	if (!newest)
		return 0;
	if (size < PAD_HEADER_SIZE + (int)n * so_pad_wire)
		return -1;
	out[0] = MSG_PAD;
	so_put_u32(out + 1, (u32)newest->frame);
	out[5] = player_idx;
	so_put_u32(out + 6, (u32)newest->checksum_frame);
	so_put_u32(out + 10, newest->checksum);
	for (i = 0; i < n; i++)
		memcpy(out + PAD_HEADER_SIZE + i * so_pad_wire, so_local_pads_at(q, first + i)->pad, so_pad_wire);
	return PAD_HEADER_SIZE + (int)n * so_pad_wire;
}

int so_local_pads_encode(const SoLocalPads *q, u8 player_idx, u8 *out, int size)
{
	return encode_from(q, 0, player_idx, out, size);
}

int so_local_pads_encode_again(const SoLocalPads *q, s32 frame, u8 player_idx, u8 *out, int size)
{
	u32 i;
	for (i = 0; i < q->count; i++)
		if (so_local_pads_at(q, i)->frame == frame)
			return encode_from(q, i, player_idx, out, size);
	return 0;
}

/* ---- remote pads --------------------------------------------------------- */

void so_remote_pads_reset(SoRemotePads *q)
{
	q->head_frame = 0;
	q->count = 0;
}

int so_remote_pads_add(SoRemotePads *q, s32 newest_frame, const u8 *pads, u32 pad_bytes)
{
	s64 to_copy = (s64)newest_frame - (s64)q->head_frame;
	s64 i;
	if (to_copy > SO_PADS_MAX_PER_PACKET || to_copy * so_pad_wire > (s64)pad_bytes)
		return -1;
	if (to_copy <= 0)
		return 0;	/* an old packet: nothing new */
	/* Oldest first, so the ring stays in frame order. */
	for (i = to_copy - 1; i >= 0; i--) {
		s32 frame = (s32)(newest_frame - i);
		u8 *slot = q->pads[(u32)frame % SO_REMOTE_PAD_RING];
		memset(slot, 0, SO_PAD_SIZE);
		memcpy(slot, pads + i * so_pad_wire, so_pad_wire);
		if (q->count < SO_REMOTE_PAD_RING)
			q->count++;
	}
	q->head_frame = newest_frame;
	return (int)to_copy;
}

s32 so_pad_msg_first(const u8 *m, u32 len, s32 head, s32 most)
{
	u32 newest, n;
	if (len < 14)
		return 0;
	newest = so_get_u32(m + 1);
	n = newest - (u32)head;	/* (as so_remote_pads_add: 1 to 128 new frames, room for them) */
	if (n - 1 >= SO_PADS_MAX_PER_PACKET || n * so_pad_wire > len - 14)
		return 0;
	return (s32)(n > (u32)most ? newest - (u32)most + 1 : (u32)head + 1);
}

void so_remote_pads_push(SoRemotePads *q, s32 frame, const u8 *pad)
{
	memcpy(q->pads[(u32)frame % SO_REMOTE_PAD_RING], pad, SO_PAD_SIZE);
	if (q->count < SO_REMOTE_PAD_RING)
		q->count++;
	q->head_frame = frame;
}

int so_remote_pads_get(const SoRemotePads *q, s32 frame, u8 *out)
{
	if (q->count == 0 || frame > q->head_frame || frame <= q->head_frame - (s32)q->count)
		return -1;
	memcpy(out, q->pads[(u32)frame % SO_REMOTE_PAD_RING], SO_PAD_SIZE);
	return 0;
}

void so_remote_pads_repeat(SoRemotePads *q, s32 frame)
{
	u8 pad[SO_PAD_SIZE];
	memset(pad, 0, sizeof(pad));
	if (!q->count)
		so_remote_pads_push(q, 0, pad);
	so_remote_pads_get(q, q->head_frame, pad);
	while (q->head_frame < frame)
		so_remote_pads_push(q, q->head_frame + 1, pad);
}

/* ---- a lost player's inputs ---------------------------------------------- */

int so_drop_report_encode(const SoRemotePads *q, u8 *out)
{
	u8 pad[SO_PAD_SIZE];
	u32 n = q->count < SO_DROP_REPORT_INPUTS ? q->count : SO_DROP_REPORT_INPUTS, i;
	so_put_u32(out, n ? (u32)q->head_frame : 0);
	out[4] = (u8)n;
	for (i = 0; i < n; i++) {
		so_remote_pads_get(q, q->head_frame - (s32)i, pad);
		memcpy(out + 5 + i * so_pad_wire, pad, so_pad_wire);
	}
	return (int)(5 + n * so_pad_wire);
}

int so_drop_report_apply(SoRemotePads *q, s32 last, const u8 *inputs, u32 count)
{
	s32 head = q->count ? q->head_frame : 0, f;
	u8 pad[SO_PAD_SIZE];
	if ((s64)last - head > SO_PADS_MAX_PER_PACKET)
		return -1;
	for (f = head + 1; f <= last; f++) {
		u32 i = (u32)(last - f);
		memset(pad, 0, sizeof(pad));
		if (i < count)
			memcpy(pad, inputs + i * so_pad_wire, so_pad_wire);
		else if (q->count)
			so_remote_pads_get(q, q->head_frame, pad);
		so_remote_pads_push(q, f, pad);
	}
	return last > head ? (int)(last - head) : 0;
}

/* ---- ack timers ---------------------------------------------------------- */

void so_ack_timers_reset(SoAckTimers *t)
{
	t->head = 0;
	t->count = 0;
}

void so_ack_timers_push(SoAckTimers *t, s32 frame, u64 sent_us)
{
	u32 slot = (t->head + t->count) % SO_ACK_TIMER_RING;
	if (t->count == SO_ACK_TIMER_RING) {
		/* Full: forget the oldest send. */
		t->head = (t->head + 1) % SO_ACK_TIMER_RING;
		t->count--;
	}
	t->frame[slot] = frame;
	t->sent_us[slot] = sent_us;
	t->count++;
}

s64 so_ack_timers_ack(SoAckTimers *t, s32 frame, u64 now_us)
{
	u64 sent;
	while (t->count > 0 && t->frame[t->head] < frame) {
		t->head = (t->head + 1) % SO_ACK_TIMER_RING;
		t->count--;
	}
	if (t->count == 0 || t->frame[t->head] != frame)
		return -1;
	sent = t->sent_us[t->head];
	t->head = (t->head + 1) % SO_ACK_TIMER_RING;
	t->count--;
	return (s64)(now_us - sent);
}

u32 so_ack_timers_over_us(const SoAckTimers *t, u64 now_us, u32 ping_us)
{
	u64 age;
	if (!t->count)
		return 0;
	age = now_us - t->sent_us[t->head];
	return age > ping_us ? (u32)(age - ping_us) : 0;
}

/* ---- time sync ----------------------------------------------------------- */

void so_time_sync_reset(SoTimeSync *s)
{
	s->count = 0;
	s->next = 0;
}

void so_time_sync_add(SoTimeSync *s, s32 offset_us)
{
	s->samples[s->next] = offset_us;
	s->next = (s->next + 1) % SO_TIME_SYNC_SAMPLES;
	if (s->count < SO_TIME_SYNC_SAMPLES)
		s->count++;
}

s32 so_time_sync_offset(const SoTimeSync *s, int *valid)
{
	s32 sorted[SO_TIME_SYNC_SAMPLES];
	u32 n = s->count, i, j, trim;
	s64 sum = 0;
	for (i = 0; i < n; i++) {
		/* Insertion sort: at most 30 values. */
		s32 v = s->samples[i];
		for (j = i; j > 0 && sorted[j - 1] > v; j--)
			sorted[j] = sorted[j - 1];
		sorted[j] = v;
	}
	trim = n / 3;
	if (n - 2 * trim == 0) {
		*valid = 0;
		return 0;
	}
	for (i = trim; i < n - trim; i++)
		sum += sorted[i];
	*valid = 1;
	return (s32)(sum / (s64)(n - 2 * trim));
}

s32 so_time_sync_recent(const SoTimeSync *s, int *valid)
{
	s32 a, b, c;
	*valid = s->count >= 3;
	if (!*valid)
		return 0;
	a = s->samples[(s->next + SO_TIME_SYNC_SAMPLES - 1) % SO_TIME_SYNC_SAMPLES];
	b = s->samples[(s->next + SO_TIME_SYNC_SAMPLES - 2) % SO_TIME_SYNC_SAMPLES];
	c = s->samples[(s->next + SO_TIME_SYNC_SAMPLES - 3) % SO_TIME_SYNC_SAMPLES];
	if (a > b) {
		s32 t = a;
		a = b;
		b = t;
	}
	return c < a ? a : c > b ? b : c;
}

s32 so_time_sync_sample(u64 arrived_us, u32 ping_us, s32 remote_frame, s32 local_frame, u64 local_sent_us)
{
	s64 remote_sent_us = (s64)arrived_us - (s64)(ping_us / 2);
	s64 frame_diff_us = (s64)SO_FRAME_US * ((s64)local_frame - (s64)remote_frame);
	return (s32)(remote_sent_us - (s64)local_sent_us + frame_diff_us);
}

s32 so_input_late(s32 late_us, s32 offset_us, u32 ping_us, s32 delay)
{
	s32 us = offset_us + (s32)(ping_us / 2) - delay * SO_FRAME_US;
	if (us > SO_INPUT_LATE_MOST_US)
		us = SO_INPUT_LATE_MOST_US;
	if (us < -SO_INPUT_LATE_MOST_US)
		us = -SO_INPUT_LATE_MOST_US;
	return late_us + (us - late_us) / 4;
}

void so_ping_mid_add(SoPingMid *p, u32 rtt_us)
{
	u32 sorted[SO_PING_MID], n, i, k;
	p->us[p->added++ % SO_PING_MID] = rtt_us;
	p->game++;
	n = p->added < SO_PING_MID ? p->added : SO_PING_MID;
	for (i = 0; i < n; i++) {
		for (k = i; k > 0 && sorted[k - 1] > p->us[i]; k--)
			sorted[k] = sorted[k - 1];
		sorted[k] = p->us[i];
	}
	p->mid = sorted[(n - 1) / 2];
	if (n < SO_PING_MID)
		return;
	p->spread += ((s32)(sorted[n - 2] - sorted[1]) - p->spread) / 32;
	p->unsteady = p->spread > (p->unsteady ? SO_PING_STEADY_US : SO_PING_UNSTEADY_US);
}

/* ---- frames a refresh sooner: the ping's part ----------------------------- */

u32 so_direct_mode(u32 ping_us, s32 limit_ms, s32 try_ms, u32 was)
{
	s32 ping_ms = (s32)(ping_us / 1000);
	if (limit_ms > 0 && ping_ms < limit_ms + (was == 1 ? 5 : 0))
		return 1;
	if (try_ms > 0 && limit_ms + try_ms > 0 && ping_ms < limit_ms + try_ms + (was == 3 ? 5 : 0))
		return 3;
	return 0;
}

s32 so_net_deep(u32 ping_us, s32 delay)
{
	s32 n = ((s32)(ping_us / 2) - delay * SO_FRAME_US + SO_NET_DEEP_US) / SO_FRAME_US + 1;
	return n < 5 ? 5 : n > 7 ? 7 : n;
}

u32 so_direct_band(u32 ping_us, s32 limit_ms, s32 try_ms, s32 early_ms, u8 *was)
{
	u8 prev = was ? *was : 0;
	u32 prev_step0 = prev == 1 ? 1u : (prev == 3 ? 3u : 0u);
	u32 mode = so_direct_mode(ping_us, limit_ms, try_ms, prev_step0);
	u32 early = 0;
	if (!mode && early_ms > 0 &&
	    so_direct_mode(ping_us, limit_ms + early_ms, 0, (prev & 0x7Fu) == 1u ? 1u : 0u) == 1u) {
		mode = 1u;
		early = 0x400u;
	}
	if (was)
		*was = (u8)(mode | (early ? 0x80u : 0u));
	return mode | early;
}

u32 so_direct_in_game(SoDirectGame *g, u32 tick, const SoPingMid *ping, s32 limit_ms, s32 try_ms, s32 early_ms, u8 *was)
{
	int begun = tick >= SO_DIRECT_BEGIN && (g->sure || (tick > SO_DIRECT_UP_LAST && g->word != 3));
	u8 state = *was;
	u32 word;
	if (begun && (g->word || tick > SO_DIRECT_UP_LAST)) {
		*was = g->was;
		return g->word;
	}
	word = ping->mid ? so_direct_band(ping->mid, limit_ms, try_ms, early_ms, &state) : 3;
	if (begun && word != 1)
		return 0;
	/* (the step is the engine's from that tick on: a ping that comes later can't change it) */
	if (tick >= SO_DIRECT_BEGIN && (word & 0xFF) == 1)
		word = 1 | (g->word & 0x400);
	g->word = word;
	g->was = state;
	g->sure = begun || ping->game >= SO_PING_SURE;
	return word;
}

/* ---- an opponent's games ------------------------------------------------- */

void so_peer_connected(SoPeerGames *g, const char *connect_code)
{
	u32 h = 2166136261u;	/* (FNV-1a) */
	for (; *connect_code; connect_code++)
		h = (h ^ (u8)*connect_code) * 16777619u;
	g->connected = h;
}

void so_peer_game_started(SoPeerGames *g)
{
	if (g->played != g->connected) {
		g->played = g->connected;
		g->games = 0;
	}
	if (g->games < 0xFFFFFFFFu)
		g->games++;
}

int so_peer_first_game(const SoPeerGames *g)
{
	return g->played != g->connected || g->games < 2;
}

/* ---- the second pad packet's gap ------------------------------------------- */

int so_startup_high_ping(u32 ping_us, u8 delay, int off_step)
{
	s32 eff_ms;
	if (!ping_us || off_step)
		return 0;
	eff_ms = (s32)(ping_us / 1000) - ((s32)delay - 1) * 33;
	return eff_ms >= SO_STARTUP_PING_MS;
}

int so_startup_hold_1f(u32 ping_us, u8 delay, int off_step, s32 offset_us, s32 shift_us)
{
	return shift_us > 0 && so_startup_high_ping(ping_us, delay, off_step) &&
		offset_us + shift_us - SO_FRAME_US >= SO_STARTUP_HOLD_LEAST_US;
}

s32 so_start_offsets(SoStartOffsets *o, s32 frame, s32 newest_offset_us)
{
	u32 i;
	if (frame != o->last && frame >= SO_START_OFFSETS_FROM && o->n < SO_START_OFFSETS &&
	    !(o->n && newest_offset_us == o->read)) {
		o->read = newest_offset_us;
		for (i = o->n++; i > 0 && o->us[i - 1] > newest_offset_us; i--)
			o->us[i] = o->us[i - 1];
		o->us[i] = newest_offset_us;
	}
	o->last = frame;
	return o->n ? o->us[(o->n - 1) / 2] : newest_offset_us;
}

void so_echo_room(SoEchoSteer *s, u32 pass3, s32 ping_us)
{
	u32 n = pass3 >> 16, us = pass3 & 0xFFFF;
	u32 most = n < SO_ECHO_ROOM_SOON ? SO_ECHO_ROOM_FIRST_US : n < SO_ECHO_ROOM_SURE ? SO_ECHO_ROOM_SOON_US : SO_ECHO_ROOM_US;
	s32 way = ping_us / 2 - SO_ECHO_NEED_US, own = SO_ECHO_OWN_US, to;
	s->tight = n >= SO_ECHO_ROOM_PASSES && us > most;
	s->light = n >= SO_ECHO_LIGHT_PASSES && us < SO_ECHO_LIGHT_US;
	/* (one with a lead keeps it until there is no room: Ice Climbers' passes at 116 ms, 11.2 to 11.7 ms with it, had it
	 * taken and given back 20 times a game) */
	s->heavy = s->tight || (!s->to && n >= SO_ECHO_LIGHT_PASSES && us >= SO_ECHO_LIGHT_US);
	for (; way > SO_FRAME_US + SO_ECHO_LEAD_FROM_US; way -= SO_FRAME_US)
		own -= SO_ECHO_OWN_LESS_US;
	own -= way;
	to = way < SO_ECHO_LEAD_FROM_US ? 0 : way < SO_ECHO_LEAD_LEAST_US ? SO_ECHO_LEAD_LEAST_US : way;
	if (to > SO_ECHO_LEAD_US)
		to = SO_ECHO_LEAD_US;
	if (to > own)
		to = own;
	if (s->heavy || to < SO_ECHO_LEAD_LEAST_US || way - to > SO_ECHO_SHORT_US + (s->to ? SO_ECHO_SHORT_BACK_US : 0))
		to = 0;
	s->to = (s16)to;
	way = (way > 0 ? way - SO_FRAME_US : way) + SO_ECHO_LAG_SPARE_US;
	s->from = to ? to - SO_ECHO_PULL_BACK_US : way < -SO_ECHO_PULL_BACK_US ? way : -SO_ECHO_PULL_BACK_US;
}

int so_echo_pull(SoEchoSteer *s, s32 frame, s32 offset_us, int may)
{
	if (frame < SO_ECHO_PULL_SEED) {
		s->pull = s->lead_known = 0;
		s->pulled = s->pulls = s->far = 0;
		return 0;
	}
	if (!s->lead_known) {
		s->lead_known = 1;
		s->lead = offset_us;
	}
	s->lead += (offset_us - s->lead) / 16;
	if (!may || s->gap != SO_ECHO_US || s->pulled >= SO_ECHO_PULL_MOST || frame < SO_ECHO_PULL_FROM)
		return s->pull = 0;
	if (!s->pull && s->lead < s->from) {
		s->pull = 1;
		s->pulls++;
	}
	if (s->pull) {
		s->pulled++;
		s->pull = s->lead < s->to - (s->pull == 2 ? SO_ECHO_FAR_OFF_US : SO_ECHO_FAR_US) ? 2 : 1;
		s->far += s->pull == 2;
		if (s->lead >= s->to)
			s->pull = s->pulled = 0;
	}
	return s->pull;
}

u32 so_echo_hold(const SoEchoSteer *s)
{
	if (s->gap != SO_ECHO_US || s->heavy)
		return s->gap;
	return 2 * s->to > SO_ECHO_LEAST_US ? 2 * (u32)s->to : SO_ECHO_LEAST_US;
}

u32 so_echo_second(const SoEchoSteer *s, s32 frame)
{
	u32 hold = so_echo_hold(s);
	if (s->pull == 2)
		return SO_ECHO_FAR_GAP_US;
	if (s->pull)
		return s->to > SO_ECHO_PULL_US - SO_ECHO_PULL_OVER_US ? (u32)s->to + SO_ECHO_PULL_OVER_US : SO_ECHO_PULL_US;
	if (hold <= SO_ECHO_CLEAR_US)
		return hold;
	return frame % SO_ECHO_AFTER_BUT ? SO_ECHO_AFTER_US : 0;
}

u32 so_echo_steer(SoEchoSteer *s, s32 frame, s32 behind, int off_step, int pre_ok)
{
	if (frame < (pre_ok && !off_step ? SO_ECHO_PRE_FROM : SO_ECHO_FROM)) {
		s->gap = SO_ECHO_US;
		s->deep = 0;
		s->fast_deep = 0;
		s->calm_until = 0;
		s->low = 255;
		s->low_last = 0;
		return s->gap;
	}
	if (frame < SO_ECHO_FROM) {
		if (behind < s->low)
			s->low = behind < 0 ? 0 : (u8)(behind > 254 ? 254 : behind);
		if (behind >= SO_NET_DEEP && behind >= s->low_last + SO_NET_OVER) {
			s->fast_deep = 0;
			s->calm_until = frame + SO_NET_GRACE;
		} else if (behind > 1 && frame >= s->calm_until && s->fast_deep < SO_ECHO_PRE_MAX) {
			s->fast_deep++;
		}
		return s->gap;
	}
	if (off_step)
		return s->gap = SO_ECHO_STEP_US;
	if (behind < s->low)
		s->low = behind < 0 ? 0 : (u8)(behind > 254 ? 254 : behind);
	if (behind >= SO_NET_DEEP && behind >= s->low_last + SO_NET_OVER) {
		s->deep = 0;
		s->fast_deep = 0;
		s->calm_until = frame + SO_NET_GRACE;
	} else if (behind > 1 && frame >= s->calm_until) {
		if (frame >= SO_ECHO_STEADY_FROM && s->deep < 255)
			s->deep++;
		if (frame <= SO_ECHO_FAST_UNTIL && s->fast_deep < 255)
			s->fast_deep++;
	}
	if (frame <= SO_ECHO_FAST_UNTIL && !(frame & 31)) {
		int stepped = 0;
		if (s->fast_deep >= SO_ECHO_FAST_DEEP && s->tight) {
			s->gap = s->gap > 2000 ? (u16)(s->gap - 2000) : 0;
			s->deep = 0;
			stepped = 1;
		} else if (s->light && s->gap < SO_ECHO_US) {
			s->gap += 2000;
		}
		s->fast_deep = 0;
		if (frame & 127)
			return s->gap;
		if (stepped) {
			s->low_last = s->low;
			s->low = 255;
			return s->gap;
		}
	}
	if (frame & 127)
		return s->gap;
	if (s->deep >= 4 && s->tight)
		s->gap = s->gap > 2000 ? (u16)(s->gap - 2000) : 0;
	else if (s->light && s->gap < SO_ECHO_US && frame > SO_ECHO_FAST_UNTIL)
		s->gap += 2000;
	s->deep = 0;
	s->fast_deep = 0;
	s->low_last = s->low;
	s->low = 255;
	return s->gap;
}

/* ---- the start's ACK steer ------------------------------------------------- */

int so_startup_hold_open(const SoStartSteer *s, s32 frame, u32 tick)
{
	return frame >= SO_STARTUP_HOLD_FROM && s->last < SO_STEER_FIRST && tick < SO_DIRECT_BEGIN;
}

s32 so_start_steer_coming(const SoStartSteer *s)
{
	s32 app = s->n ? s->sum / s->n : 0;
	s32 gain = s->rate * (SO_TIME_SYNC_SAMPLES - (s->last % SO_TIME_SYNC_SAMPLES));
	return gain + (app <= 0 ? 0 : app > 50000 ? 5000 : app / 10);
}

int so_start_steer_step(SoStartSteer *s, s32 frame, s32 newest_offset_us, u32 echo_gap,
			s32 poll_shift_us, int fast_startup)
{
	s32 drop = (SO_ECHO_US - (s32)echo_gap) / 2;
	s32 level = SO_STEER_LEVEL - drop, to = SO_STEER_TO_US - drop;
	s32 m, xb, want, k, top;
	int out = -1;
	if (frame <= 1)
		memset(s, 0, sizeof(*s));
	if (frame <= 0)
		return -1;
	if (frame > SO_STEER_LAST && s->k) {
		/* (its last word taken back, whatever frame came at the end: an early renewal's 0xB0 may be the one
		 * at a decision's frame, and an ack left naming an older frame misled Dolphin for the rest of the
		 * game: a frame shown off its time every 8 s, 2026-11-23) */
		s->k = 0;
		out = 0;
	}
	if (frame == s->last || frame > SO_STEER_LAST + 1)
		return out;
	s->last = frame;
	m = frame % SO_TIME_SYNC_SAMPLES;
	/* (the newest reading as it is until SO_STEER_SEED, smoothed after: the frame-40 decision is the one that
	 * reaches Dolphin's at its frame 60, and smoothed from the start it still held about a fifth of the 50 to
	 * 67 ms behind of before Dolphin's halt at its frame 30: it acted in 5 of 24 games at 85 ms, at 6 to 7 ms
	 * against a lead of 9 to 19, so Dolphin sped up from its frame 90, not 60. b166, 2026-12-03) */
	if (frame <= SO_STEER_SEED)
		s->x = newest_offset_us;
	else
		s->x += (newest_offset_us - s->x) / 4;
	if (m == 0) {	/* (Dolphin decides here) */
		s32 app = s->n ? s->sum / s->n : 0;
		s->rate = app > 250 ? (app > 50000 ? 50000 : app) / 300 :
			app < -8000 ? -(app < -50000 ? 50000 : -app) / 600 : 0;
		s->sum = s->n = 0;
	}
	if ((m == 0 && frame >= 60) || frame == SO_STEER_FIRST) {
		s32 x_eff = s->x + (fast_startup && frame == 40 ? poll_shift_us : 0);
		if (fast_startup && frame < 120 && to > SO_STEER_FAST_TO_US)
			to = SO_STEER_FAST_TO_US;
		if (to < s->ahead)
			to = s->ahead;
		xb = x_eff - s->rate * (SO_TIME_SYNC_SAMPLES - m);
		want = xb - to;
		top = frame < 120 ? 50000 : 22000;
		k = 0;
		if (want > 0 && frame <= SO_STEER_LAST) {
			s32 round = fast_startup && frame < 120 ? SO_FRAME_US / 4 : 0;
			s32 num, cap_num, k_cap;
			if (want > top / 10)
				want = top / 10;
			num = 10 * want - ((x_eff + xb) / 2 - level);
			cap_num = top - (x_eff - level);
			k = num > 0 ? (num + round) / (SO_FRAME_US / 2) : 0;
			k_cap = cap_num > 0 ? (cap_num + round) / (SO_FRAME_US / 2) : 0;
			if (k > k_cap)
				k = k_cap;
			if (k > 5)
				k = 5;
			if (k < 0)
				k = 0;
		}
		s->k = (u8)k;
		out = k;
		if (frame == 40)
			s->sum = s->n = 0;	/* (the middle of Dolphin's 30 is in the 20 from here) */
	}
	s->sum += s->x - level + (s32)s->k * (SO_FRAME_US / 2);
	s->n++;
	return out;
}
