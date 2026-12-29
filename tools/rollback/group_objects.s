# SlippWii rollback: the game's objects of one kind lie together (group_pieces.s), its typed pools.
#
# HSD_ObjAlloc takes one object at a time from the heap when its pool is empty: every task record,
# animation and key track, each written every frame, alone in a heap cell between whatever was taken
# before and after. In an online match an empty pool of small objects takes a block of them.
#
# Gecko C2 at 0x8037ACB8 (li r4, 1): how many HSD_ObjAllocAddFree adds. r31 the pool (its size at 32),
# r3 kept; r0 and r4-r12 are free.

	.set	BLOCK, 8192 - 32

	li	r4, 1			# the replaced instruction
	lis	r12, 0x8048
	lbz	r11, -0x62D0(r12)	# 0x80479D30: the scene, major
	cmpwi	r11, 8
	bne	9f
	lbz	r11, -0x62CD(r12)	# minor: an online match
	cmpwi	r11, 2
	bne	9f
	lwz	r12, 32(r31)
	cmplwi	r12, 512
	bgt	9f
	li	r4, BLOCK
	divwu	r4, r4, r12
9:
