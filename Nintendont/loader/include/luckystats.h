/* SlippWii: finished games to the player's Lucky Stats account (source/luckystats.c). */
#ifndef __LUCKYSTATS_H__
#define __LUCKYSTATS_H__

#include <gctypes.h>

/* When SlippWii starts, before its game list (main.c): keeps the clock, and with `send` uploads the games
 * saved since the last time. Does nothing more without a key: the signed-in account's
 * /slippwii/accounts/NAME.luckystats.txt, or else /slippwii/luckystats.txt. `now`: seconds since 1970 by
 * the console's clock (what the saved games are named by). Returns 1 when B stopped it (main.c: the menu,
 * not Auto Update or Auto Boot), else 0. */
int LuckyStats_Run(u32 now, int send);

/* Before the account signed in changes (accounts.c: sign in, sign out, forget): what is waiting goes with
 * the key that applied until now; what can't go (skipped, failed, no key) is never sent, so the next
 * account's key does not send it. Says so when a key was there. Instant when nothing is waiting. */
void LuckyStats_AccountChange(void);

#endif
