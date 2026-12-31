# SlippWii: online, the character select screen's Rumble switch alone decides
# whether the controller rumbles.
#
# Melee asks gm_RumbleEnabledForPlayer(port, nametag) as a match is set up, with
# the in-game player's number for the port, and a player it says no for never
# rumbles. Online that number is the seat Slippi gives, not the controller's
# port: with port 2's Options > Rumble off, a player on port 1 whose switch said
# On had no rumble in the games they were seated second.
#
# So in Slippi's online scenes (major 8) the answer is yes for everyone. Slippi
# drops the rumble of the other players (Online/Core/HandleRumble.asm), and
# `motor` (tools/css_delay/glue.s) silences the local one's with the switch off.
#
# Gecko C2 at 0x801677F8, the function's entry (mflr r0): r0, r12 and cr0 are free.

	lis	r12, 0x8048
	lbz	r12, -0x62D0(r12)	# the major scene (0x80479D30)
	cmpwi	r12, 8
	bne	1f
	li	r3, 1
	blr
1:	mflr	r0			# the replaced instruction
