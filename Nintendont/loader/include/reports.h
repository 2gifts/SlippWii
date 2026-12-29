/* SlippWii: problem reports, sent to the developer from the Wii (source/reports.c). */
#ifndef __REPORTS_H__
#define __REPORTS_H__

/* When SlippWii starts, before Lucky Stats and Auto Update (main.c): a report the kernel saved since the
 * last time (a crash, a freeze, a desync) is asked about or sent, as "Send Reports" (Settings) says.
 * Nothing is shown when there is none. `auto_boot`: the game starts by itself, so the question waits 20 s
 * and no longer. Returns 1 when B was pressed (main.c: the menu), else 0. */
int Reports_Run(int auto_boot);

/* "Send Logs Now" (Settings): the newest logs on the card, whatever they are about. */
void Reports_SendNow(void);

/* This card's code, by which the developer finds its reports: made the first time it is asked for. */
const char *Reports_Code(void);

/* tests (tools/menu_shot.py --rows 199, SlippWiiMenuTest): the question for 8 s, then Send Logs Now. */
#define REPORTS_TEST 199
void Reports_Test(void);

#endif
