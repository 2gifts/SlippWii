# SlippWii: offline, the controller is read once a game loop, as Slippi Nintendont's polling
# drift fix does (Lag Reduction: PDF, slippi-ssbm-asm External/Lag Reduction/Polling Drift).
#
# Every mode runs Slippi's online codes, and their polling drift fix ("Polling Drift Fix + VB"
# [tauKhan]) reads the controller at every retrace, from HSD's post-retrace callback. Online play
# needs that. Offline it can make a match a frame faster than a console: a scene that starts with
# no frame waiting for the screen shows each frame at the next retrace, and goes on so until a
# frame takes longer than a refresh. PDF's read is in the loop instead, which then waits only for
# a free frame buffer: each frame is shown two retraces after its read, in every match.
# (In Dolphin, tools/offline_timing: 16.7 ms from the read to the retrace in most matches without
# this, 33.4 in all with PDF. xfb_wait.s stops only the frame that code leaves out on purpose.)
#
# So, by the mode (0x80479D30: its first byte the mode, 8 Slippi's online one; its last the scene,
# 2 a game):
#
#   offline        the callback is taken out, and the pads are read here
#   online menus   the callback is put back if it is out
#   an online game nothing: the rollback engine may have the callback out itself, to read the pads
#                  before the retrace (rollback.c, poll_early_on), and a second read would be wrong
#
# Melee puts the callback in itself when the polling rate changes (the first loop after the game
# starts): the next loop here takes it out.
#
# Gecko C2 at 0x801A4DA0 (stw r0, 0(r28)) in the game loop, gm_801A4D34, before it looks for pads
# to play: r3-r12, r0 and lr are free.

	.set	PAD_RENEW, 0x800195FC		# fn_800195FC: reads the pads into Melee's queue

	stw	r0, 0(r28)			# the replaced instruction
	lis	r3, 0x8048
	lwz	r3, -0x62D0(r3)			# 0x80479D30
	lis	r11, 0x804C
	lwz	r4, 0x1F5C(r11)			# HSD_VIData.post_cb
	lis	r12, PAD_RENEW@h
	ori	r12, r12, PAD_RENEW@l
	srwi	r0, r3, 24
	cmpwi	r0, 8
	beq	online

	cmpw	r4, r12
	bne	1f				# (out already)
	li	r0, 0
	stw	r0, 0x1F5C(r11)
1:	mtctr	r12
	bctrl
	b	done

online:
	clrlwi	r0, r3, 24
	cmpwi	r0, 2
	beq	done
	cmpwi	r4, 0
	bne	done
	stw	r12, 0x1F5C(r11)
done:
