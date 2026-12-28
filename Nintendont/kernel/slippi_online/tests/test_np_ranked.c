/* Ranked's peer messages (so_np_ranked.c): the wire bytes against bytes
 * written out by hand from Slippi Dolphin's serializers (SendGamePrepStep,
 * SendSyncedGameState: SFML packets, big-endian, a string as a u32 count and
 * its bytes), from both seats, and every message a peer could send that must
 * not reach the game. */
#include "test.h"
#include "so_np_ranked.h"
#include <string.h>

#define MATCH_ID "mode.ranked-1"	/* 13 bytes */

static void check_bytes(const u8 *got, const u8 *want, u32 len, const char *what)
{
	u32 i;
	test_checks++;
	for (i = 0; i < len; i++)
		if (got[i] != want[i]) {
			printf("  %s: byte %u is %02x, expected %02x\n", what, (unsigned)i, got[i], want[i]);
			test_failures++;
			return;
		}
}

static SoGamePrepStep step(u8 idx, u8 ch, u8 color, u8 s0, u8 s1)
{
	SoGamePrepStep s;
	s.step_idx = idx;
	s.char_selection = ch;
	s.char_color_selection = color;
	s.stage_selections[0] = s0;
	s.stage_selections[1] = s1;
	return s;
}

/* *spac << (MessageId)0x85 << step_idx << char << color << stage[0] << stage[1]: six u8s. Seat 0 sends
 * the first game's strikes 2 and 4, seat 1 its colour 1 and strikes 3; nothing in 0x85 says which. */
static void test_prep_wire(void)
{
	static const u8 seat0[] = { 0x85, 0x02, 0x00, 0x00, 0x1F, 0x00 };	/* strike 1: Battlefield (0x1F) */
	static const u8 seat1[] = { 0x85, 0x03, 0x00, 0x00, 0x1C, 0x20 };	/* strikes 2-3: Dream Land, FD */
	static const u8 color[] = { 0x85, 0x01, 0x14, 0x03, 0x00, 0x00 };	/* Falco, colour 3 */
	SoGamePrepStep s, back;
	u8 out[SO_NP_PREP_LEN];
	s = step(2, 0, 0, 0x1F, 0);
	CHECK_INT(so_np_prep_encode(&s, out), 6);
	check_bytes(out, seat0, 6, "0x85 seat 0");
	s = step(3, 0, 0, 0x1C, 0x20);
	so_np_prep_encode(&s, out);
	check_bytes(out, seat1, 6, "0x85 seat 1");
	s = step(1, 0x14, 3, 0, 0);
	so_np_prep_encode(&s, out);
	check_bytes(out, color, 6, "0x85 colour");
	CHECK_INT(so_np_prep_decode(color, 6, &back), SO_NP_MSG_OK);
	CHECK_INT(back.step_idx, 1);
	CHECK_INT(back.char_selection, 0x14);
	CHECK_INT(back.char_color_selection, 3);
	CHECK_INT(back.stage_selections[0], 0);
	CHECK_INT(back.stage_selections[1], 0);
	/* short, long, another message, a step no setup has */
	{
		u8 longer[7] = { 0x85, 0x01, 0x14, 0x03, 0x00, 0x00, 0x00 };
		u8 big[6] = { 0x85, SO_NP_PREP_STEPS, 0, 0, 0, 0 };
		u8 other[6] = { 0x86, 0x01, 0x14, 0x03, 0x00, 0x00 };
		CHECK_INT(so_np_prep_decode(color, 5, &back), SO_NP_MSG_LENGTH);
		CHECK_INT(so_np_prep_decode(color, 1, &back), SO_NP_MSG_LENGTH);
		CHECK_INT(so_np_prep_decode(longer, 7, &back), SO_NP_MSG_LENGTH);
		CHECK_INT(so_np_prep_decode(other, 6, &back), SO_NP_MSG_LENGTH);
		CHECK_INT(so_np_prep_decode(big, 6, &back), SO_NP_MSG_RANGE);
		big[1] = SO_NP_PREP_STEPS - 1;
		CHECK_INT(so_np_prep_decode(big, 6, &back), SO_NP_MSG_OK);
	}
}

/* The first game's setup as seat 0 sees it: the colour steps complete by themselves (seat 1's step 1
 * still arrives), seat 0 strikes (step 2, its own), then reads seat 1's step 3. */
static void test_prep_queue(void)
{
	SoPrepQueue q;
	SoGamePrepStep s1 = step(1, 0x14, 0, 0, 0), s3 = step(3, 0, 0, 0x1C, 0x20), got;
	so_np_prep_reset(&q);
	CHECK_INT(so_np_prep_poll(&q, 3, &got), SO_NP_PREP_WAIT);	/* nothing yet */
	CHECK_INT(so_np_prep_push(&q, &s1), SO_NP_MSG_OK);
	CHECK_INT(so_np_prep_push(&q, &s3), SO_NP_MSG_OK);
	CHECK_INT(so_np_prep_poll(&q, 3, &got), SO_NP_PREP_FOUND);
	CHECK_INT(got.stage_selections[1], 0x20);
	/* the matching step stays for a reread (the game polls every frame until it moves on) */
	memset(&got, 0, sizeof(got));
	CHECK_INT(so_np_prep_poll(&q, 3, &got), SO_NP_PREP_FOUND);
	CHECK_INT(got.stage_selections[0], 0x1C);
	/* step 1 was before the newest asked for: discarded, as Dolphin pops it */
	CHECK_INT(so_np_prep_poll(&q, 1, &got), SO_NP_PREP_WAIT);
	/* and the poll for 1 did not lose 3 (Dolphin's would have) */
	CHECK_INT(so_np_prep_poll(&q, 3, &got), SO_NP_PREP_FOUND);

	/* A later game: the peer is ahead and its step 3 is here while the game still asks for step 1
	 * (a stale poll): step 3 must survive it. */
	so_np_prep_reset(&q);
	CHECK_INT(so_np_prep_push(&q, &s3), SO_NP_MSG_OK);
	CHECK_INT(so_np_prep_poll(&q, 1, &got), SO_NP_PREP_WAIT);
	CHECK_INT(so_np_prep_poll(&q, 1, &got), SO_NP_PREP_WAIT);
	CHECK_INT(so_np_prep_poll(&q, 3, &got), SO_NP_PREP_FOUND);
	CHECK_INT(got.step_idx, 3);

	/* A step that comes after the game asked past it: out of reach. (Dolphin's queue would still give
	 * it to a poll for 1; the game never asks backwards within a setup, and here nothing below the
	 * newest step asked for is read again, so a stale poll cannot pick up an old step either.) */
	so_np_prep_reset(&q);
	CHECK_INT(so_np_prep_poll(&q, 3, &got), SO_NP_PREP_WAIT);
	CHECK_INT(so_np_prep_push(&q, &s1), SO_NP_MSG_OK);
	CHECK_INT(so_np_prep_poll(&q, 1, &got), SO_NP_PREP_WAIT);
	CHECK_INT(so_np_prep_poll(&q, 3, &got), SO_NP_PREP_WAIT);
	CHECK_INT(q.fault, 0);
}

static void test_prep_repeats_and_conflicts(void)
{
	SoPrepQueue q;
	SoGamePrepStep s0 = step(0, 2, 1, 0, 0), s2 = step(2, 0, 0, 0x1F, 0), got;
	SoGamePrepStep s0b = step(0, 2, 2, 0, 0), big = step(SO_NP_PREP_STEPS, 0, 0, 0, 0);

	/* the same step again: taken once, read the same */
	so_np_prep_reset(&q);
	CHECK_INT(so_np_prep_push(&q, &s0), SO_NP_MSG_OK);
	CHECK_INT(so_np_prep_push(&q, &s0), SO_NP_MSG_DUP);
	CHECK_INT(so_np_prep_push(&q, &s2), SO_NP_MSG_OK);
	CHECK_INT(so_np_prep_push(&q, &s0), SO_NP_MSG_DUP);	/* even after a later one */
	CHECK_INT(so_np_prep_poll(&q, 0, &got), SO_NP_PREP_FOUND);
	CHECK_INT(got.char_color_selection, 1);
	CHECK_INT(so_np_prep_poll(&q, 2, &got), SO_NP_PREP_FOUND);
	CHECK_INT(so_np_prep_push(&q, &s0), SO_NP_MSG_DUP);	/* and after it was read past */
	CHECK_INT(so_np_prep_poll(&q, 2, &got), SO_NP_PREP_FOUND);

	/* the same step with other values: a fault, the first values never replaced */
	so_np_prep_reset(&q);
	CHECK_INT(so_np_prep_push(&q, &s0), SO_NP_MSG_OK);
	CHECK_INT(so_np_prep_push(&q, &s0b), SO_NP_MSG_CONFLICT);
	CHECK_INT(q.step[0].char_color_selection, 1);
	CHECK_INT(so_np_prep_poll(&q, 0, &got), SO_NP_PREP_FAULT);
	CHECK_INT(so_np_prep_poll(&q, 2, &got), SO_NP_PREP_FAULT);

	/* out of order: an older step after a newer one */
	so_np_prep_reset(&q);
	CHECK_INT(so_np_prep_push(&q, &s2), SO_NP_MSG_OK);
	CHECK_INT(so_np_prep_push(&q, &s0), SO_NP_MSG_ORDER);
	CHECK_INT(so_np_prep_poll(&q, 2, &got), SO_NP_PREP_FAULT);

	/* a game start clears the fault and every step (StartSlippiGame); step numbers start again */
	so_np_prep_reset(&q);
	CHECK_INT(so_np_prep_poll(&q, 0, &got), SO_NP_PREP_WAIT);
	CHECK_INT(so_np_prep_push(&q, &s0b), SO_NP_MSG_OK);
	CHECK_INT(so_np_prep_poll(&q, 0, &got), SO_NP_PREP_FOUND);
	CHECK_INT(got.char_color_selection, 2);

	/* out of range: never indexes past the queue */
	CHECK_INT(so_np_prep_push(&q, &big), SO_NP_MSG_RANGE);
	CHECK_INT(so_np_prep_poll(&q, SO_NP_PREP_STEPS, &got), SO_NP_PREP_WAIT);
	CHECK_INT(so_np_prep_poll(&q, 255, &got), SO_NP_PREP_WAIT);
	CHECK_INT(q.fault, 0);

	/* every step number there is, in order: all kept (Dolphin keeps 32) */
	so_np_prep_reset(&q);
	{
		int i;
		for (i = 0; i < SO_NP_PREP_STEPS; i++) {
			SoGamePrepStep s = step((u8)i, (u8)i, 0, 0, 0);
			CHECK_INT(so_np_prep_push(&q, &s), SO_NP_MSG_OK);
		}
		for (i = 0; i < SO_NP_PREP_STEPS; i++) {
			CHECK_INT(so_np_prep_poll(&q, (u8)i, &got), SO_NP_PREP_FOUND);
			CHECK_INT(got.char_selection, i);
		}
	}
}

static SoSyncedState state(u32 game, u32 tiebreak, u32 seconds)
{
	SoSyncedState s;
	int i;
	memset(&s, 0, sizeof(s));
	strcpy(s.match_id, MATCH_ID);
	s.game_index = game;
	s.tiebreak_index = tiebreak;
	s.seconds_remaining = seconds;
	for (i = 0; i < 4; i++)
		s.stocks_remaining[i] = 4;
	s.stocks_remaining[1] = 3;
	s.current_health[0] = 42;
	s.current_health[1] = 0x0105;
	return s;
}

/* *spac << (MessageId)0x86 << playerIdx << match_id (u32 count, bytes) << game << tiebreak << seconds,
 * then per fighter << u8 stocks << u16 health. */
static const u8 synced_seat1[] = {
	0x86, 0x01,
	0x00, 0x00, 0x00, 0x0D, 'm', 'o', 'd', 'e', '.', 'r', 'a', 'n', 'k', 'e', 'd', '-', '1',
	0x00, 0x00, 0x00, 0x02,		/* game 2 */
	0x00, 0x00, 0x00, 0x01,		/* tiebreak 1 */
	0x00, 0x00, 0x01, 0x2C,		/* 300 s */
	0x04, 0x00, 0x2A,		/* P1: 4 stocks, 42% */
	0x03, 0x01, 0x05,		/* P2: 3 stocks, 261% */
	0x04, 0x00, 0x00,
	0x04, 0x00, 0x00,
};

static void test_synced_wire(void)
{
	SoSyncedState s = state(2, 1, 300), back;
	u8 out[SO_NP_SYNCED_MAX], msg[SO_NP_SYNCED_MAX + 8], sender = 9;
	u32 n;
	CHECK_INT(sizeof(synced_seat1), SO_NP_SYNCED_FIXED + 13);
	n = so_np_synced_encode(1, &s, out);
	CHECK_INT(n, sizeof(synced_seat1));
	check_bytes(out, synced_seat1, sizeof(synced_seat1), "0x86 seat 1");
	/* seat 0: only the sender byte differs */
	n = so_np_synced_encode(0, &s, out);
	CHECK_INT(n, sizeof(synced_seat1));
	CHECK_INT(out[1], 0);
	check_bytes(out + 2, synced_seat1 + 2, sizeof(synced_seat1) - 2, "0x86 seat 0");
	/* the longest ID there is room for, and one too long to send */
	memset(s.match_id, 'x', sizeof(s.match_id) - 1);
	s.match_id[sizeof(s.match_id) - 1] = 0;
	CHECK_INT(so_np_synced_encode(0, &s, out), SO_NP_SYNCED_MAX);
	CHECK_INT(so_np_synced_decode(out, SO_NP_SYNCED_MAX, &sender, &back), SO_NP_MSG_OK);
	CHECK_INT(strlen(back.match_id), SO_NP_MATCH_ID_MAX - 1);
	memset(s.match_id, 'x', sizeof(s.match_id));
	CHECK_INT(so_np_synced_encode(0, &s, out), 0);

	CHECK_INT(so_np_synced_decode(synced_seat1, sizeof(synced_seat1), &sender, &back), SO_NP_MSG_OK);
	CHECK_INT(sender, 1);
	CHECK_STR(back.match_id, MATCH_ID);
	CHECK_INT(back.game_index, 2);
	CHECK_INT(back.tiebreak_index, 1);
	CHECK_INT(back.seconds_remaining, 300);
	CHECK_INT(back.stocks_remaining[1], 3);
	CHECK_INT(back.current_health[0], 42);
	CHECK_INT(back.current_health[1], 261);

	/* short, long, cut inside the ID, an ID count past the end or too long to hold, a NUL in it */
	memcpy(msg, synced_seat1, sizeof(synced_seat1));
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1) - 1, &sender, &back), SO_NP_MSG_LENGTH);
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1) + 1, &sender, &back), SO_NP_MSG_LENGTH);
	CHECK_INT(so_np_synced_decode(msg, 10, &sender, &back), SO_NP_MSG_LENGTH);
	CHECK_INT(so_np_synced_decode(msg, 1, &sender, &back), SO_NP_MSG_LENGTH);
	msg[5] = 0x0E;
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1), &sender, &back), SO_NP_MSG_LENGTH);
	msg[2] = 0xFF; msg[5] = 0x0D;	/* 0xFF00000D: would wrap a 32-bit sum */
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1), &sender, &back), SO_NP_MSG_LENGTH);
	msg[2] = 0;
	msg[0] = 0x85;
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1), &sender, &back), SO_NP_MSG_LENGTH);
	msg[0] = 0x86;
	msg[8] = 0;
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1), &sender, &back), SO_NP_MSG_RANGE);
	msg[8] = 'd';
	/* a game a set cannot have: 0, 4, tiebreak 5 */
	msg[22] = 0;
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1), &sender, &back), SO_NP_MSG_RANGE);
	msg[22] = 4;
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1), &sender, &back), SO_NP_MSG_RANGE);
	msg[22] = 3;
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1), &sender, &back), SO_NP_MSG_OK);
	msg[26] = 5;
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1), &sender, &back), SO_NP_MSG_RANGE);
	msg[26] = 4;
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1), &sender, &back), SO_NP_MSG_OK);
	msg[19] = 1;	/* game 0x01000003 */
	CHECK_INT(so_np_synced_decode(msg, sizeof(synced_seat1), &sender, &back), SO_NP_MSG_RANGE);
}

static void test_sender(void)
{
	/* singles, we are port 1 (0): the opponent is port 2 (1), remote 0 */
	CHECK_INT(so_np_check_sender(1, 0, 1, 1), 0);
	CHECK_INT(so_np_check_sender(0, 1, 1, 0), 0);	/* the other seat */
	CHECK_INT(so_np_check_sender(0, 0, 1, 0), SO_NP_MSG_SENDER);	/* says it is us */
	CHECK_INT(so_np_check_sender(2, 0, 1, 2), SO_NP_MSG_SENDER);	/* a port with nobody */
	CHECK_INT(so_np_check_sender(4, 0, 1, 4), SO_NP_MSG_SENDER);
	CHECK_INT(so_np_check_sender(255, 0, 1, 255), SO_NP_MSG_SENDER);
	CHECK_INT(so_np_check_sender(1, 0, 1, 0xFF), SO_NP_MSG_SENDER);	/* on no connection of ours */
	CHECK_INT(so_np_check_sender(1, 0, 3, 2), SO_NP_MSG_SENDER);	/* on another player's */
	CHECK_INT(so_np_check_sender(3, 1, 3, 3), 2);
}

static void test_synced_store(void)
{
	SoSyncedSlot slot;
	SoSyncedState s = state(2, 0, 300), t;
	u32 len = (u32)strlen(MATCH_ID);
	memset(&slot, 0, sizeof(slot));
	/* another match's (shorter, longer, same length) */
	CHECK_INT(so_np_synced_accept(&slot, &s, "mode.ranked-", len - 1), SO_NP_MSG_MATCH);
	CHECK_INT(so_np_synced_accept(&slot, &s, "mode.ranked-12", len + 1), SO_NP_MSG_MATCH);
	CHECK_INT(so_np_synced_accept(&slot, &s, "mode.ranked-2", len), SO_NP_MSG_MATCH);
	CHECK_INT(slot.valid, 0);
	/* ours, and its retransmission */
	CHECK_INT(so_np_synced_accept(&slot, &s, MATCH_ID, len), SO_NP_MSG_OK);
	CHECK_INT(so_np_synced_accept(&slot, &s, MATCH_ID, len), SO_NP_MSG_DUP);
	/* the same game with other values: kept, marked */
	t = s;
	t.current_health[0]++;
	CHECK_INT(so_np_synced_accept(&slot, &t, MATCH_ID, len), SO_NP_MSG_CONFLICT);
	CHECK_INT(slot.s.current_health[0], 42);
	CHECK_INT(slot.conflict, 1);
	/* an older game's: dropped; a newer one's replaces it */
	t = state(1, 4, 300);
	CHECK_INT(so_np_synced_accept(&slot, &t, MATCH_ID, len), SO_NP_MSG_STALE);
	t = state(2, 1, 100);
	CHECK_INT(so_np_synced_accept(&slot, &t, MATCH_ID, len), SO_NP_MSG_OK);
	CHECK_INT(slot.conflict, 0);
	CHECK_INT(slot.s.tiebreak_index, 1);
	/* a game starts: used up; that game's and older ones' never taken again */
	so_np_synced_consume(&slot);
	CHECK_INT(slot.valid, 0);
	CHECK_INT(so_np_synced_accept(&slot, &t, MATCH_ID, len), SO_NP_MSG_STALE);
	CHECK_INT(so_np_synced_accept(&slot, &s, MATCH_ID, len), SO_NP_MSG_STALE);
	t = state(2, 2, 100);
	CHECK_INT(so_np_synced_accept(&slot, &t, MATCH_ID, len), SO_NP_MSG_OK);
	/* a game start with nothing held keeps what was consumed */
	so_np_synced_consume(&slot);
	so_np_synced_consume(&slot);
	CHECK_INT(so_np_synced_accept(&slot, &t, MATCH_ID, len), SO_NP_MSG_STALE);
	t = state(3, 0, 480);
	CHECK_INT(so_np_synced_accept(&slot, &t, MATCH_ID, len), SO_NP_MSG_OK);
}

static void test_recovery(void)
{
	SoSyncedSlot slot;
	SoSyncedState local = state(2, 0, 300), early;
	SoDesyncRecovery r;
	u32 len = (u32)strlen(MATCH_ID);
	memset(&slot, 0, sizeof(slot));
	/* not recovering: nothing */
	so_np_synced_merge(NULL, &slot, 1, &r);
	CHECK_INT(r.is_recovering + r.is_waiting + r.is_error, 0);
	/* ours sent, theirs not here: waiting */
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_recovering, 1);
	CHECK_INT(r.is_waiting, 1);
	CHECK_INT(r.is_error, 0);
	/* theirs for another game (an old one, or one we have not reached): waiting, not merged */
	early = state(2, 1, 300);
	CHECK_INT(so_np_synced_accept(&slot, &early, MATCH_ID, len), SO_NP_MSG_OK);
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_waiting, 1);
	local = state(2, 1, 300);
	/* (theirs came first: an early arrival is held) */
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_waiting, 0);
	CHECK_INT(r.is_error, 0);
	CHECK_INT(r.state.seconds_remaining, 300);

	/* timers 1 apart: the larger; 2 apart: no recovery */
	slot.s.seconds_remaining = 301;
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 0);
	CHECK_INT(r.state.seconds_remaining, 301);
	slot.s.seconds_remaining = 299;
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.state.seconds_remaining, 300);
	slot.s.seconds_remaining = 302;
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 1);
	slot.s.seconds_remaining = 298;
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 1);
	/* no wrap: Dolphin's abs((int)a - (int)b) finds 0xFFFFFFFF and 0 one apart */
	local.seconds_remaining = 0;
	slot.s.seconds_remaining = 0xFFFFFFFFu;
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 1);
	local.seconds_remaining = 300;
	slot.s.seconds_remaining = 300;

	/* percents 25 apart: the lower; 26: no recovery; each fighter on its own */
	slot.s.current_health[0] = 42 + 25;
	slot.s.current_health[1] = 0x0105 - 25;
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 0);
	CHECK_INT(r.state.current_health[0], 42);
	CHECK_INT(r.state.current_health[1], 0x0105 - 25);
	slot.s.current_health[0] = 42 + 26;
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 1);
	slot.s.current_health[0] = 42;
	slot.s.current_health[1] = 0x0105 - 26;
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 1);
	slot.s.current_health[1] = 0x0105;
	slot.s.current_health[3] = 0xFFFF;	/* no wrap at u16 either */
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 1);
	slot.s.current_health[3] = 0;

	/* stocks must be equal, in every slot */
	slot.s.stocks_remaining[3] = 3;
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 1);
	slot.s.stocks_remaining[3] = 4;
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 0);
	CHECK_INT(r.state.stocks_remaining[1], 3);

	/* a conflicting second state for this game, or another match's ID: no recovery */
	slot.conflict = 1;
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 1);
	slot.conflict = 0;
	strcpy(local.match_id, "mode.ranked-2");
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_error, 1);
	strcpy(local.match_id, MATCH_ID);

	/* the game starts from it: used up, and a later recovery waits for a new one */
	so_np_synced_consume(&slot);
	so_np_synced_merge(&local, &slot, 1, &r);
	CHECK_INT(r.is_waiting, 1);
}

void test_np_ranked(void)
{
	RUN(test_prep_wire);
	RUN(test_prep_queue);
	RUN(test_prep_repeats_and_conflicts);
	RUN(test_synced_wire);
	RUN(test_sender);
	RUN(test_synced_store);
	RUN(test_recovery);
}
