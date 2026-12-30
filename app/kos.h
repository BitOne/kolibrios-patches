#ifndef KOS_H
#define KOS_H
#include <stdint.h>
#include <stddef.h>

/** Make a KolibriOS system call. */
static inline int sys(int a, int b, int c, int d, int s, int t)
{
	__asm__ volatile("int $0x40" : "+a"(a), "+b"(b) : "c"(c), "d"(d), "S"(s), "D"(t) : "memory", "cc");
	return a;
}

struct ioctl { int handle; uint32_t code; void *in; uint32_t in_size; void *out; uint32_t out_size; };

/** Send a request to a driver. */
static inline int ioctl(int handle, uint32_t code, void *in, uint32_t in_size, void *out, uint32_t out_size)
{
	struct ioctl io = { handle, code, in, in_size, out, out_size };

	return sys(68, 17, (int)&io, 0, 0, 0);
}

/** Load a driver, or get the handle of a loaded one. */
static inline int driver(const char *name)
{
	return sys(68, 16, (int)name, 0, 0, 0);
}

/** Print text on the system debug board. */
static inline void board(const char *s)
{
	while (*s)
		sys(63, 1, *s++, 0, 0, 0);
}

static inline int len(const char *s)
{
	int n = 0;

	while (s[n])
		n++;
	return n;
}

/** Append text to a string. Returns the new end. */
static inline char *put(char *o, const char *s)
{
	while (*s)
		*o++ = *s++;
	*o = 0;
	return o;
}

/** Append a decimal number to a string. Returns the new end. */
static inline char *num(char *o, int v)
{
	char b[12];
	int n = 0;
	unsigned u = v < 0 ? -(unsigned)v : (unsigned)v;

	if (v < 0)
		*o++ = '-';
	do
		b[n++] = '0' + u % 10;
	while (u /= 10);
	while (n)
		*o++ = b[--n];
	*o = 0;
	return o;
}
#endif
