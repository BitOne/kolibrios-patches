#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../driver/net80211/sta.c"

static struct sta s;
static int delivered, sent, links;
static const uint8_t me[6] = { 2, 0, 0, 0, 0, 9 }, ap[6] = { 2, 0, 0, 0, 0, 1 };

static void o_tx(void *c, const uint8_t *f, int len, const struct sta_txinfo *t)
{
	unsigned x = 0;

	(void)c; (void)t;
	assert(len >= 24 && len <= STA_MAX_FRAME + 64);
	while (len--)
		x += f[len];
	sent += x != 0;
}
static void o_chan(void *c, int ch) { (void)c; assert(ch >= 1 && ch <= 13); }
static void o_bss(void *c, const uint8_t *b, int a, int as, int ss, int bi)
{ (void)c; (void)b; (void)a; (void)as; (void)ss; (void)bi; }
static void o_deliver(void *c, const uint8_t *e, int len)
{
	unsigned x = 0;

	(void)c;
	assert(len >= 14);
	while (len--)
		x += e[len];
	delivered += x != 0x7fffffff;
}
static void o_link(void *c, int up) { (void)c; links += up; }
static void o_log(void *c, const char *f, ...)
{
	char b[400];
	va_list a;

	(void)c;
	va_start(a, f);
	vsnprintf(b, sizeof(b), f, a);
	va_end(a);
}
static const struct sta_ops o = { o_tx, o_chan, o_bss, o_deliver, o_link, o_log, 0 };

static int beacon(uint8_t *f, int wpa, int group)
{
	static const uint8_t ie[] = { 0, 4, 'H', 'o', 'm', 'e', 1, 8, 0x82, 0x84, 0x8b, 0x96, 12, 18, 24, 36,
				      50, 4, 48, 72, 96, 108, 3, 1, 1, 42, 1, 0 };
	uint8_t rsn[22] = { 48, 20, 1, 0, 0, 15, 172, group, 1, 0, 0, 15, 172, 4, 1, 0, 0, 15, 172, 2, 0, 0 };
	int n = 36 + sizeof(ie);

	memset(f, 0, 36);
	f[0] = 0x80;
	memset(f + 4, 255, 6);
	memcpy(f + 10, ap, 6);
	memcpy(f + 16, ap, 6);
	f[32] = 100;
	f[34] = wpa ? 0x11 : 1;
	memcpy(f + 36, ie, sizeof(ie));
	if (wpa) {
		memcpy(f + n, rsn, 22);
		n += 22;
	}
	return n;
}

static int mgmt(uint8_t *f, int fc, const uint8_t *body, int len)
{
	memset(f, 0, 24);
	f[0] = fc;
	memcpy(f + 4, me, 6);
	memcpy(f + 10, ap, 6);
	memcpy(f + 16, ap, 6);
	memcpy(f + 24, body, len);
	return 24 + len;
}

/** Give the station an exact-size heap copy, so that any read past the end is caught. */
static void feed(const uint8_t *f, int len)
{
	uint8_t *p = malloc(len ? len : 1);

	memcpy(p, f, len);
	sta_rx(&s, p, len, -50, 1);
	free(p);
}

/** Bring a station to the wanted state with well-formed frames. */
static void bring_up(int wpa, int group, enum sta_state want)
{
	static const uint8_t auth[6] = { 0, 0, 2, 0, 0, 0 };
	static const uint8_t assoc[16] = { 1, 0, 0, 0, 1, 0xc0, 1, 8, 0x82, 0x84, 0x8b, 0x96, 12, 18, 24, 36 };
	uint8_t f[256];
	uint32_t t = 1000;

	sta_init(&s, &o, me);
	sta_config(&s, (const uint8_t *)"Home", 4, wpa ? "correct horse" : "");
	while (s.state != want && t < 60000) {
		sta_tick(&s, t += 10);
		if (s.state == STA_SCAN)
			feed(f, beacon(f, wpa, group));
		else if (s.state == STA_AUTH)
			feed(f, mgmt(f, 0xb0, auth, 6));
		else if (s.state == STA_ASSOC)
			feed(f, mgmt(f, 0x10, assoc, 16));
	}
	assert(s.state == want);
	sta_tick(&s, t + 300);
}

static int data_frame(uint8_t *f, int type, const uint8_t *body, int len, int prot, int group)
{
	static const uint8_t snap[6] = { 0xaa, 0xaa, 3, 0, 0, 0 };
	static uint16_t seq;

	memset(f, 0, 24);
	f[0] = 8;
	f[1] = 2 | (prot ? 0x40 : 0);
	memcpy(f + 4, group ? bcast : me, 6);
	memcpy(f + 10, ap, 6);
	memcpy(f + 16, ap, 6);
	f[22] = ++seq << 4;
	f[23] = seq >> 4;
	memcpy(f + 24, snap, 6);
	f[30] = type >> 8;
	f[31] = type;
	memcpy(f + 32, body, len);
	return 32 + len;
}

static void mutate(uint8_t *f, int *len, int max)
{
	int n = rand() % 6;

	while (n--)
		f[rand() % *len] = rand() % 3 ? rand() : (rand() & 1 ? 0xff : 0);
	if (rand() % 3 == 0)
		*len = rand() % (*len + 1);
	else if (rand() % 6 == 0)
		for (n = rand() % (max - *len); n--; )
			f[(*len)++] = rand();
	if (*len < 1)
		*len = 1;
}

/** Send frames over a link where `pass` of 1000 tries succeed at each speed. Returns the average speed chosen, in Mbit/s. */
static int speed_on(const int *pass, int frames)
{
	struct sta_txinfo ti;
	long sum = 0;
	int i, k, r, ok;

	for (i = 0; i < frames; i++) {
		rate_pick(&s, &ti, 1);
		for (ok = k = r = 0; k < 4; k++) {
			for (r = 0; r < ti.tries[k] && !ok; r++)
				ok = rand() % 1000 < pass[ti.rate[k]];
			if (ok)
				break;
		}
		sta_tx_done(&s, &ti, ok, ok ? k : 3, ok ? r - 1 : ti.tries[3]);
		s.now += 2;
		if (i >= frames / 2)
			sum += sta_rate_500k[s.ladder[s.rate_pos]];
	}
	return sum / (frames - frames / 2) / 2;
}

/** The speed must follow the link: the fastest one only when it delivers more. */
static void rate_test(void)
{
	static const int clean[STA_NRATES] = { 990, 990, 990, 990, 990, 990, 990, 990, 990, 980, 970, 960 };
	static const int lossy[STA_NRATES] = { 990, 990, 990, 990, 980, 980, 980, 970, 930, 650, 560, 520 };
	static const int far[STA_NRATES] = { 950, 900, 800, 600, 700, 400, 200, 50 };
	static const int dead[STA_NRATES];
	int i;

	s.cur.nrates = STA_NRATES;
	for (i = 0; i < STA_NRATES; i++)
		s.cur.rates[i] = sta_rate_500k[i];
	rate_setup(&s);
	assert(speed_on(clean, 4000) >= 46);
	i = speed_on(lossy, 4000);
	assert(i >= 20 && i <= 32);
	assert(speed_on(clean, 4000) >= 46);
	assert(speed_on(far, 4000) <= 14);
	assert(speed_on(dead, 4000) <= 2);
	assert(speed_on(clean, 4000) >= 46);
	puts("PASS speed choice: clean, lossy, far and dead links");
}

int main(int argc, char **argv)
{
	long rounds = argc > 1 ? atol(argv[1]) : 200000, i;
	uint8_t f[2400], b[2000];
	int k, n, before;

	srand(argc > 2 ? atoi(argv[2]) : 1);
	bring_up(0, 0, STA_RUN);
	assert(links == 1);
	memset(b, 7, 100);
	n = data_frame(f, 0x800, b, 100, 0, 0);
	before = delivered;
	feed(f, n);
	assert(delivered == before + 1);
	f[1] |= 8;
	feed(f, n);
	assert(delivered == before + 1);
	puts("PASS open network: join, deliver, drop repeats");
	rate_test();

	bring_up(1, 4, STA_KEYS);
	n = data_frame(f, 0x800, b, 100, 0, 0);
	before = delivered;
	feed(f, n);
	s.state = STA_RUN;
	n = data_frame(f, 0x800, b, 100, 0, 0);
	feed(f, n);
	assert(delivered == before);
	puts("PASS WPA2 network: unencrypted data is refused");

	for (k = 0; k < 6; k++) {
		bring_up(k > 1, k & 1 ? 2 : 4, k > 1 ? STA_KEYS : STA_RUN);
		if (k > 3) {
			uint8_t g[32] = { 1 };
			s.have_ptk = 1;
			aes_setkey(&s.tk, g);
			install_gtk(&s, 1, g, s.cur.group == CIPHER_TKIP ? 32 : 16, g + 20);
			s.state = STA_RUN;
		}
		for (i = 0; i < rounds / 6; i++) {
			struct sta keep;
			int kind = rand() % 6, j;

			for (j = 0; j < 200; j++)
				b[j] = rand();
			if (kind == 0)
				n = beacon(f, rand() & 1, 2 + (rand() & 2));
			else if (kind == 1)
				n = mgmt(f, (rand() % 16) << 4, b, rand() % 60 + 1);
			else if (kind == 2)
				n = data_frame(f, 0x800, b, rand() % 200, rand() & 1, rand() & 1);
			else {
				static const int infos[4] = { 0x008a, 0x13ca, 0x1382, 0x030a };
				int info = infos[rand() & 3], dl = (rand() % 12) * 8;
				memset(b, 0, 99);
				b[0] = 2; b[1] = 3; b[2] = 0; b[3] = 95 + dl; b[4] = 2;
				b[5] = info >> 8; b[6] = info;
				b[16] = 1 + i;
				b[98] = dl;
				n = data_frame(f, 0x888e, b, 99 + dl, 0, 0);
			}
			if (rand() % 8)
				mutate(f, &n, 1750);
			keep = s;
			feed(f, n);
			if (rand() % 4 == 0)
				sta_tick(&s, s.now + rand() % 50);
			if (rand() % 50 == 0)
				sta_tx_eth(&s, b, 14 + rand() % 1500);
			if (s.state != keep.state && rand() % 3)
				s = keep;
		}
	}
	printf("PASS %ld damaged frames\n", rounds);

	for (i = 0; i < rounds; i++) {
		int len = rand() % 120, idx = 0, gl = 0;
		uint8_t *p = malloc(len ? len : 1);
		const uint8_t *g, *r;

		for (k = 0; k < len; k++)
			p[k] = rand() % 4 ? rand() : 0xdd;
		if (len > 8 && rand() % 2)
			memcpy(p, "\xdd\x16\x00\x0f\xac\x01", 6);
		if (!parse_kde(p, len, &g, &gl, &idx, &r)) {
			assert(gl >= 0 && g + gl <= p + len);
			install_gtk(&s, idx, g, gl, b);
		}
		free(p);
	}
	puts("PASS damaged key data");
	return 0;
}
