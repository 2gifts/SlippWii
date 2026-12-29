# SlippWii rollback: icons parked out of sight are not drawn.
#
# fn_802F9548 draws the 16 small icons of a target test (melee/if/ifstock.c). Every match has them,
# and those not in use sit at a depth of 10000, out of the picture, and are drawn there, three times
# a frame each: 0.16 ms. One that is parked is left out, in an online game (offline stays Melee's own).
#
# Gecko C2 at 0x802F9548 (mflr r0): r3 the icon's object; r0 and r5-r12 are free.

	lis	r12, 0x8048
	lbz	r11, -0x62D0(r12)	# 0x80479D30: the scene, major
	cmpwi	r11, 8
	bne	9f
	lbz	r11, -0x62CD(r12)	# minor: an online game
	cmpwi	r11, 2
	bne	9f
	lwz	r12, 0x28(r3)		# its joint: translate.z
	lwz	r12, 0x40(r12)
	lis	r11, 0x461C
	ori	r11, r11, 0x4000	# 10000.0
	cmpw	r12, r11
	beqlr
9:	mflr	r0			# the replaced instruction
