/* int kcall(void *fn, struct kregs *r, int nargs, const unsigned *args)
   Calls a kernel function that takes its arguments in registers, on the stack, or both. */
	.text
	.globl _kcall
_kcall:
	pushl %ebp
	pushl %ebx
	pushl %esi
	pushl %edi
	cld
	movl 28(%esp), %ecx
	movl 32(%esp), %edx
	movl 20(%esp), %eax
	movl 24(%esp), %esi
	pushl %esi
	testl %ecx, %ecx
	jz 2f
1:	pushl -4(%edx,%ecx,4)
	decl %ecx
	jnz 1b
2:	pushl $3f
	pushl %eax
	movl 0(%esi), %eax
	movl 4(%esi), %ebx
	movl 8(%esi), %ecx
	movl 12(%esi), %edx
	movl 20(%esi), %edi
	movl 16(%esi), %esi
	ret
3:	cld
	pushl %eax
	movl 4(%esp), %eax
	popl (%eax)
	movl %ebx, 4(%eax)
	movl %ecx, 8(%eax)
	movl %edx, 12(%eax)
	movl %esi, 16(%eax)
	movl %edi, 20(%eax)
	movl (%eax), %eax
	popl %edi
	popl %edi
	popl %esi
	popl %ebx
	popl %ebp
	ret

/* void keth_input(void *fn, void *buffer)
   EthInput takes the buffer from the top of the stack and returns to the address below it. */
	.globl _keth_input
_keth_input:
	pushl %ebx
	pushl %esi
	pushl %edi
	pushl %ebp
	cld
	movl 20(%esp), %eax
	movl 24(%esp), %edx
	pushl $5f
	pushl %edx
	jmp *%eax
5:	cld
	popl %ebp
	popl %edi
	popl %esi
	popl %ebx
	ret

/* Called by the network stack with the buffer on the stack, which we remove.
   The stack tests the zero flag, not eax, to see if the packet was accepted. */
	.globl _transmit_entry
_transmit_entry:
	cld
	pushl 4(%esp)
	call _net_transmit
	addl $4, %esp
	testl %eax, %eax
	ret $4

/* First code of the driver thread: move to a larger stack. */
	.globl _thread_entry
_thread_entry:
	movl $_thread_stack_top, %esp
	call _thread_main
4:	hlt
	jmp 4b

	.bss
	.balign 16
	.globl _thread_stack
_thread_stack:
	.space 32768
	.globl _thread_stack_top
_thread_stack_top:
	.space 16
