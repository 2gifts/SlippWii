# SlippWii rollback: what the disc wrote is what the game reads.
#
# A disc read into the game's memory is not the CPU's: the game clears the cache of the buffer before
# it (DVDReadAsyncPrio) and not after. While an online match plays, a miss of the second-level cache
# reads the 64 bytes round a line (rollback.c, fetch64), so a read of what lies beside a buffer brings
# in the buffer's own first or last 32 bytes, as they were before the disc's. The music's block headers
# are such buffers: three of 32 bytes, side by side (0x804C4540), one read while the next is on its way,
# the whole match. So the buffer's first and last lines are cleared again here, once the disc is done
# and before anything reads it. (The lines between are in 64-byte lines of the buffer alone, which
# nothing reads before then; so are the game's own two relay buffers, 0x804C6340 on.)
#
# The room before it is quiet_set's (rollback.c): the copies of the stores it watches, 5 instructions
# each. They must be near the game's code, and the codeset has more room than the engine's place.
#
# Gecko C2 at 0x8038F210 (mflr r0): r3 the result; r0 and r5-r12 are free.

	b	1f
	.space	42 * 20
1:	lwz	r12, -0x3EA8(r13)	# 0x804D77F8: the request (HSD_DevCom)
	lwz	r11, 0x10(r12)		# dest
	lwz	r12, 0x14(r12)		# size: a multiple of 32, not 0
	add	r12, r11, r12
	addi	r12, r12, -32
	dcbi	0, r11
	dcbi	0, r12
	sync
	mflr	r0			# the replaced instruction
