# SlippWii: "Flash Red on Failed L-Cancel", its trigger (see lcancel_color.s).
#
# Gecko C2 at 0x8008D690, ftCo_LandingAir_EnterWithLag (lbz r5, 0x67F(r5)). r3 the fighter's GObj, r5 its data;
# r11 and r12 are free.

	lis	r12, 0x8048
	lwz	r12, -0x62D0(r12)	# 0x80479D30: the scene
	rlwinm	r12, r12, 8, 16, 31
	cmpwi	r12, 0x0208		# an online match: only the player's own character
	bne	1f
	lwz	r12, -0x49E4(r13)	# Slippi's online data
	lbz	r12, 0(r12)		# the local player
	lbz	r11, 0x0C(r5)
	cmpw	r12, r11
	bne	9f
1:	lbz	r12, 0x67F(r5)		# frames since L, R or Z
	cmpwi	r12, 7
	blt	9f
	li	r12, 0xD4
	stb	r12, 0x504(r5)
9:	lbz	r5, 0x67F(r5)		# the replaced instruction
