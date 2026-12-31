# SlippWii: in an online game, a sound starts one block (5 ms) sooner. The idea and its first form
# are braxtonhall's (their fork's commit 2908ccad).
#
# At 1 delay frame an action's sound comes later online than offline, as the delay frame puts off the
# game's frame, and the sound with it (12 ms by braxtonhall's recordings; docs/INPUT_DELAY.md).
#
# Melee's sound driver works in blocks of 5 ms. At each, __AXOutNewFrame (0x80359724, NTSC 1.02):
#
#	80359750: mr r3, r30			<- here
#	80359754: bl __AXSyncPBs		the voices as they are go to the DSP, which mixes the block
#	...
#	803597bc: lwz r12, -0x4158(r13)		__AXUserFrameCallback: HSD_SynthCallback, which starts
#	803597c0: cmplwi r12, 0			the sounds the game has asked for
#	803597c4: beq 803597d0
#	803597c8: mtlr r12
#	803597cc: blrl
#
# So a sound the callback starts misses the block just sent, and waits for the next. In an online
# game the callback is called here instead, before the voices go. The word at 803597bc is
# lwz r12, 8(r1) (build_online_boot.py): the callback still to call after, or 0, which this leaves
# in a word of the function's frame that it does not use.
#
# The callback and the DSP keep taking turns, also as a game starts and ends: a fade is a step per
# sample that the callback sets for one block, and a block without a callback before it would run
# the step on, past silence (a pop). So the choice changes over one block:
#
#	before a game     voices, callback
#	its first block   voices
#	in the game       callback, voices
#	the block after   callback, voices, callback
#	then              voices, callback
#
# before: as the last block's scene was (the word below); after: as this one's is. So what the
# callback sees of the voices, and the block its changes play in, are what they always were: only
# the sounds asked for between the two places gain a block.
#
# Offline and in the menus nothing changes: the callback is called where Melee calls it.
#
# An online game: as rollback.c has it, 0x80479D30 (the mode) 8 and 0x80479D33 (the scene) 2.
#
# Gecko C2 at 0x80359750, in the sound's interrupt: r0, r3-r12, ctr and lr are free.

	lis	r11, 0x8048
	lwz	r0, -0x62D0(r11)		# 0x80479D30
	rlwinm	r0, r0, 8, 16, 31		# the scene, then the mode
	xori	r0, r0, 0x0208			# 0 in an online game
	bl	1f
	.long	1				# r0 at the last block
1:	mflr	r11
	lwz	r10, 0(r11)
	stw	r0, 0(r11)
	lwz	r12, -0x4158(r13)		# __AXUserFrameCallback
	cmplwi	r0, 0
	li	r0, 0
	beq	2f
	mr	r0, r12
2:	stw	r0, 8(r1)
	cmplwi	r10, 0
	bne	3f
	cmplwi	r12, 0
	beq	3f
	mtctr	r12
	bctrl
3:	mr	r3, r30				# the replaced instruction
