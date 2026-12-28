/* SlippWii: the replay files Ranked's test builds kept on the game's drive, deleted.
 *
 * Builds of the ranked branch before its replays moved to RAM (kernel/slippi_online/so_ranked_replay.c)
 * made /slippwii/ranked/ on the game's drive: replays.bin (150 MB), replays.new while it was made, and
 * before that spool00.bin to spool15.bin. Nothing uses them now. They are deleted by those exact names
 * and the folder with them once it is empty; nothing else on the card is touched, a player's own file
 * in that folder included (the folder then stays). */
#ifndef RANKED_LEGACY_H
#define RANKED_LEGACY_H

/* drive "sd" or "usb": the files deleted (0 when the folder is not there: one lookup, every boot). */
int ranked_legacy_clean(const char *drive);

#endif
