# SlippWii: the OS gives the floating point registers to another context with no page fault in between.
#
# After an interrupt that used the floating point, MSR's FP is off and the game's next float instruction
# comes to OSSwitchFPUContext (0x803455DC, r4 = the running context): the registers' last owner
# (0x800000D8) gets them saved, r4's are loaded, and rfi goes back. It sets SRR1, saves, sets SRR0, writes
# r4's state (0x1A2), and only then goes back. A write there to a page a background save holds protected
# (rollback.c, rb_dsi) is a second exception, and that one's SRR0 and SRR1 take the place of these: the
# handler went back into itself, with the game's registers (r4 = 0: a write to 0x1A2, exception 2 at
# 8034564C, 4 runs of 4 at 44 and 64 ms one way, 2026-12-27), or, from the save, to the game with
# interrupts off.
#
# So what it will write is written here first, as it is: the fault comes and goes before SRR0 and SRR1
# hold anything (the OS has the game's in the context). Interrupts are off, so nothing is protected again
# before the rfi.
#
# Gecko C2 at 0x803455DC (mfmsr r5): r3, r5 and cr are free (in the context by now).

	lhz	r5, 0x1A2(r4)			# the running context's state
	sth	r5, 0x1A2(r4)
	lis	r3, 0x8000
	lwz	r5, 0xD8(r3)			# the last owner: its registers, 0x90 to 0x2C7, two pages at most
	cmpwi	r5, 0
	beq	1f
	lwz	r3, 0x90(r5)
	stw	r3, 0x90(r5)
	lwz	r3, 0x2C4(r5)
	stw	r3, 0x2C4(r5)
1:	mfmsr	r5				# the replaced instruction
