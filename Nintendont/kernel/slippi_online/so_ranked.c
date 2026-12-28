/* slippi_online/so_ranked.c
 * A Ranked set's lifecycle and outbox (so_ranked.h). Pure: no I/O, no
 * allocation, no floating point. Every event has its own slot, found by its
 * key, so a repeat finds its slot taken and nothing grows.
 */
#include "so_ranked.h"
#include "string.h"

/* the slots: statuses by kind, then one report a (game, tiebreak) */
#define SLOT_POOR SO_RANKED_EV_POOR_PERFORMANCE
#define SLOT_TERMINAL (SO_RANKED_EV_POOR_PERFORMANCE + 1)
#define SLOT_REPORTS SO_RANKED_STATUS_SLOTS

/* 0xBD's fields used here, offsets from the opcode (SlippiExiTypes.h ReportGameQuery) */
#define BD_OPCODE 0xBD
#define BD_MODE 1		/* online mode: 0 Ranked */
#define BD_GAME 6		/* u32, 1-based */
#define BD_TIEBREAK 10		/* u32, 0 = not a tiebreak */
#define BD_METHOD 15		/* game end method; 7 = exit (desync recovery in Ranked) */
#define BD_METHOD_EXIT 7

/* 0xC4's indices (EXI_DeviceSlippi.h statusIdxMap) */
#define STATUS_CONNECTING 1
#define STATUS_SETUP_1 10
#define STATUS_START_1 20

static const char *const event_names[SO_RANKED_EV_KINDS] = {
	"connecting",
	"game_setup_1", "game_setup_2", "game_setup_3",
	"game_start_1", "game_start_2", "game_start_3",
	"poor_performance",
	"normal_completion",
	"abnormal_completion",
	"abandoned",
	NULL,	/* a game report */
};

const char *so_ranked_event_name(u8 kind)
{
	return kind < SO_RANKED_EV_KINDS ? event_names[kind] : NULL;
}

static u32 get_u32(const u8 *p)
{
	return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static int report_slot(u32 game, u32 tiebreak)
{
	return SLOT_REPORTS + (int)(game - 1) * SO_RANKED_PLAYS_PER_GAME + (int)tiebreak;
}

static int key_in_range(u32 game, u32 tiebreak)
{
	return game >= 1 && game <= SO_RANKED_MAX_GAMES && tiebreak < SO_RANKED_PLAYS_PER_GAME;
}

/* Queues `kind` on slot `i`: SO_RANKED_OK, or SO_RANKED_DUP when the slot is taken. */
static int emit(SoRanked *r, int i, u8 kind, u8 game, u8 tiebreak)
{
	SoRankedSlot *s = &r->slot[i];
	if (s->state != SO_RANKED_SLOT_EMPTY)
		return SO_RANKED_DUP;
	/* after a denial the slot still fills, for deduplication, but is never offered */
	s->state = r->denied ? SO_RANKED_SLOT_FAILED : SO_RANKED_SLOT_PENDING;
	s->kind = kind;
	s->game = game;
	s->tiebreak = tiebreak;
	s->seq = r->next_seq++;
	return SO_RANKED_OK;
}

static int live(const SoRanked *r, u32 gen)
{
	if (r->gen == 0 || gen != r->gen)
		return SO_RANKED_STALE;
	return SO_RANKED_OK;
}

void so_ranked_init(SoRanked *r)
{
	memset(r, 0, sizeof(*r));
	r->state = SO_RANKED_IDLE;
}

static int pending(const SoRanked *r)
{
	int i;
	for (i = 0; i < SO_RANKED_SLOTS; i++)
		if (r->slot[i].state == SO_RANKED_SLOT_PENDING)
			return 1;
	return 0;
}

int so_ranked_can_search(const SoRanked *r)
{
	if (r->denied)
		return 0;
	if (r->state == SO_RANKED_IDLE)
		return 1;
	return r->state == SO_RANKED_CLOSED && !pending(r);
}

int so_ranked_assign(SoRanked *r, const SoRankedAssign *a, u32 *gen_out)
{
	u32 len, gen, i;
	if (!so_ranked_can_search(r))
		return SO_RANKED_BUSY;
	if (!a->match_id || (a->local_port != 1 && a->local_port != 2) ||
	    a->stage_count > SO_RANKED_MAX_STAGES)
		return SO_RANKED_INVALID;
	for (len = 0; len < SO_RANKED_MATCH_ID_MAX && a->match_id[len]; len++)
		;
	if (len == 0 || len >= SO_RANKED_MATCH_ID_MAX)
		return SO_RANKED_INVALID;	/* never a truncated ID */

	gen = r->gen + 1;
	if (gen == 0)
		gen = 1;
	so_ranked_init(r);	/* retires the old set: its late callbacks are stale now */
	r->gen = gen;
	r->state = SO_RANKED_ASSIGNED;
	r->account_gen = a->account_gen;
	memcpy(r->match_id, a->match_id, len);
	r->match_id[len] = 0;
	r->local_port = a->local_port;
	r->is_host = a->is_host ? 1 : 0;
	r->stage_count = a->stage_count;
	for (i = 0; i < a->stage_count; i++)
		r->stages[i] = a->stages[i];
	memcpy(r->iso_md5, a->iso_md5, sizeof(r->iso_md5));
	emit(r, SO_RANKED_EV_CONNECTING, SO_RANKED_EV_CONNECTING, 0, 0);
	if (gen_out)
		*gen_out = gen;
	return SO_RANKED_OK;
}

/* Whether game `game` may set up next: the first, or the one after a game
 * whose report has come. */
static int setup_allowed(const SoRanked *r, u32 game)
{
	if (r->game == 0)
		return game == 1;
	return !r->game_open && game == (u32)r->game + 1;
}

/* Whether the game after the newest one has begun setting up: no more
 * tiebreaks of the newest then. */
static int next_setup_seen(const SoRanked *r)
{
	return r->game >= 1 && r->game < SO_RANKED_MAX_GAMES &&
	       r->slot[SO_RANKED_EV_GAME_SETUP_1 + r->game].state != SO_RANKED_SLOT_EMPTY;
}

/* Opens (game, tiebreak) if it is what can start next. */
static int open_game(SoRanked *r, u32 game, u32 tiebreak)
{
	if (!key_in_range(game, tiebreak))
		return SO_RANKED_INVALID;
	if (r->game_open)	/* this play or an earlier one again, or one that can't come yet */
		return (game < r->game || (game == r->game && tiebreak <= r->tiebreak)) ? SO_RANKED_DUP
											  : SO_RANKED_ORDER;
	if (r->game == 0) {
		if (game != 1 || tiebreak != 0)
			return SO_RANKED_ORDER;
	} else if (game == r->game) {
		if (tiebreak != (u32)r->tiebreak + 1)
			return tiebreak <= r->tiebreak ? SO_RANKED_DUP : SO_RANKED_ORDER;
		if (next_setup_seen(r))
			return SO_RANKED_ORDER;
	} else if (game != (u32)r->game + 1 || tiebreak != 0) {
		return game < r->game ? SO_RANKED_DUP : SO_RANKED_ORDER;
	}
	r->game = (u8)game;
	r->tiebreak = (u8)tiebreak;
	r->game_open = 1;
	r->state = SO_RANKED_PLAYING;
	return SO_RANKED_OK;
}

int so_ranked_on_status(SoRanked *r, u32 gen, u8 idx)
{
	int res = live(r, gen);
	u32 game;
	if (res)
		return res;
	if (r->state == SO_RANKED_CLOSED)
		return SO_RANKED_OVER;
	if (idx == STATUS_CONNECTING)
		return SO_RANKED_DUP;	/* the assignment queued it */
	if (idx >= STATUS_SETUP_1 && idx < STATUS_SETUP_1 + SO_RANKED_MAX_GAMES) {
		game = idx - STATUS_SETUP_1 + 1;
		if (r->slot[SO_RANKED_EV_GAME_SETUP_1 + game - 1].state != SO_RANKED_SLOT_EMPTY)
			return SO_RANKED_DUP;
		if (!setup_allowed(r, game))
			return SO_RANKED_ORDER;
		r->state = SO_RANKED_PREPARING;
		return emit(r, SO_RANKED_EV_GAME_SETUP_1 + game - 1, (u8)(SO_RANKED_EV_GAME_SETUP_1 + game - 1),
			    (u8)game, 0);
	}
	if (idx >= STATUS_START_1 && idx < STATUS_START_1 + SO_RANKED_MAX_GAMES) {
		game = idx - STATUS_START_1 + 1;
		res = open_game(r, game, 0);
		if (res < 0)
			return res;
		/* the start of game N's first play, whichever of this and on_game_start came first */
		if (!(r->game == game && r->tiebreak == 0))
			return SO_RANKED_DUP;
		return emit(r, SO_RANKED_EV_GAME_START_1 + game - 1, (u8)(SO_RANKED_EV_GAME_START_1 + game - 1),
			    (u8)game, 0);
	}
	return SO_RANKED_INVALID;	/* not a status Melee sends through 0xC4 */
}

int so_ranked_on_game_start(SoRanked *r, u32 gen, u32 game, u32 tiebreak)
{
	int res = live(r, gen);
	if (res)
		return res;
	if (r->state == SO_RANKED_CLOSED)
		return SO_RANKED_OVER;
	return open_game(r, game, tiebreak);
}

int so_ranked_on_report(SoRanked *r, u32 gen, const u8 *bd, u32 len)
{
	int res = live(r, gen), i;
	u32 game, tiebreak;
	if (res)
		return res;
	if (!bd || len != SO_RANKED_BD_LEN || bd[0] != BD_OPCODE || bd[BD_MODE] != 0)
		return SO_RANKED_INVALID;
	game = get_u32(bd + BD_GAME);
	tiebreak = get_u32(bd + BD_TIEBREAK);
	if (!key_in_range(game, tiebreak))
		return SO_RANKED_INVALID;
	i = report_slot(game, tiebreak);
	if (r->slot[i].state != SO_RANKED_SLOT_EMPTY)
		return memcmp(r->report[i - SLOT_REPORTS], bd, SO_RANKED_BD_LEN) ? SO_RANKED_CONFLICT : SO_RANKED_DUP;

	/* only the play that began and has not reported, closed set or not */
	if (!(r->game_open && game == r->game && tiebreak == r->tiebreak))
		return SO_RANKED_ORDER;
	memcpy(r->report[i - SLOT_REPORTS], bd, SO_RANKED_BD_LEN);
	emit(r, i, SO_RANKED_EV_GAME_REPORT, (u8)game, (u8)tiebreak);
	r->game_open = 0;
	if (r->state != SO_RANKED_CLOSED)
		r->state = bd[BD_METHOD] == BD_METHOD_EXIT ? SO_RANKED_RECOVERING : SO_RANKED_RESOLVING;
	return SO_RANKED_OK;
}

/* The set's one terminal status. The first is kept; the same again is a
 * duplicate, another one a conflict. */
static int terminal(SoRanked *r, u8 kind)
{
	SoRankedSlot *s = &r->slot[SLOT_TERMINAL];
	if (s->state != SO_RANKED_SLOT_EMPTY)
		return s->kind == kind ? SO_RANKED_DUP : SO_RANKED_CONFLICT;
	r->state = SO_RANKED_CLOSED;
	return emit(r, SLOT_TERMINAL, kind, 0, 0);
}

int so_ranked_on_set_complete(SoRanked *r, u32 gen, u8 end_mode)
{
	int res = live(r, gen);
	if (res)
		return res;
	/* taken after 0xBA too: the tiebreak limit and a timed-out ready wait clean
	 * up first and report abnormal completion after (GameSetup.c minor_think,
	 * GamePrepSceneDecide) */
	return terminal(r, end_mode == 0 ? SO_RANKED_EV_NORMAL_COMPLETION : SO_RANKED_EV_ABNORMAL_COMPLETION);
}

int so_ranked_on_cleanup(SoRanked *r, u32 gen)
{
	int res = live(r, gen);
	if (res)
		return res;
	if (r->detached)
		return SO_RANKED_DUP;
	r->detached = 1;
	r->state = SO_RANKED_CLOSED;
	return SO_RANKED_OK;
}

int so_ranked_on_poor_performance(SoRanked *r, u32 gen)
{
	int res = live(r, gen);
	if (res)
		return res;
	if (r->slot[SLOT_POOR].state != SO_RANKED_SLOT_EMPTY)
		return SO_RANKED_DUP;
	if (r->state == SO_RANKED_CLOSED)
		return SO_RANKED_OVER;
	if (r->state != SO_RANKED_PLAYING)
		return SO_RANKED_ORDER;	/* only judged while a game is on */
	return emit(r, SLOT_POOR, SO_RANKED_EV_POOR_PERFORMANCE, r->game, r->tiebreak);
}

int so_ranked_on_exit(SoRanked *r, u32 gen)
{
	int res = live(r, gen);
	if (res)
		return res;
	/* Dolphin reports abandoned only while the matchmaker still holds the set:
	 * not after 0xBA (it replaces the matchmaker), and here not after a terminal */
	if (r->slot[SLOT_TERMINAL].state != SO_RANKED_SLOT_EMPTY)
		return r->slot[SLOT_TERMINAL].kind == SO_RANKED_EV_ABANDONED ? SO_RANKED_DUP : SO_RANKED_OVER;
	if (r->detached || r->state == SO_RANKED_CLOSED)
		return SO_RANKED_OVER;
	return terminal(r, SO_RANKED_EV_ABANDONED);
}

const char *so_ranked_rank_match(const SoRanked *r, u32 *gen_out)
{
	if (r->gen == 0)
		return NULL;
	if (gen_out)
		*gen_out = r->gen;
	return r->match_id;
}

int so_ranked_is_current(const SoRanked *r, u32 gen)
{
	return r->gen != 0 && gen == r->gen;
}

int so_ranked_next_held(const SoRanked *r, int held, SoRankedEvent *ev)
{
	int i, best = -1;
	for (i = 0; i < SO_RANKED_SLOTS; i++)
		if (r->slot[i].state == SO_RANKED_SLOT_PENDING &&
		    !(held && r->slot[i].tries && r->slot[i].kind == SO_RANKED_EV_GAME_REPORT) &&
		    (best < 0 || r->slot[i].seq < r->slot[best].seq))
			best = i;
	if (best < 0)
		return 0;
	ev->gen = r->gen;
	ev->account_gen = r->account_gen;
	ev->slot = (u8)best;
	ev->kind = r->slot[best].kind;
	ev->game = r->slot[best].game;
	ev->tiebreak = r->slot[best].tiebreak;
	ev->match_id = r->match_id;
	ev->report = best >= SLOT_REPORTS ? r->report[best - SLOT_REPORTS] : NULL;
	return 1;
}

int so_ranked_tried(SoRanked *r, u32 gen, u8 slot)
{
	if (live(r, gen) || slot >= SO_RANKED_SLOTS || r->slot[slot].state != SO_RANKED_SLOT_PENDING)
		return SO_RANKED_STALE;
	return ++r->slot[slot].tries;
}

int so_ranked_done(SoRanked *r, u32 gen, u8 slot, int outcome)
{
	int res = live(r, gen), i;
	if (res)
		return res;
	if (slot >= SO_RANKED_SLOTS)
		return SO_RANKED_INVALID;
	if (r->slot[slot].state != SO_RANKED_SLOT_PENDING)
		return SO_RANKED_DUP;
	if (outcome == SO_RANKED_SENT) {
		r->slot[slot].state = SO_RANKED_SLOT_SENT;
		return SO_RANKED_OK;
	}
	if (outcome != SO_RANKED_FAILED && outcome != SO_RANKED_DENIED)
		return SO_RANKED_INVALID;
	r->slot[slot].state = SO_RANKED_SLOT_FAILED;
	r->failed = 1;
	if (outcome == SO_RANKED_DENIED) {
		r->denied = 1;
		for (i = 0; i < SO_RANKED_SLOTS; i++)
			if (r->slot[i].state == SO_RANKED_SLOT_PENDING)
				r->slot[i].state = SO_RANKED_SLOT_FAILED;
	}
	return SO_RANKED_OK;
}
