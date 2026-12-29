# SlippWii rollback: the stock icons are set up again only when they change.
#
# fn_802F9410, each player's stock display (melee/if/ifstock.c), asks for its 5 icons' animations and
# plays them every frame, for icons that look the same: about 0.1 ms a player, in every frame run
# again too, and the pages of its joints, textures and animations written, so in every savestate. In
# an online game (and only there: offline runs this codeset too, and stays Melee's own) it is left out while nothing it draws from has
# changed for SETTLED of its runs: the stocks, the character, its costume and which of its two
# fighters is out (Zelda or Sheik: the icon), and its own state (each icon's 0-10). What it would
# write then is what is there. Never before the players move (scene frame 120: the display is new, and
# what this keeps from the last game is dropped), nor while a team mate's stock flies over.
#
# What it was last run with is kept in the player's own data, in the second flying stock's path
# (ifStock_804A1378.x204[].steal[1], written whole before that is used): the game's memory, so a
# rollback takes it back with the rest.
#
# Gecko C2 at 0x802F9410 (mflr r0): r3 the display's object; r0 and r4-r12 are free.

	.set	SETTLED, 60

	lis	r12, 0x8048
	lbz	r11, -0x62D0(r12)	# 0x80479D30: the scene, major
	cmpwi	r11, 8
	bne	9f
	lbz	r11, -0x62CD(r12)	# minor: an online game
	cmpwi	r11, 2
	bne	9f
	lwz	r11, 0x2C(r3)		# the player's data: player, mode, flag, from (2), icons (7), paths
	lwz	r4, 0(r11)
	rlwinm.	r0, r4, 0, 8, 15	# mode 0: stocks as icons
	bne	9f
	lhz	r0, 10(r11)		# a stock flying over
	cmpwi	r0, 0
	bne	9f
	li	r12, 0
	lis	r5, 0x8048
	lwz	r0, -0x62A0(r5)		# 0x80479D60: the scene's frames
	cmplwi	r0, 120
	blt	2f
	lwz	r5, 4(r11)
	lwz	r6, 8(r11)
	rlwinm	r0, r4, 8, 24, 31
	mulli	r0, r0, 0xE90
	lis	r10, 0x8045		# 0x80453080: the player's block
	addi	r10, r10, 0x3080
	add	r10, r10, r0
	lbz	r7, 0x0C(r10)		# which of its fighters is out, and that one's object
	rlwinm	r9, r7, 2, 0, 29
	add	r9, r9, r10
	lwz	r8, 0xB0(r9)
	lbz	r0, 0x44(r10)		# the costume
	rlwimi	r7, r0, 8, 16, 23
	lbz	r0, 0x8E(r10)		# the stocks
	rlwimi	r7, r0, 16, 8, 15
	lwz	r9, 4(r10)		# the character
	lwz	r0, 0x34(r11)
	cmpw	r0, r4
	lwz	r0, 0x38(r11)
	cmpw	cr1, r0, r5
	lwz	r0, 0x3C(r11)
	cmpw	cr5, r0, r6
	lwz	r0, 0x40(r11)
	cmpw	cr6, r0, r7
	lwz	r0, 0x44(r11)
	cmpw	cr7, r0, r8
	crand	2, 2, 6
	crand	2, 2, 22
	crand	2, 2, 26
	crand	2, 2, 30
	lwz	r0, 0x48(r11)
	cmpw	cr1, r0, r9
	crand	2, 2, 6
	bne	1f
	lwz	r12, 0x30(r11)		# the runs since it changed
	cmplwi	r12, SETTLED
	bgelr
	addi	r12, r12, 1
	b	2f
1:	stw	r4, 0x34(r11)
	stw	r5, 0x38(r11)
	stw	r6, 0x3C(r11)
	stw	r7, 0x40(r11)
	stw	r8, 0x44(r11)
	stw	r9, 0x48(r11)
2:	lwz	r0, 0x30(r11)
	cmpw	r0, r12
	beq	9f
	stw	r12, 0x30(r11)
9:	mflr	r0			# the replaced instruction
