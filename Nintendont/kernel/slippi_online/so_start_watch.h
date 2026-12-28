/* slippi_online/so_start_watch.h
 * The clock of the watch for a game that was set up and never started (so_exi.c, so_exi_start_watch): pure, so
 * the kernel's tests hold it. A game is set up when both sides are ready (0xB3); its first poll starts it. In a
 * Ranked set Slippi's GameSetup comes between the two for each new game (0xC4 game_setup_N, from its load): the
 * players strike stages and pick for as long as they like, so the clock waits while it runs and counts from its
 * decision (0xBF, the next game's picks). A tiebreak has no GameSetup: its clock counts from the setup, as in
 * every other mode.
 */
#ifndef SO_START_WATCH_H
#define SO_START_WATCH_H

#include "global.h"

typedef struct {
	u32 since;	/* when the clock started: the setup, or GameSetup's decision */
	u8 on;		/* 1: waiting for the first poll; 2: said that it has not come (once a game); 0: none */
	u8 strikes;	/* GameSetup is on: the clock waits */
} SoStartWatch;

/* Both sides ready (the game asks twice on its way in: the clock from the first) */
static inline void so_sw_setup(SoStartWatch *w, u32 now)
{
	if (!w->on) {
		w->since = now;
		w->on = 1;
	}
}

/* Ranked's GameSetup: begun (on 1: game_setup_N), or its decision made (on 0: 0xBF), the clock from now */
static inline void so_sw_game_setup(SoStartWatch *w, int on, u32 now)
{
	w->strikes = (u8)(on != 0);
	w->since = now;
}

/* The first poll (the game started), or the lobby's end */
static inline void so_sw_clear(SoStartWatch *w)
{
	w->on = 0;
	w->strikes = 0;
}

/* 1 when `limit` ms have gone since the clock started with no first poll (its time in *waited); then the
 * caller looks at the scene, and either says so (on = 2) or waits a second more (since += 1000) */
static inline int so_sw_due(SoStartWatch *w, u32 now, u32 limit, u32 *waited)
{
	if (w->on != 1)
		return 0;
	if (w->strikes) {
		w->since = now;	/* (GameSetup still on: its time does not count) */
		return 0;
	}
	*waited = now - w->since;
	return *waited >= limit && *waited <= 0x7FFFFFFFu;	/* (not one started this very moment) */
}

#endif
