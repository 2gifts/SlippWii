# SlippWii: Slippi Dolphin's optional code "Flash Red on Failed L-Cancel" [Achilles1515, Fizzi], its colour.
# Built with lcancel_trigger.s into Nintendont/kernel/gecko/g_opt_lcancel.bin by tools/build_lcancel_flash.py.
#
# Slippi's own code finds the fighter's data 0x60 bytes after the fighter's GObj. That holds only when the two
# happen to lie side by side in the heap: with the game's objects grouped (tools/rollback/group_objects.s, since
# 1.10.0-beta.1) they never do in an online match, and the flash then wrote its colour over other GObjs: the
# magnifier's draw function became -32.0 and the game crashed at the next frame drawn. Here both halves take the
# data's own address. What they write, and when, is Slippi's.
#
# Gecko C2 at 0x800C0148, ftCo_800C0134 (addi r3, r31, 0x488). r31 the fighter's data; r12 is free.

	.set	OVERLAY, 0x488		# the fighter's colour overlay
	.set	FLAGS, OVERLAY + 0x7C

	addi	r3, r31, OVERLAY	# the replaced instruction
	lbz	r12, FLAGS(r31)
	cmpwi	r12, 0xD4		# lcancel_trigger.s's mark
	bne	9f
	li	r12, 0x91
	stb	r12, FLAGS(r31)
	lis	r12, 0x437F		# red 255.0
	stw	r12, OVERLAY + 0x30(r31)
	lis	r12, 0xC200		# alpha -32.0
	stw	r12, OVERLAY + 0x3C(r31)
	li	r12, 0
	stw	r12, OVERLAY + 0x34(r31)
	stw	r12, OVERLAY + 0x38(r31)
	stw	r12, OVERLAY + 0x40(r31)	# the blend a frame
	stw	r12, OVERLAY + 0x44(r31)
	stw	r12, OVERLAY + 0x48(r31)
	lis	r12, 0xC280		# -64.0
	stw	r12, OVERLAY + 0x4C(r31)
	lis	r12, 0x800C		# past the overlay's reset
	ori	r12, r12, 0x0150
	mtctr	r12
	bctr
9:
