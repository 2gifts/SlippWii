# SlippWii rollback: the heap has no free cell of the size the game asks for, and its next step would be a
# stop (HSD_MemAlloc's assert). A Gecko C2 code in OSAllocFromHeap (0x80343F2C, li r3, 0: no memory): the
# engine gives back pages it took from that heap (rollback.c, rb_heap_short, after the engine), and the
# search is made again from the first free cell, until it finds one or the engine has nothing left to give.
# In there: r3 the size, r5 the heap's descriptor (its free list at 4), r6 the cell looked at. A leaf, with
# no stack frame.

	.include "find_engine.inc"

	FIND_ENGINE r12, r11, 1f
	stwu	r1, -0x18(r1)
	mflr	r0
	stw	r0, 0x1C(r1)
	stw	r3, 0x08(r1)
	stw	r5, 0x0C(r1)
	mr	r4, r5
	addi	r3, r12, 0x40
	addi	r12, r12, ENGINE_CALLS + 12
	mtctr	r12
	bctrl
	cmpwi	r3, 0
	lwz	r3, 0x08(r1)
	lwz	r5, 0x0C(r1)
	lwz	r0, 0x1C(r1)
	mtlr	r0
	addi	r1, r1, 0x18
	beq	1f
	lwz	r6, 4(r5)
	lis	r12, 0x8034
	ori	r12, r12, 0x3F1C	# the loop's test: r6 a cell?
	mtctr	r12
	bctr
1:	li	r3, 0			# the replaced instruction
