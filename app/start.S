	.section .header, "ax"
	.ascii "MENUET01"
	.long 1, start, image_end, stack_top, stack_top, params, 0
	.text
	.globl start
start:
	cld
	call main
	movl $-1, %eax
	int $0x40
	.bss
	.globl params
params:
	.space 256
