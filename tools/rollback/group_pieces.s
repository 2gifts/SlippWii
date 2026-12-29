# SlippWii rollback: the game's objects of one kind lie together.
#
# A savestate copies every 4 KB page written since the last. Melee's object library takes its joints,
# materials, textures and the rest one at a time, cut from the ends of 1 KB blocks as they come
# (hsdAllocMemPiece: by size, in steps of 32 bytes), so the few that change each frame lie among all
# those that never do: about 100 pages a frame for 20 KB of change. In an online match a size with no
# free piece gets a block of that size alone, all its pieces free: a model's joints follow each other,
# and what does not change stays out of their pages. (group_objects.s: the same for its other
# allocator.) Which piece an object gets is all that differs, and nothing in the game goes by it.
#
# Gecko C2 at 0x80382010 (lwz r28, 16(r31)): no free piece of the size. r31 its entry (size, pieces,
# free pieces, first free piece), r28-r30 saved by the function, r3 its result at 0x8038214C.

	.set	BLOCK, 8192 - 32	# (32: the heap's own word before it)
	.set	BLOCK_JOINTS, 16384 - 32

	lis	r12, 0x8048
	lbz	r11, -0x62D0(r12)	# 0x80479D30: the scene, major
	cmpwi	r11, 8
	bne	9f
	lbz	r11, -0x62CD(r12)	# minor: an online match
	cmpwi	r11, 2
	bne	9f
	lwz	r29, 0(r31)
	li	r4, BLOCK
	cmpwi	r29, 160		# a joint's
	bne	1f
	li	r4, BLOCK_JOINTS
1:	divwu	r30, r4, r29		# how many
	cmpwi	r30, 2
	blt	8f
	lis	r12, 0x8037		# HSD_GetHeap
	ori	r12, r12, 0x5404
	mtctr	r12
	bctrl
	mullw	r4, r30, r29
	lis	r12, 0x8034		# OSAllocFromHeap
	ori	r12, r12, 0x3EF0
	mtctr	r12
	bctrl
	cmplwi	r3, 0
	beq	8f			# (no room: a block as the game takes it)
	lwz	r0, 4(r31)
	add	r0, r0, r30
	stw	r0, 4(r31)
	addi	r30, r30, -1		# the first is the caller's, the rest free, in order
	lwz	r0, 8(r31)
	add	r0, r0, r30
	stw	r0, 8(r31)
	add	r5, r3, r29
	stw	r5, 12(r31)
	mtctr	r30
2:	add	r6, r5, r29
	bdz	3f
	stw	r6, 0(r5)
	mr	r5, r6
	b	2b
3:	li	r0, 0
	stw	r0, 0(r5)
	lis	r12, 0x8038
	ori	r12, r12, 0x214C
	mtctr	r12
	bctr
8:	srwi	r29, r29, 5		# (the size's number, as the function has it)
	addi	r29, r29, -1
9:	lwz	r28, 16(r31)		# the replaced instruction
