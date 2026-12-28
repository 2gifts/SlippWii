/* slippi_online/so_exi_ranked.c
 * The EXI device's Ranked side (so_exi_ranked.h). Pure: so_exi.c holds the client lock around
 * every call and does the netplay and the logging.
 */
#include "so_exi_ranked.h"
#include "so_report.h"
#include "so_util.h"
#include "string.h"

/* the Game Start's fields, from its command byte (SendGameInfo.asm; so_replay_reader.c) */
#define GS_MATCH_ID 0x2BE
#define GS_GAME_INDEX 0x2F1
#define GS_TIEBREAK 0x2F5
#define BD_METHOD_EXIT 7	/* an exit or a desync: the game restarts from synced state (Ranked) */

static u32 be32(const u8 *p)
{
	return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}

static int report_slot(u32 game, u32 tiebreak)
{
	return (int)(game - 1) * SO_RANKED_PLAYS_PER_GAME + (int)tiebreak;
}

static int no_send(void *ctx, const char *match_id, u32 tag)
{
	(void)ctx;
	(void)match_id;
	(void)tag;
	return -1;	/* (not armed: nothing is sent, no attempt spent) */
}

void so_xr_init(SoXr *xr)
{
	memset(xr, 0, sizeof(*xr));
	so_ranked_init(&xr->set);
	memset(xr->ticket, 0xFF, sizeof(xr->ticket));
	so_rank_reset(&xr->rank, 0, no_send, NULL);
}

int so_xr_assign(SoXr *xr, const SoRankedAssign *a)
{
	u32 gen;
	int res = so_ranked_assign(&xr->set, a, &gen);
	if (res < 0)
		return res;
	xr->gen = gen;
	memset(&xr->ow, 0, sizeof(xr->ow));
	memset(&xr->players, 0, sizeof(xr->players));
	xr->stall_passes = 0;
	xr->setup_game = xr->cp_side = xr->removed_n = 0;
	xr->rup = NULL;
	memset(xr->ticket, 0xFF, sizeof(xr->ticket));
	return res;
}

int so_xr_live(const SoXr *xr)
{
	return xr && so_ranked_is_current(&xr->set, xr->gen);
}

void so_xr_latch(SoXr *xr, const SoMatchResult *m)
{
	int i;
	if (!so_xr_live(xr) || xr->players.latched || !m || strcmp(m->match_id, xr->set.match_id))
		return;
	xr->players.latched = 1;
	xr->players.player_count = m->player_count > SO_MAX_PLAYERS ? SO_MAX_PLAYERS : m->player_count;
	for (i = 0; i < xr->players.player_count; i++) {
		memcpy(xr->players.uid[i], m->players[i].uid, sizeof(xr->players.uid[i]));
		xr->players.uid[i][sizeof(xr->players.uid[i]) - 1] = 0;
		xr->players.rank[i] = m->players[i].rank;
	}
}

/* ---- 0xBF, 0xC1, 0xB3 ---------------------------------------------------------------------- */

/* Stricter than Dolphin, which takes any 0xBF in any mode and copies its set entries onto the
 * ordered selections by their place in its list (its own TODO: an entry for player 2 alone would
 * land on player 1). GameSetup always sets both players of the singles set (CompleteGamePrep), so
 * here exactly ports 1 and 2 must be set, and with what a fixed-rules match allows: a character of
 * the 26, a colour Melee has, a stage of the match's list. Then Dolphin's order and port order are
 * the same. A 0xBF from our own Melee that fails is a fault the lobby ends on (at the next ready
 * 0xB3, as a selection the mode does not allow), rather than a match block the PC never builds. */
int so_xr_bf(SoXr *xr, const u8 *req, const u16 *allowed, int allowed_count)
{
	SoXrOverwrite ow;
	int i, ok = 0;
	memset(&ow, 0, sizeof(ow));
	ow.stage = so_get_u16(req + 1);
	for (i = 0; i < allowed_count; i++)
		if (allowed[i] == ow.stage)
			ok = 1;
	for (i = 0; i < SO_MAX_PLAYERS; i++) {
		const u8 *e = req + 3 + i * 3;
		if ((e[0] != 0) != (i < 2))
			ok = 0;
		if (i < 2) {
			ow.chr[i] = e[1];
			ow.color[i] = e[2];
			if (e[1] >= SO_XR_CHARS || e[2] >= SO_XR_COLORS)
				ok = 0;
		}
	}
	if (!ok) {
		memset(&xr->ow, 0, sizeof(xr->ow));
		xr->ow.bad = 1;
		return -1;
	}
	ow.count = 2;
	xr->ow = ow;
	return 0;
}

void so_xr_bf_clear(SoXr *xr)
{
	if (xr)
		memset(&xr->ow, 0, sizeof(xr->ow));
}

/* prepareOnlineMatchState's "Overwrite selections": character, colour and stage only (not whether
 * the stage is selected), on the copies the match block is built from; the netplay's own
 * selections stay as they came. Kept from one 0xBF to the next, or to 0xBA. */
int so_xr_overlay(const SoXr *xr, SoSelections *const *ordered, int n)
{
	int i;
	if (!xr)
		return 0;
	if (xr->ow.bad)
		return 1;
	for (i = 0; i < xr->ow.count && i < n; i++) {
		if (!ordered[i])
			continue;
		ordered[i]->character_id = xr->ow.chr[i];
		ordered[i]->character_color = xr->ow.color[i];
		ordered[i]->stage_id = xr->ow.stage;
	}
	return 0;
}

/* GameSetup's steps (InitStrikingSteps, InitCounterpickingSteps) and what HandleOpponentStep takes
 * from each. Dolphin passes any step through; the game then uses its values as they are (its one
 * check, a disabled stage in CHOOSE_STAGE, desyncs on purpose), so a character or colour out of the
 * game's tables, or a stage of no list, would reach its scene and the match block. Here the
 * connection ends instead, as for a step that contradicts itself. */
enum { STEP_COLOR = 1, STEP_STRIKE1, STEP_STRIKE2, STEP_BAN, STEP_PICK, STEP_CHAR };
static const u8 striking[5] = { STEP_COLOR, STEP_COLOR, STEP_STRIKE1, STEP_STRIKE2, STEP_STRIKE1 };
static const u8 striking_owner[5] = { 0, 1, 0, 1, 0 };	/* (player_idx: 0 the decider) */
static const u8 counterpicking[4] = { STEP_BAN, STEP_PICK, STEP_CHAR, STEP_CHAR };	/* (winner, loser,
								 * winner, loser) */

/* GetVanilaMaxColors, by the game's character ID (CKIND, the 26 of the CSS) */
static const u8 max_colors[SO_XR_CHARS] = {
	6, 5, 4, 4, 6, 4, 5, 4, 5, 5, 4, 4, 5, 4, 4, 5, 5, 6, 5, 5, 4, 5, 5, 5, 4, 5,
};

static int stage_ok(u8 stage, const u16 *allowed, int n)
{
	int i;
	for (i = 0; i < n; i++)
		if (allowed[i] == stage)
			return 1;
	return 0;
}

/* The step's kind in the game being prepared, 0 for none */
static u8 step_kind(const SoXr *xr, u8 idx)
{
	if (xr->setup_game == 1)
		return idx < sizeof(striking) ? striking[idx] : 0;
	if (xr->setup_game > 1)
		return idx < sizeof(counterpicking) ? counterpicking[idx] : 0;
	return 0;	/* (no game_setup yet: GameSetup sends it before its first step) */
}

/* A stage this setup's strikes or ban took away (PrepareStageStep disables them) */
static int removed(const SoXr *xr, u8 stage)
{
	u32 i;
	for (i = 0; i < xr->removed_n; i++)
		if (xr->removed[i] == stage)
			return 1;
	return 0;
}

/* A completed stage step's removals, for the steps after it */
static void note_removals(SoXr *xr, u8 kind, const SoGamePrepStep *s)
{
	u32 i, n = kind == STEP_STRIKE2 ? 2 : kind == STEP_STRIKE1 || kind == STEP_BAN ? 1 : 0;
	for (i = 0; i < n && xr->removed_n < sizeof(xr->removed); i++)
		xr->removed[xr->removed_n++] = s->stage_selections[i];
}

void so_xr_local_step(SoXr *xr, const SoGamePrepStep *s)
{
	if (so_xr_live(xr))
		note_removals(xr, step_kind(xr, s->step_idx), s);
}

int so_xr_step_ok(SoXr *xr, const SoGamePrepStep *s, u8 remote_idx, const u16 *allowed, int allowed_count)
{
	u8 kind, idx = s->step_idx;
	if (!so_xr_live(xr) || remote_idx > 1 || !(kind = step_kind(xr, idx)))
		return 0;
	if (xr->setup_game == 1) {
		if (striking_owner[idx] != remote_idx)
			return 0;
	} else {
		/* (the previous game's winner bans and picks a character first: the opponent owns one pair) */
		u8 side = idx & 1 ? 2 : 1;
		if (xr->cp_side && xr->cp_side != side)
			return 0;
		xr->cp_side = side;
	}
	switch (kind) {
	case STEP_COLOR:
	case STEP_CHAR:
		return s->char_selection < SO_XR_CHARS && s->char_color_selection < max_colors[s->char_selection];
	case STEP_STRIKE2:
		if (!stage_ok(s->stage_selections[1], allowed, allowed_count) || removed(xr, s->stage_selections[1]) ||
		    s->stage_selections[1] == s->stage_selections[0])
			return 0;
		/* fall through */
	default:
		/* a stage of the list that this setup has not struck or banned (GameSetup disables those; a
		 * pick of one would desync on purpose, HandleOpponentStep) */
		if (!stage_ok(s->stage_selections[0], allowed, allowed_count) || removed(xr, s->stage_selections[0]))
			return 0;
		note_removals(xr, kind, s);
		return 1;
	}
}

/* prepareGamePrepOppStep: not found (all zeros), or found with skip false and the step's values.
 * A fault (the opponent contradicted a step) answers not found: the caller ends the connection,
 * and GameSetup's disconnect path takes the set (never a guessed step). */
void so_xr_c1(int res, const SoGamePrepStep *s, u8 *out)
{
	memset(out, 0, SO_XR_C1_LEN);
	if (res != SO_NP_PREP_FOUND)
		return;
	out[0] = 1;
	out[2] = s->char_selection;
	out[3] = s->char_color_selection;
	out[4] = s->stage_selections[0];
	out[5] = s->stage_selections[1];
}

/* Dolphin writes the recovery state's stocks and percents in every ready 0xB3 (its default state:
 * 4 stocks, 0%), and the recovered timer after the mode's 8 minutes. */
void so_xr_recovery_block(u8 *block, const SoDesyncRecovery *rec)
{
	int i, use = rec && rec->is_recovering && !rec->is_waiting && !rec->is_error;
	for (i = 0; i < 4; i++) {
		block[0x62 + i * 0x24] = use ? rec->state.stocks_remaining[i] : 4;
		so_put_u16(block + 0x70 + i * 0x24, use ? rec->state.current_health[i] : 0);
	}
	if (use)
		so_put_u32(block + 0x10, rec->state.seconds_remaining);
}

/* The players' rank values and MMR for the replay's Game Start, narrowed as EXI.cpp does (u32
 * count, u16 placements). */
void so_xr_rank_records(u8 *out, const SoMatchResult *m)
{
	int i;
	memset(out, 0, SO_XR_RANKS_LEN);
	for (i = 0; m && i < SO_MAX_PLAYERS && i < m->player_count; i++) {
		const SoRank *r = &m->players[i].rank;
		u8 *o = out + i * 16;
		so_put_u32(o, r->rating);
		so_put_u32(o + 4, (u32)r->update_count);
		so_put_u16(o + 8, (u16)r->global_placement);
		so_put_u16(o + 10, (u16)r->regional_placement);
		so_put_u32(o + 12, r->mmr);
	}
}

/* ---- the set's events ---------------------------------------------------------------------- */

/* A 0x35 (its table: [0x35][len][(cmd, u16 size) ...], len + 1 bytes) followed in the same write
 * by its 0x36 (SendGameInfo.asm builds both in one buffer). */
int so_xr_game_info(SoXr *xr, const u8 *buf, u32 len)
{
	u32 table, at, size = 0, i, n;
	const u8 *gs;
	if (!xr || len < 2 || buf[0] != SO_RR_CMD_DESCRIPTIONS)
		return SO_RANKED_INVALID;
	if (!so_xr_live(xr))
		return SO_RANKED_STALE;
	table = (u32)buf[1] + 1;
	for (i = 2; i + 3 <= table && i + 3 <= len; i += 3)
		if (buf[i] == SO_RR_CMD_GAME_START)
			size = (u32)buf[i + 1] << 8 | buf[i + 2];
	at = table;
	if (size < GS_TIEBREAK + 3 || at + 1 + size > len || buf[at] != SO_RR_CMD_GAME_START)
		return SO_RANKED_INVALID;
	gs = buf + at;
	/* the Game Start holds 51 bytes of the ID (EXI.cpp matchId.resize(51), 0xB3 here): the set's
	 * whole when shorter (then a NUL), else its first 51 */
	n = strlen(xr->set.match_id);
	if (n > SO_RR_MATCH_ID_LEN)
		n = SO_RR_MATCH_ID_LEN;
	if (memcmp(gs + GS_MATCH_ID, xr->set.match_id, n) || (n < SO_RR_MATCH_ID_LEN && gs[GS_MATCH_ID + n] != 0))
		return SO_RANKED_STALE;
	return so_ranked_on_game_start(&xr->set, xr->gen, be32(gs + GS_GAME_INDEX), be32(gs + GS_TIEBREAK));
}

int so_xr_status(SoXr *xr, u8 idx)
{
	if (!so_xr_live(xr))
		return SO_RANKED_STALE;
	if (idx >= 10 && idx < 10 + SO_RANKED_MAX_GAMES) {	/* (GameSetup's minor_load, before any step) */
		xr->setup_game = (u8)(idx - 9);
		xr->cp_side = 0;
		xr->removed_n = 0;
	}
	return so_ranked_on_status(&xr->set, xr->gen, idx);
}

int so_xr_report(SoXr *xr, const u8 *bd, u32 len, SoSyncedState *sync)
{
	SoReportGame g;
	int res, i;
	if (!so_xr_live(xr))
		return SO_RANKED_STALE;
	if (so_report_decode(&g, bd, len) < 0 || g.mode != SO_MODE_RANKED)
		return SO_RANKED_INVALID;
	res = so_ranked_on_report(&xr->set, xr->gen, bd, len);
	if (res != SO_RANKED_OK)
		return res;	/* (a repeat or a refusal: no second ticket, no second 0x86) */
	if (xr->rup)	/* (once per report the outbox took: a repeat has no second ticket) */
		xr->ticket[report_slot(g.game_index, g.tiebreak_index)] =
			(s8)so_rup_note_bd(xr->rup, g.game_index, g.tiebreak_index);
	if (g.game_end_method != BD_METHOD_EXIT)
		return SO_RANKED_OK;
	/* handleReportGame: Ranked, method 7: our synced values go to the opponent */
	memset(sync, 0, sizeof(*sync));
	strlcpy(sync->match_id, xr->set.match_id, sizeof(sync->match_id));
	sync->game_index = g.game_index;
	sync->tiebreak_index = g.tiebreak_index;
	sync->seconds_remaining = g.synced_seconds;
	for (i = 0; i < 4; i++) {
		sync->stocks_remaining[i] = g.players[i].synced_stocks;
		sync->current_health[i] = g.players[i].synced_percent;
	}
	return SO_XR_SEND_SYNCED;
}

int so_xr_set_complete(SoXr *xr, u8 end_mode)
{
	if (!so_xr_live(xr))
		return SO_RANKED_STALE;
	return so_ranked_on_set_complete(&xr->set, xr->gen, end_mode);
}

int so_xr_cleanup(SoXr *xr)
{
	so_xr_bf_clear(xr);
	if (!so_xr_live(xr))
		return SO_RANKED_STALE;
	return so_ranked_on_cleanup(&xr->set, xr->gen);
}

/* ---- quality, stalls, stopping ------------------------------------------------------------- */

int so_xr_quality(SoXr *xr)
{
	if (!so_xr_live(xr) || xr->set.detached)
		return 0;
	so_ranked_on_poor_performance(&xr->set, xr->gen);	/* (once a set; only while a game is on) */
	return 1;
}

int so_xr_stall(SoXr *xr, int stalled)
{
	if (!stalled) {
		xr->stall_passes = 0;
		return 0;
	}
	if (++xr->stall_passes <= SO_XR_STALL_PASSES)
		return 0;
	xr->stall_passes = 0;
	return 1;
}

void so_xr_game_start(SoXr *xr)
{
	if (xr)
		xr->stall_passes = 0;
}

int so_xr_local_stop(SoXr *xr)
{
	if (!so_xr_live(xr))
		return 0;
	return so_ranked_on_exit(&xr->set, xr->gen) == SO_RANKED_OK;
}

/* ---- the replay and the rank --------------------------------------------------------------- */

void so_xr_upload(SoXr *xr, SoRup *rup)
{
	xr->rup = rup;
}

int so_xr_ticket(const SoXr *xr, u32 game, u32 tiebreak)
{
	if (game < 1 || game > SO_RANKED_MAX_GAMES || tiebreak >= SO_RANKED_PLAYS_PER_GAME)
		return -1;
	return xr->ticket[report_slot(game, tiebreak)];
}

int so_xr_fetch_rank(SoXr *xr, u32 now_ms)
{
	u32 gen;
	const char *id = so_ranked_rank_match(&xr->set, &gen);
	if (!id)
		return SO_RANK_STALE;
	return so_rank_fetch(&xr->rank, xr->set.account_gen, gen, id, now_ms);
}

int so_xr_e3(const SoXr *xr, u8 *out, u32 size)
{
	if (!xr || !xr->rank.account || size < SO_RANK_E3_LEN)
		return 0;
	so_rank_e3(&xr->rank, SO_RANK_SHOW_BOTH, out, size);
	return 1;
}
