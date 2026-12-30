#include "kos.h"

/** Read the processor clock. */
static uint64_t rdtsc(void)
{
	uint32_t lo, hi;

	__asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
	return (uint64_t)hi << 32 | lo;
}

/** Run without stopping and report on the debug board how long programs are kept waiting. */
void main(void)
{
	uint64_t t = rdtsc(), n, start, lost, longest;
	uint32_t ms;
	char msg[128], *o;
	int round;

	sys(5, 100, 0, 0, 0, 0);
	ms = (uint32_t)(rdtsc() - t) / 1000;
	for (round = 1; round <= 12; round++) {
		start = t = rdtsc();
		lost = longest = 0;
		while (t - start < (uint64_t)ms * 3000) {
			n = rdtsc();
			if (n - t > ms / 10)
				lost += n - t;
			if (n - t > longest)
				longest = n - t;
			t = n;
		}
		o = num(put(msg, "LAGTEST: round "), round);
		o = num(put(o, " longest "), (uint32_t)longest / ms);
		o = num(put(o, " ms, waiting "), (uint32_t)(lost >> 10) / (ms * 30 >> 10));
		put(o, " percent end\n");
		board(msg);
	}
}
