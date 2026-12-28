/* slippi_online/so_np_ranked.c
 * Ranked's peer messages, 0x85 and 0x86 (see so_np_ranked.h). Function names
 * in comments are Slippi Dolphin's SlippiNetplayClient's.
 */
#include "so_np_ranked.h"
#include "so_util.h"
#include "string.h"

/* |a - b| without the wrap Dolphin's abs((int)a - (int)b) has (0xFFFFFFFF and 0 are 1 apart there). */
static u32 diff_u32(u32 a, u32 b)
{
	return a > b ? a - b : b - a;
}

static u16 game_key(const SoSyncedState *s)
{
	return (u16)(s->game_index << 8 | s->tiebreak_index);
}

static int same_step(const SoGamePrepStep *a, const SoGamePrepStep *b)
{
	return a->step_idx == b->step_idx && a->char_selection == b->char_selection &&
		a->char_color_selection == b->char_color_selection && a->stage_selections[0] == b->stage_selections[0] &&
		a->stage_selections[1] == b->stage_selections[1];
}

static int same_state(const SoSyncedState *a, const SoSyncedState *b)
{
	int i;
	if (strcmp(a->match_id, b->match_id) || a->game_index != b->game_index || a->tiebreak_index != b->tiebreak_index ||
	    a->seconds_remaining != b->seconds_remaining)
		return 0;
	for (i = 0; i < 4; i++)
		if (a->stocks_remaining[i] != b->stocks_remaining[i] || a->current_health[i] != b->current_health[i])
			return 0;
	return 1;
}

/* ---- 0x85 ------------------------------------------------------------------ */

u32 so_np_prep_encode(const SoGamePrepStep *s, u8 *out)
{
	out[0] = SO_NP_MSG_GAME_PREP_STEP;
	out[1] = s->step_idx;
	out[2] = s->char_selection;
	out[3] = s->char_color_selection;
	out[4] = s->stage_selections[0];
	out[5] = s->stage_selections[1];
	return SO_NP_PREP_LEN;
}

int so_np_prep_decode(const u8 *msg, u32 len, SoGamePrepStep *out)
{
	if (len != SO_NP_PREP_LEN || msg[0] != SO_NP_MSG_GAME_PREP_STEP)
		return SO_NP_MSG_LENGTH;
	if (msg[1] >= SO_NP_PREP_STEPS)
		return SO_NP_MSG_RANGE;
	out->step_idx = msg[1];
	out->char_selection = msg[2];
	out->char_color_selection = msg[3];
	out->stage_selections[0] = msg[4];
	out->stage_selections[1] = msg[5];
	return SO_NP_MSG_OK;
}

void so_np_prep_reset(SoPrepQueue *q)
{
	memset(q, 0, sizeof(*q));
}

int so_np_prep_push(SoPrepQueue *q, const SoGamePrepStep *s)
{
	u8 i = s->step_idx;
	if (i >= SO_NP_PREP_STEPS)
		return SO_NP_MSG_RANGE;
	if (q->seen & (1u << i)) {
		if (same_step(&q->step[i], s))
			return SO_NP_MSG_DUP;	/* (a retransmission: taken once) */
		q->fault = 1;
		return SO_NP_MSG_CONFLICT;
	}
	/* A peer sends its steps in order on one ordered channel: an older one after a newer is not
	 * a late packet but a peer that does not follow the setup. */
	if (i + 1 < q->top) {
		q->fault = 1;
		return SO_NP_MSG_ORDER;
	}
	q->step[i] = *s;
	q->seen |= 1u << i;
	q->top = (u8)(i + 1);
	return SO_NP_MSG_OK;
}

int so_np_prep_poll(SoPrepQueue *q, u8 step_idx, SoGamePrepStep *out)
{
	if (q->fault)
		return SO_NP_PREP_FAULT;
	if (step_idx >= SO_NP_PREP_STEPS || step_idx < q->floor)
		return SO_NP_PREP_WAIT;	/* (a stale poll: Dolphin would find nothing either, and here drops nothing) */
	q->floor = step_idx;	/* the steps before it are done with (Dolphin pops them) */
	if (!(q->seen & (1u << step_idx)))
		return SO_NP_PREP_WAIT;
	*out = q->step[step_idx];
	return SO_NP_PREP_FOUND;
}

/* ---- 0x86 ------------------------------------------------------------------ */

int so_np_check_sender(u8 claimed, u8 local_idx, u8 remote_count, u8 peer_player)
{
	u8 remote;
	if (claimed >= 4 || claimed == local_idx || claimed != peer_player)
		return SO_NP_MSG_SENDER;
	remote = claimed > local_idx ? (u8)(claimed - 1) : claimed;	/* PlayerIdxFromPort */
	if (remote >= remote_count)
		return SO_NP_MSG_SENDER;
	return remote;
}

u32 so_np_synced_encode(u8 sender, const SoSyncedState *s, u8 *out)
{
	u32 id_len = 0, n = 0, i;
	while (id_len < SO_NP_MATCH_ID_MAX && s->match_id[id_len])
		id_len++;
	if (id_len == SO_NP_MATCH_ID_MAX)
		return 0;
	out[n++] = SO_NP_MSG_SYNCED_STATE;
	out[n++] = sender;
	so_put_u32(out + n, id_len);
	n += 4;
	memcpy(out + n, s->match_id, id_len);
	n += id_len;
	so_put_u32(out + n, s->game_index);
	so_put_u32(out + n + 4, s->tiebreak_index);
	so_put_u32(out + n + 8, s->seconds_remaining);
	n += 12;
	for (i = 0; i < 4; i++) {
		out[n++] = s->stocks_remaining[i];
		so_put_u16(out + n, s->current_health[i]);
		n += 2;
	}
	return n;
}

int so_np_synced_decode(const u8 *msg, u32 len, u8 *sender, SoSyncedState *out)
{
	u32 id_len, n, i;
	if (len < SO_NP_SYNCED_FIXED || msg[0] != SO_NP_MSG_SYNCED_STATE)
		return SO_NP_MSG_LENGTH;
	id_len = so_get_u32(msg + 2);
	/* (an ID too long to hold whole cannot be shown to be ours: never truncated) */
	if (id_len >= SO_NP_MATCH_ID_MAX || len != SO_NP_SYNCED_FIXED + id_len)
		return SO_NP_MSG_LENGTH;
	memset(out, 0, sizeof(*out));
	*sender = msg[1];
	memcpy(out->match_id, msg + 6, id_len);
	if (strlen(out->match_id) != id_len)
		return SO_NP_MSG_RANGE;	/* (a NUL inside it) */
	n = 6 + id_len;
	out->game_index = so_get_u32(msg + n);
	out->tiebreak_index = so_get_u32(msg + n + 4);
	out->seconds_remaining = so_get_u32(msg + n + 8);
	n += 12;
	for (i = 0; i < 4; i++) {
		out->stocks_remaining[i] = msg[n];
		out->current_health[i] = so_get_u16(msg + n + 1);
		n += 3;
	}
	if (out->game_index < 1 || out->game_index > SO_NP_RANKED_GAMES || out->tiebreak_index >= SO_NP_RANKED_TIEBREAKS)
		return SO_NP_MSG_RANGE;
	return SO_NP_MSG_OK;
}

int so_np_synced_accept(SoSyncedSlot *slot, const SoSyncedState *s, const char *match_id, u32 id_len)
{
	u16 key = game_key(s);
	if (id_len >= SO_NP_MATCH_ID_MAX || strlen(s->match_id) != id_len || memcmp(s->match_id, match_id, id_len))
		return SO_NP_MSG_MATCH;
	if (key <= slot->consumed)
		return SO_NP_MSG_STALE;
	if (slot->valid) {
		u16 held = game_key(&slot->s);
		if (key < held)
			return SO_NP_MSG_STALE;
		if (key == held) {
			if (same_state(&slot->s, s))
				return SO_NP_MSG_DUP;
			slot->conflict = 1;
			return SO_NP_MSG_CONFLICT;
		}
	}
	/* (a newer game's: the one held was never needed) */
	slot->s = *s;
	slot->valid = 1;
	slot->conflict = 0;
	return SO_NP_MSG_OK;
}

void so_np_synced_consume(SoSyncedSlot *slot)
{
	if (slot->valid)
		slot->consumed = game_key(&slot->s);
	slot->valid = 0;
	slot->conflict = 0;
}

void so_np_synced_merge(const SoSyncedState *local, const SoSyncedSlot *remotes, int count, SoDesyncRecovery *out)
{
	int i, j;
	memset(out, 0, sizeof(*out));
	if (!local)
		return;
	out->is_recovering = 1;
	/* IsWaitingForDesyncRecovery: every opponent's state for the same game and tiebreak */
	for (i = 0; i < count; i++)
		if (!remotes[i].valid || remotes[i].s.game_index != local->game_index ||
		    remotes[i].s.tiebreak_index != local->tiebreak_index) {
			out->is_waiting = 1;
			return;
		}
	out->state = *local;
	for (i = 0; i < count; i++) {
		const SoSyncedState *s = &remotes[i].s;
		if (remotes[i].conflict || strcmp(s->match_id, local->match_id) ||
		    diff_u32(out->state.seconds_remaining, s->seconds_remaining) > SO_NP_RECOVERY_SECONDS) {
			out->is_error = 1;
			return;
		}
		if (s->seconds_remaining > out->state.seconds_remaining)	/* the timer with more time left */
			out->state.seconds_remaining = s->seconds_remaining;
		for (j = 0; j < 4; j++) {
			if (out->state.stocks_remaining[j] != s->stocks_remaining[j] ||
			    diff_u32(out->state.current_health[j], s->current_health[j]) > SO_NP_RECOVERY_PERCENT) {
				out->is_error = 1;
				return;
			}
			if (s->current_health[j] < out->state.current_health[j])	/* the lower percent */
				out->state.current_health[j] = s->current_health[j];
		}
	}
}
