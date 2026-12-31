# SlippWii rollback: a Gecko C2 code in HSD_VICopyXFBAsync (0x80376218), just before the call that copies
# the finished frame to its frame buffer. A token for the GPU, as GXSetDrawSync writes one: its interrupt
# (copied_hook.s) comes when all the frame's drawing is done and the copy starts, where the usual one, of a
# finished draw, comes at the copy's end, 0.4 ms later. r4 and r5 are the call's; r0, r11 and r12 are free.

	addi	r3, r30, 0x1400		# the replaced instruction
	lis	r12, 0xCC01		# (the GX FIFO, 0xCC008000)
	li	r0, 0x61
	stb	r0, -0x8000(r12)
	lis	r11, 0x4800
	stw	r11, -0x8000(r12)
	stb	r0, -0x8000(r12)
	lis	r11, 0x4700
	stw	r11, -0x8000(r12)
