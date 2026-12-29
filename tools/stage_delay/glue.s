# Slippi Online (Wii): the online delay on the stage screens (stage_delay.c).
#
# One Gecko C2 code at 0x801A4D34, the entry of the game loop a scene runs once
# it is loaded (gm_801A4D34): stage_delay_load makes the text in the two scenes
# it is for, Slippi's online stage select and Ranked's GameSetup (whose own code
# is in a file, at another address each time), and a GObj whose process, `think`,
# runs stage_delay_think every frame. Both go with the scene.
#
# Position independent (built by tools/pic_code.py): the entry code, the data
# (struct Ui), `think`, the C, then `tail`: the replaced instruction, which the
# C2 code's branch back follows.

	.section .pic_start, "ax"
	.globl	_start
_start:
	stwu	r1, -0x90(r1)
	stmw	r3, 0x08(r1)
	mflr	r0
	stw	r0, 0x84(r1)
	bl	1f
1:	mflr	r3
	addi	r3, r3, (ui - 1b)	# Ui *
	addi	r4, r3, (think - ui)
	bl	stage_delay_load	# (Ui *, think)
	lwz	r0, 0x84(r1)
	mtlr	r0
	lmw	r3, 0x08(r1)
	addi	r1, r1, 0x90
	b	tail

# struct Ui (stage_delay.c), in the 640x480 of a canvas of its own
	.balign	4
ui:
	.long	0			# 0x00 text (0: not one of the scenes)
	.long	0			# 0x04 the delay shown
	.byte	0, 0, 0, 0		# 0x08 subtexts
	.float	320			# 0x0C x: the middle
	.float	404			# 0x10 y, stage select: between its title and its frame
	.float	283			# 0x14 y, GameSetup: the foot of its panel, below OK and Redo
	.float	1.5			# 0x18 the shadow's offset
	.float	0.42			# 0x1C size
	.float	1			# 0x20
	.long	0xFFFFFFFF		# 0x24 white
	.long	0x000000FF		# 0x28 black
fmt:
	.string	"Delay Frames: %d - D-Pad Up or Down"	# 0x2C
	.org	fmt + 40
	.balign	4

# GObj process: think(gobj)
think:
	stwu	r1, -0x10(r1)
	mflr	r0
	stw	r0, 0x14(r1)
	bl	2f
2:	mflr	r4
	addi	r4, r4, (ui - 2b)
	bl	stage_delay_think	# (gobj, Ui *)
	lwz	r0, 0x14(r1)
	mtlr	r0
	addi	r1, r1, 0x10
	blr

	.section .pic_tail, "ax"
tail:
	mflr	r0			# the replaced instruction
