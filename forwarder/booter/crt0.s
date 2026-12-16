# The booter's entry: a stack of its own, then booter_main (booter.c). The forwarder jumps
# here with interrupts already off.
# After the app booter's crt0.s by Segher Boessenkool (GPLv2).

	.section .text.start,"ax"
	.globl _start
_start:
	lis	1,_stack_top@ha
	addi	1,1,_stack_top@l
	li	0,0
	stwu	0,-64(1)
	b	booter_main
