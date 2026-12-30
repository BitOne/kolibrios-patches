OUTPUT_FORMAT(elf32-i386)
ENTRY(start)
SECTIONS
{
	. = 0;
	.text : { KEEP(*(.header)) *(.text .text.*) *(.rodata .rodata.*) *(.data .data.*) }
	. = ALIGN(16);
	image_end = .;
	.bss : { *(.bss .bss.*) *(COMMON) }
	. = ALIGN(16);
	. += 16384;
	stack_top = .;
	/DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
