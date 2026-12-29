/* slippi_online/so_ranked_day.h
 * Ranked Day: the day in every four on which Slippi lets an account without a subscription play Ranked.
 *
 * There is no service to ask: Slippi Launcher works it out from the date (slippi-launcher,
 * renderer/pages/home/overview/ranked_day_status/ranked_day_status.tsx, getFullAccessTimes): 24 hours from
 * 08:00 UTC, every fourth day counted from 2024-04-15. So does this. What the matchmaker allows is its own
 * affair: this only says when.
 *
 * A Wii's clock is the player's local time, with no zone, and often wrong. The time here is the `Date` of
 * an answer of Slippi's own servers (so_http.c, over checked TLS: the profile's, asked for at the Online
 * Play menu), carried on by the kernel's clock. Until one has come there is nothing to show.
 */
#ifndef SO_RANKED_DAY_H
#define SO_RANKED_DAY_H

#include "global.h"

/* An HTTP Date ("Tue, 29 Dec 2026 18:06:35 GMT", the one form RFC 9110 lets a server send) in seconds since
 * 1970, or 0: another form, or not a date. */
u32 so_http_date(const char *text);

enum { SO_RANKED_DAY_UNKNOWN, SO_RANKED_DAY_NOW, SO_RANKED_DAY_NEXT };

/* At `utc` (seconds since 1970): SO_RANKED_DAY_NOW and the seconds it still lasts, or SO_RANKED_DAY_NEXT and
 * those until the next begins. */
int so_ranked_day(u32 utc, u32 *left);

/* A server's Date header has come (so_http.c). */
void so_ranked_day_heard(const char *date, u32 now_ms);
/* The CSS's answer (0xE6): [state, days, hours, minutes], a minute begun counted whole. */
void so_ranked_day_answer(u8 out[4], u32 now_ms);

#endif
