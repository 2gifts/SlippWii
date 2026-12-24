/* The booter runs from MEM2, clear of the .dol at 0x92000000 (up to 16 MB) and of its
   argv at 0x93200000 (forwarder/source/main.c). It has no data or BSS of its own: the
   Makefile checks that only .text and .rodata reach booter.bin.
   SlippWii restarts itself with the same booter: Nintendont/loader/source/restart.c. */
OUTPUT_FORMAT("elf32-powerpc")
OUTPUT_ARCH(powerpc:common)
ENTRY(_start)

SECTIONS {
	. = 0x93000000;
	.text : { *(.text.start) *(.text .text.*) }
	.rodata : { *(.rodata .rodata.*) }
	/DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.gnu.attributes) }

	. = ALIGN(0x40);
	. += 0x4000;
	_stack_top = .;
}
