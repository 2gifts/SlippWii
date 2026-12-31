# sinf and cosf (Melee's trigf.c) in less time, with the same result to the bit: the same sums and products in
# the same order. With four players they are the most costly functions of a frame run again (docs/FOUR_PLAYERS.md).
#
# What is left out: a stack frame and a call for an absolute value, and, for an angle within 45 degrees of 0,
# the trip through memory to make the number of quarter turns an integer and a float again: it is 0. One code
# does both: a cosine is the sine a quarter turn on, but for the smallest angles, where the game's two differ.
#
# A Gecko C2 code at sinf's second instruction. build_online_boot.py makes the first `li r5,0`, and cosf's first
# two `li r5,1` and a branch here. It returns to the caller itself. r5: 1 for a cosine.
	.set TABLES, 0x803B9358		# __sincos_on_quadrant (8 floats), then __sincos_poly (10)
	.set REDUCE, 0x80400778		# __four_over_pi_m1 (4 floats)
	lis	r3,TABLES@ha
	lfs	f0,-6216(r2)		# 2 / pi
	addi	r3,r3,TABLES@l
	lis	r4,REDUCE@ha
	fmuls	f6,f0,f1		# quarter turns
	lfs	f2,-6212(r2)		# 0.5
	lfs	f11,0(r3)		# 0.0
	lfs	f3,REDUCE@l(r4)
	fabs	f9,f6
	fsubs	f0,f1,f11
	lfs	f10,4(r3)		# 1.0
	lfs	f4,(REDUCE+4)@l(r4)
	fadds	f9,f9,f2
	fmadds	f0,f3,f1,f0
	lfs	f7,(REDUCE+8)@l(r4)
	lfs	f8,(REDUCE+12)@l(r4)
	fcmpu	cr0,f9,f10
	fmadds	f0,f4,f1,f0
	li	r4,0
	bge	turns			# (a NaN too)
	fmadds	f0,f7,f1,f0
back:	add	r5,r5,r4
	lfs	f12,-6208(r2)
	fmadds	f5,f8,f1,f0		# the angle from the nearest quarter turn, 1.0 for 45 degrees
	andi.	r0,r5,1
	rlwinm	r6,r5,3,27,28
	fabs	f9,f5
	fmuls	f13,f5,f5
	add	r6,r6,r3
	fcmpu	cr1,f9,f12
	blt	cr1,small
	bne	even
	lfs	f2,36(r3)		# odd powers
	lfs	f3,44(r3)
	lfs	f4,52(r3)
	fmadds	f2,f2,f13,f3
	lfs	f6,60(r3)
	lfs	f7,68(r3)
	fmadds	f2,f13,f2,f4
	lfs	f8,4(r6)
	fmadds	f2,f13,f2,f6
	fmadds	f2,f13,f2,f7
	fmuls	f2,f5,f2
	fmuls	f1,f2,f8
	blr
even:	lfs	f2,32(r3)
	lfs	f3,40(r3)
	lfs	f4,48(r3)
	fmadds	f2,f2,f13,f3
	lfs	f6,56(r3)
	lfs	f7,64(r3)
	fmadds	f2,f13,f2,f4
	lfs	f8,0(r6)
	fmadds	f2,f13,f2,f6
	fmadds	f2,f13,f2,f7
	fmuls	f1,f2,f8
	blr
small:	rlwinm	r6,r4,3,27,28
	cmpw	r5,r4
	add	r6,r6,r3
	lfs	f2,4(r6)
	lfs	f3,0(r6)
	bne	1f
	lfs	f4,68(r3)
	fmuls	f2,f5,f2
	fmadds	f1,f4,f2,f3
	blr
1:	fnmsubs	f1,f5,f3,f2
	blr
turns:	fcmpu	cr0,f1,f11
	stwu	r1,-24(r1)
	fadds	f9,f6,f2
	lis	r0,0x4330
	bge	1f
	fsubs	f9,f6,f2
1:	fctiwz	f9,f9
	stw	r0,16(r1)
	stfd	f9,8(r1)
	lfd	f10,-6200(r2)
	lwz	r4,12(r1)
	slwi	r0,r4,1
	xoris	r0,r0,0x8000
	stw	r0,20(r1)
	lfd	f0,16(r1)
	addi	r1,r1,24
	fsubs	f0,f0,f10
	fsubs	f0,f1,f0
	fmadds	f0,f3,f1,f0
	fmadds	f0,f4,f1,f0
	fmadds	f0,f7,f1,f0
	b	back
