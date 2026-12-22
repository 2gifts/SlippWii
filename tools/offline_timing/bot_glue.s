# Offline timing tests: the bot (bot.c) as one Gecko C2 code at PADRead's end (0x8034DD94,
# mr r3, r20; r31 is past the caller's PADStatus[4]). Then the latency probe's lat_pad, as
# tools/latency_probe/pad_hook.s does: this code is in its place, so the probe reads the bot's
# presses as a controller's. bot_match and bot_loop are reached by the two hooks below, through
# the branch the code handler put here (+4, +8).
	.include "find_probe.inc"

	.section .pic_start, "ax"
	.globl	_start
_start:
	b	pad_entry
	b	bot_match
	b	bot_loop
pad_entry:
	stwu	r1, -0x10(r1)
	subi	r3, r31, 48
	bl	bot_pad
	FIND_PROBE r12, r11, 1f
	subi	r3, r31, 48
	addi	r12, r12, 4
	mtctr	r12
	bctrl
1:	addi	r1, r1, 0x10
	b	tail

	.globl	tb
tb:
	mftb	r3
	blr

	.section .pic_tail, "ax"
tail:
	mr	r3, r20
