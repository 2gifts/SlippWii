/* SlippWii: "Check for Updates" (source/update.c).
 *
 * The Slippi Settings page's first row: asks GitHub for the latest release of the chosen stream and, if
 * it is newer than this one, installs it on the card. Upstream Nintendont's own updater, which this header once
 * declared, is not in Slippi Nintendont.
 */
#ifndef __UPDATE_H__
#define __UPDATE_H__

/* The screens of it. Returns when the person is done; after an update was installed it starts the
 * new version instead (restart.h), or goes back to the Homebrew Channel if that can't be loaded. */
void SlippWii_Update(void);

/* "Update Stream" (Settings): which releases both looks follow, Stable, Beta or another that GitHub's list
 * has (update/upd_streams.h). The chosen one's name for the screen; the next one chosen; and, when the
 * settings are left with another one than before, the question whether to look for updates now. */
const char *SlippWii_StreamName(void);
void SlippWii_StreamNext(void);
void SlippWii_StreamLeave(void);

/* "Auto Update" (Settings), at a start, `now` being the Wii's clock (local time, seconds): when
 * it is due (upd_check_due), the same look as Check for Updates. It says nothing when this is the
 * latest version, and shows a few seconds' note when the look or the download failed. A newer version
 * is installed without a button pressed, after 3 s in which B says not now, and SlippWii restarts. B while the network starts skips it: then 1 (main.c: the menu, not Auto
 * Boot), else 0. */
int SlippWii_AutoUpdate(u32 now);

/* The network up (luckystats.c too), as Wii Settings has it: 0; -ECANCELED when `cancelled`, if
 * given, said to stop; -ETIMEDOUT after NET_START_MS; else < 0, IOS's error. */
int SlippWii_NetworkStart(int (*cancelled)(void));

/* Before the game: a network start skipped with B, which carries on in the background, finished
 * (update.c). `show`: the wait on screen. */
void SlippWii_NetworkSettle(int show);

/* tests (tools/update_wii_test.py): the launch argument "slippwii-update-test=URL;FOLDER", kept by
 * main.c. Only a test build acts on it (source/update_test.inc): there SlippWii_UpdateTest runs the
 * update by itself and returns 1. In every other build it returns 0 and does nothing. */
extern const char *SlippWiiUpdateTest;
int SlippWii_UpdateTest(void);

#endif
