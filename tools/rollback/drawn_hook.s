# SlippWii rollback: a Gecko C2 code in HSD_VIDrawDoneXFB (0x80376378), where a frame's drawing has just
# finished and its buffer's state is written: the next to go up, or, one waiting already, the one after it.
# Then the engine is told, with that state's address (rollback.c, rb_trace_hook, kind 2): it may put the
# frame up at once (late_flip) and write another. In the interrupt of a finished draw, interrupts off; no
# register but r1, r30 and r31 is read again there, and the return address is on the stack already.

	.include "find_engine.inc"

	stw	r0, 0(r31)		# the replaced instruction
	FIND_ENGINE r12, r11, 1f
	addi	r3, r12, 0x40
	li	r4, 2
	mr	r5, r31
	addi	r12, r12, ENGINE_CALLS + 8
	mtctr	r12
	bctrl
1:
