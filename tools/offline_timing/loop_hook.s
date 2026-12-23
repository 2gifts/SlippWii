# Offline timing tests: a frame's work begins (HSD_PerfSetStartTime's entry, 0x8037E214)
.macro ARG
.endm
	.include "call_bot.inc"
	CALL_BOT 8
	mflr	r0			# the replaced instruction
