# Offline timing tests: stands where Slippi's codes keep FN_EXITransferBuffer (0x800055F0), which
# the latency probe sends its reports with. There is no Slippi device here: a report (r3, 0x80
# bytes, its number at + 4) is copied to a ring of 8 in RAM, which run.py reads through Dolphin.
	lwz	r5, 4(r3)
	rlwinm	r6, r5, 7, 22, 24	# (n & 7) * 0x80
	lis	r7, 0x801A
	subi	r7, r7, 0x7000 - 0x200	# 0x80199200
	add	r7, r7, r6
	li	r0, 0x20
	mtctr	r0
	subi	r3, r3, 4
	subi	r7, r7, 4
	mr	r8, r7
1:	lwzu	r0, 4(r3)
	stwu	r0, 4(r7)
	bdnz	1b
	lis	r5, 0x801A		# and which match it was, and its frame (bot.c), in words the
	subi	r5, r5, 0x7000		# probe leaves empty
	lwz	r0, 0x2C(r5)
	stw	r0, 4 + 0x54(r8)
	lwz	r0, 0x30(r5)
	stw	r0, 4 + 0x58(r8)
	blr
