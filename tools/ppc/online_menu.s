# SlippWii: which options Slippi's Online Play menu shows.
#
# The menu shows an option only when Melee's MainMenu_CheckIfOptionIsUnlocked
# (0x80229938, NTSC 1.02) says it is unlocked; Slippi's own
# HandleOnlineLockedOptions (0x802299F0, inside it) locks options by the
# account's state: logged out, logged in, update required. One rule of
# SlippWii's own comes first, here, at the function's entry:
#
#   Exit (option 6) is always shown. It is Slippi's "Log-out", which Slippi
#   itself locks in every state: its place in the list, its "Are you sure?"
#   box and its command to the EXI device are Slippi's, and on a Wii they
#   mean "back to the Homebrew Channel" (the kernel: so_exi.c; the name and
#   the line under the menu: tools/menu_edits.py; leaving: exit.s).
#
# Ranked (option 0) is shown as Slippi shows it (since 1.9.0: the kernel plays
# it, so_ranked_job.h; it was hidden before). Exit stays where it is.
#
# Gecko C2 at the function's entry: r3 = menu (8: Slippi's online submenu),
# r4 = option. Returns 0 (locked) or 1.

	cmpwi	r3, 8
	bne	1f
	cmpwi	r4, 6			# OPTION_LOGOUT_IDX: SlippWii's Exit
	bne	1f
	li	r3, 1			# shown
	blr
1:	mflr	r0			# the replaced instruction
