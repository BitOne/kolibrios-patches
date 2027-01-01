#include "crypto.h"

void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
size_t strlen(const char *s);

struct sha1 { uint32_t h[5]; uint32_t len; uint8_t buf[64]; };

static uint32_t rol(uint32_t v, int n) { return v << n | v >> (32 - n); }
static uint32_t ror(uint32_t v, int n) { return v >> n | v << (32 - n); }
static uint16_t ror16(uint16_t v, int n) { return (uint16_t)(v >> n | v << (16 - n)); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0]; }
static void put_be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void put_le32(uint8_t *p, uint32_t v) { p[3] = v >> 24; p[2] = v >> 16; p[1] = v >> 8; p[0] = v; }

/** Compare two buffers in constant time, returns nonzero when they differ. */
int ct_differs(const uint8_t *a, const uint8_t *b, size_t n)
{
	uint8_t d = 0;
	while (n--)
		d |= *a++ ^ *b++;
	return d;
}

static void sha1_block(uint32_t h[5], const uint8_t *p)
{
	uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f, k, t;
	int i;

	for (i = 0; i < 16; i++)
		w[i] = be32(p + 4 * i);
	for (; i < 80; i++)
		w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
	for (i = 0; i < 80; i++) {
		if (i < 20)
			f = (b & c) | (~b & d), k = 0x5a827999;
		else if (i < 40)
			f = b ^ c ^ d, k = 0x6ed9eba1;
		else if (i < 60)
			f = (b & c) | (b & d) | (c & d), k = 0x8f1bbcdc;
		else
			f = b ^ c ^ d, k = 0xca62c1d6;
		t = rol(a, 5) + f + e + k + w[i];
		e = d; d = c; c = rol(b, 30); b = a; a = t;
	}
	h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

static void sha1_init(struct sha1 *s)
{
	s->h[0] = 0x67452301; s->h[1] = 0xefcdab89; s->h[2] = 0x98badcfe;
	s->h[3] = 0x10325476; s->h[4] = 0xc3d2e1f0; s->len = 0;
}

static void sha1_update(struct sha1 *s, const uint8_t *p, size_t n)
{
	while (n) {
		size_t o = s->len & 63, c = 64 - o < n ? 64 - o : n;
		memcpy(s->buf + o, p, c);
		s->len += c; p += c; n -= c;
		if (!(s->len & 63))
			sha1_block(s->h, s->buf);
	}
}

static void sha1_final(struct sha1 *s, uint8_t out[20])
{
	uint32_t len = s->len;
	uint8_t z = 0x80, l[8] = { 0 };
	int i;

	sha1_update(s, &z, 1);
	z = 0;
	while ((s->len & 63) != 56)
		sha1_update(s, &z, 1);
	put_be32(l, len >> 29);
	put_be32(l + 4, len << 3);
	sha1_update(s, l, 8);
	for (i = 0; i < 5; i++)
		put_be32(out + 4 * i, s->h[i]);
}

static void hmac_init(struct sha1 *in, struct sha1 *out, const uint8_t *key, size_t klen)
{
	uint8_t k[64] = { 0 }, p[64];
	int i;

	if (klen > 64) {
		sha1_init(in);
		sha1_update(in, key, klen);
		sha1_final(in, k);
	} else {
		memcpy(k, key, klen);
	}
	for (i = 0; i < 64; i++)
		p[i] = k[i] ^ 0x36;
	sha1_init(in);
	sha1_update(in, p, 64);
	for (i = 0; i < 64; i++)
		p[i] = k[i] ^ 0x5c;
	sha1_init(out);
	sha1_update(out, p, 64);
}

static void hmac_done(struct sha1 *in, struct sha1 *out, uint8_t mac[20])
{
	sha1_final(in, mac);
	sha1_update(out, mac, 20);
	sha1_final(out, mac);
}

void hmac_sha1(const uint8_t *key, size_t klen, const uint8_t *msg, size_t mlen, uint8_t out[20])
{
	struct sha1 i, o;

	hmac_init(&i, &o, key, klen);
	sha1_update(&i, msg, mlen);
	hmac_done(&i, &o, out);
}

/** Derive the WPA2 pairwise master key from the passphrase and the SSID. */
void pbkdf2_sha1(const char *pass, const uint8_t *ssid, size_t ssid_len, uint8_t pmk[32])
{
	struct sha1 bi, bo, i, o;
	uint8_t u[20], t[20], n[4] = { 0, 0, 0, 0 };
	int block, r, j;

	hmac_init(&bi, &bo, (const uint8_t *)pass, strlen(pass));
	for (block = 1; block <= 2; block++) {
		n[3] = block;
		i = bi; o = bo;
		sha1_update(&i, ssid, ssid_len);
		sha1_update(&i, n, 4);
		hmac_done(&i, &o, u);
		memcpy(t, u, 20);
		for (r = 1; r < 4096; r++) {
			i = bi; o = bo;
			sha1_update(&i, u, 20);
			hmac_done(&i, &o, u);
			for (j = 0; j < 20; j++)
				t[j] ^= u[j];
		}
		memcpy(pmk + 20 * (block - 1), t, block == 1 ? 20 : 12);
	}
}

/** The 802.11 PRF function (IEEE 802.11 section 12.7.1.2). */
void prf_sha1(const uint8_t *key, size_t klen, const char *label,
	      const uint8_t *data, size_t dlen, uint8_t *out, size_t olen)
{
	struct sha1 bi, bo, i, o;
	uint8_t mac[20], c = 0;

	hmac_init(&bi, &bo, key, klen);
	while (olen) {
		size_t n = olen < 20 ? olen : 20;
		i = bi; o = bo;
		sha1_update(&i, (const uint8_t *)label, strlen(label) + 1);
		sha1_update(&i, data, dlen);
		sha1_update(&i, &c, 1);
		hmac_done(&i, &o, mac);
		memcpy(out, mac, n);
		out += n; olen -= n; c++;
	}
}

static uint8_t sbox[256], inv_sbox[256];
static uint32_t te0[256], te1[256], te2[256], te3[256];
static int tables_ready;

static uint8_t xtime(uint8_t v) { return (uint8_t)(v << 1 ^ (v >> 7) * 0x1b); }

static uint8_t gmul(uint8_t a, uint8_t b)
{
	uint8_t r = 0;
	for (; b; b >>= 1, a = xtime(a))
		if (b & 1)
			r ^= a;
	return r;
}

static void build_tables(void)
{
	uint8_t p = 1, q = 1, x;
	int i;

	do {
		p = p ^ xtime(p);
		q ^= q << 1; q ^= q << 2; q ^= q << 4;
		if (q & 0x80)
			q ^= 0x09;
		x = q ^ (uint8_t)(q << 1 | q >> 7) ^ (uint8_t)(q << 2 | q >> 6) ^
		    (uint8_t)(q << 3 | q >> 5) ^ (uint8_t)(q << 4 | q >> 4);
		sbox[p] = x ^ 0x63;
	} while (p != 1);
	sbox[0] = 0x63;
	for (i = 0; i < 256; i++) {
		x = sbox[i];
		inv_sbox[x] = i;
		te0[i] = (uint32_t)xtime(x) << 24 | x << 16 | x << 8 | (uint8_t)(xtime(x) ^ x);
		te1[i] = ror(te0[i], 8);
		te2[i] = ror(te0[i], 16);
		te3[i] = ror(te0[i], 24);
	}
	tables_ready = 1;
}

static uint32_t subword(uint32_t v)
{
	return (uint32_t)sbox[v >> 24] << 24 | sbox[v >> 16 & 255] << 16 |
	       sbox[v >> 8 & 255] << 8 | sbox[v & 255];
}

void aes_setkey(struct aes_key *k, const uint8_t key[16])
{
	uint32_t t;
	uint8_t rc = 1;
	int i;

	if (!tables_ready)
		build_tables();
	for (i = 0; i < 4; i++)
		k->rk[i] = be32(key + 4 * i);
	for (; i < 44; i++) {
		t = k->rk[i - 1];
		if (!(i & 3)) {
			t = subword(rol(t, 8)) ^ (uint32_t)rc << 24;
			rc = xtime(rc);
		}
		k->rk[i] = k->rk[i - 4] ^ t;
	}
}

#define MIX(a, b, c, d, k) (te0[(a) >> 24] ^ te1[(b) >> 16 & 255] ^ te2[(c) >> 8 & 255] ^ te3[(d) & 255] ^ (k))
#define LAST(a, b, c, d, k) (((uint32_t)sbox[(a) >> 24] << 24 | sbox[(b) >> 16 & 255] << 16 | \
			      sbox[(c) >> 8 & 255] << 8 | sbox[(d) & 255]) ^ (k))

/** Encrypt one block held as four big endian words. */
static void aes_words(const struct aes_key *key, uint32_t v[4])
{
	const uint32_t *k = key->rk, *end = k + 40;
	uint32_t a = v[0] ^ k[0], b = v[1] ^ k[1], c = v[2] ^ k[2], d = v[3] ^ k[3], e, f, g, h;

	for (k += 4;; k += 8) {
		e = MIX(a, b, c, d, k[0]);
		f = MIX(b, c, d, a, k[1]);
		g = MIX(c, d, a, b, k[2]);
		h = MIX(d, a, b, c, k[3]);
		if (k + 4 == end)
			break;
		a = MIX(e, f, g, h, k[4]);
		b = MIX(f, g, h, e, k[5]);
		c = MIX(g, h, e, f, k[6]);
		d = MIX(h, e, f, g, k[7]);
	}
	v[0] = LAST(e, f, g, h, end[0]);
	v[1] = LAST(f, g, h, e, end[1]);
	v[2] = LAST(g, h, e, f, end[2]);
	v[3] = LAST(h, e, f, g, end[3]);
}

void aes_encrypt(const struct aes_key *k, const uint8_t in[16], uint8_t out[16])
{
	uint32_t v[4];
	int i;

	for (i = 0; i < 4; i++)
		v[i] = be32(in + 4 * i);
	aes_words(k, v);
	for (i = 0; i < 4; i++)
		put_be32(out + 4 * i, v[i]);
}

void aes_decrypt(const struct aes_key *k, const uint8_t in[16], uint8_t out[16])
{
	uint8_t s[16], t[16];
	int i, j, r;

	memcpy(s, in, 16);
	for (r = 10; r >= 0; r--) {
		if (r != 10) {
			for (i = 0; i < 4; i++)
				for (j = 0; j < 4; j++)
					t[4 * ((i + j) & 3) + j] = inv_sbox[s[4 * i + j]];
			memcpy(s, t, 16);
		}
		for (i = 0; i < 16; i++)
			s[i] ^= k->rk[4 * r + i / 4] >> (24 - 8 * (i & 3));
		if (r != 10 && r != 0) {
			for (i = 0; i < 16; i++)
				t[i] = gmul(s[i], 14) ^ gmul(s[(i & ~3) | ((i + 1) & 3)], 11) ^
				       gmul(s[(i & ~3) | ((i + 2) & 3)], 13) ^
				       gmul(s[(i & ~3) | ((i + 3) & 3)], 9);
			memcpy(s, t, 16);
		}
	}
	memcpy(out, s, 16);
}

/** RFC 3394 key unwrap. len is the wrapped size, out receives len - 8 bytes. */
int aes_unwrap(const uint8_t kek[16], const uint8_t *in, size_t len, uint8_t *out)
{
	struct aes_key k;
	uint8_t a[8], b[16];
	int n = (int)(len / 8) - 1, i, j;
	uint32_t t;

	if (len < 16 || len % 8)
		return -1;
	aes_setkey(&k, kek);
	memcpy(a, in, 8);
	memcpy(out, in + 8, len - 8);
	for (j = 5; j >= 0; j--)
		for (i = n; i >= 1; i--) {
			t = n * j + i;
			memcpy(b, a, 8);
			b[7] ^= t; b[6] ^= t >> 8;
			memcpy(b + 8, out + 8 * (i - 1), 8);
			aes_decrypt(&k, b, b);
			memcpy(a, b, 8);
			memcpy(out + 8 * (i - 1), b + 8, 8);
		}
	for (i = 0; i < 8; i++)
		if (a[i] != 0xa6)
			return -1;
	return 0;
}

static void ccmp_mac_start(const struct aes_key *k, const uint8_t *hdr, int hdrlen,
			   uint64_t pn, int len, uint8_t mac[16], uint8_t ctr[16])
{
	uint8_t aad[48] = { 0 };
	int qos = (hdr[0] & 0x8c) == 0x88, a4 = (hdr[1] & 3) == 3, n = a4 ? 28 : 22, i;

	(void)hdrlen;
	aad[2] = hdr[0] & 0x8f;
	aad[3] = (hdr[1] & 0xc7) | 0x40;
	memcpy(aad + 4, hdr + 4, 18);
	aad[22] = hdr[22] & 0x0f;
	if (a4)
		memcpy(aad + 24, hdr + 24, 6);
	if (qos) {
		aad[2 + n] = hdr[a4 ? 30 : 24] & 0x0f;
		aad[1] = n + 2;
	} else {
		aad[1] = n;
	}

	ctr[0] = 0x59;
	ctr[1] = qos ? hdr[a4 ? 30 : 24] & 0x0f : 0;
	memcpy(ctr + 2, hdr + 10, 6);
	for (i = 0; i < 6; i++)
		ctr[8 + i] = pn >> (40 - 8 * i);
	ctr[14] = len >> 8;
	ctr[15] = len;
	aes_encrypt(k, ctr, mac);
	for (i = 0; i < 16; i++)
		mac[i] ^= aad[i];
	aes_encrypt(k, mac, mac);
	for (i = 0; i < 16; i++)
		mac[i] ^= aad[16 + i];
	aes_encrypt(k, mac, mac);
	ctr[0] = 1;
	ctr[14] = ctr[15] = 0;
}

static void ccmp_crypt(const struct aes_key *k, uint8_t mac[16], uint8_t ctr[16],
		       uint8_t *data, int len, int enc, uint8_t mic[8])
{
	uint32_t m[4], c[4], s[4], s0[4], v;
	uint8_t last[16];
	int i;

	for (i = 0; i < 4; i++) {
		m[i] = be32(mac + 4 * i);
		c[i] = s0[i] = be32(ctr + 4 * i);
	}
	aes_words(k, s0);
	for (; len >= 16; len -= 16, data += 16) {
		c[3]++;
		s[0] = c[0]; s[1] = c[1]; s[2] = c[2]; s[3] = c[3];
		aes_words(k, s);
		for (i = 0; i < 4; i++) {
			v = be32(data + 4 * i);
			s[i] ^= v;
			put_be32(data + 4 * i, s[i]);
			m[i] ^= enc ? v : s[i];
		}
		aes_words(k, m);
	}
	if (len > 0) {
		c[3]++;
		aes_words(k, c);
		for (i = 0; i < 4; i++)
			put_be32(last + 4 * i, c[i]);
		for (i = 0; i < 16; i++) {
			v = i < len ? data[i] : 0;
			if (i < len)
				data[i] ^= last[i];
			last[i] = enc || i >= len ? v : data[i];
		}
		for (i = 0; i < 4; i++)
			m[i] ^= be32(last + 4 * i);
		aes_words(k, m);
	}
	put_be32(mic, m[0] ^ s0[0]);
	put_be32(mic + 4, m[1] ^ s0[1]);
}

int ccmp_encrypt(const struct aes_key *k, const uint8_t *hdr, int hdrlen,
		 uint64_t pn, uint8_t *data, int len, uint8_t mic[8])
{
	uint8_t mac[16], ctr[16];

	ccmp_mac_start(k, hdr, hdrlen, pn, len, mac, ctr);
	ccmp_crypt(k, mac, ctr, data, len, 1, mic);
	return 0;
}

/** Decrypt in place, returns -1 when the MIC does not match. */
int ccmp_decrypt(const struct aes_key *k, const uint8_t *hdr, int hdrlen,
		 uint64_t pn, uint8_t *data, int len, const uint8_t mic[8])
{
	uint8_t mac[16], ctr[16], m[8];

	ccmp_mac_start(k, hdr, hdrlen, pn, len, mac, ctr);
	ccmp_crypt(k, mac, ctr, data, len, 0, m);
	return ct_differs(m, mic, 8) ? -1 : 0;
}

static uint16_t tkip_s(uint16_t v)
{
	uint8_t l = sbox[v & 255], h = sbox[v >> 8];
	uint16_t a = (uint16_t)(xtime(l) << 8 | (uint8_t)(xtime(l) ^ l));
	uint16_t b = (uint16_t)(xtime(h) << 8 | (uint8_t)(xtime(h) ^ h));

	return a ^ (uint16_t)(b << 8 | b >> 8);
}

static uint32_t crc32(const uint8_t *p, int n)
{
	uint32_t c = ~0u;
	int i;

	while (n--)
		for (c ^= *p++, i = 0; i < 8; i++)
			c = c >> 1 ^ (c & 1 ? 0xedb88320 : 0);
	return ~c;
}

/** Decrypt a TKIP MPDU body in place and check its ICV (last 4 bytes of len). */
int tkip_decrypt(const uint8_t tk[16], const uint8_t ta[6], uint32_t iv32, uint16_t iv16,
		 const uint8_t wepiv[3], uint8_t *data, int len)
{
	uint16_t p[6], t[8];
	uint8_t rc4key[16], s[256], x, y, tmp;
	int i, j;

	if (!tables_ready)
		build_tables();
	for (i = 0; i < 8; i++)
		t[i] = tk[2 * i] | tk[2 * i + 1] << 8;
	p[0] = iv32; p[1] = iv32 >> 16;
	for (i = 0; i < 3; i++)
		p[2 + i] = ta[2 * i] | ta[2 * i + 1] << 8;
	for (i = 0; i < 8; i++) {
		j = i & 1;
		p[0] += tkip_s(p[4] ^ t[0 + j]);
		p[1] += tkip_s(p[0] ^ t[2 + j]);
		p[2] += tkip_s(p[1] ^ t[4 + j]);
		p[3] += tkip_s(p[2] ^ t[6 + j]);
		p[4] += tkip_s(p[3] ^ t[0 + j]) + i;
	}
	p[5] = p[4] + iv16;
	p[0] += tkip_s(p[5] ^ t[0]);
	p[1] += tkip_s(p[0] ^ t[1]);
	p[2] += tkip_s(p[1] ^ t[2]);
	p[3] += tkip_s(p[2] ^ t[3]);
	p[4] += tkip_s(p[3] ^ t[4]);
	p[5] += tkip_s(p[4] ^ t[5]);
	p[0] += ror16(p[5] ^ t[6], 1);
	p[1] += ror16(p[0] ^ t[7], 1);
	p[2] += ror16(p[1], 1);
	p[3] += ror16(p[2], 1);
	p[4] += ror16(p[3], 1);
	p[5] += ror16(p[4], 1);
	memcpy(rc4key, wepiv, 3);
	rc4key[3] = (p[5] ^ t[0]) >> 1;
	for (i = 0; i < 6; i++) {
		rc4key[4 + 2 * i] = p[i];
		rc4key[5 + 2 * i] = p[i] >> 8;
	}
	for (i = 0; i < 256; i++)
		s[i] = i;
	for (i = j = 0; i < 256; i++) {
		j = (j + s[i] + rc4key[i & 15]) & 255;
		tmp = s[i]; s[i] = s[j]; s[j] = tmp;
	}
	for (i = x = y = 0; i < len; i++) {
		x++;
		y += s[x];
		tmp = s[x]; s[x] = s[y]; s[y] = tmp;
		data[i] ^= s[(uint8_t)(s[x] + s[y])];
	}
	return len >= 4 && crc32(data, len - 4) == le32(data + len - 4) ? 0 : -1;
}

/** Michael message integrity code used by TKIP. */
void michael(const uint8_t key[8], const uint8_t *da, const uint8_t *sa,
	     uint8_t prio, const uint8_t *data, int len, uint8_t mic[8])
{
	uint32_t l = le32(key), r = le32(key + 4);
	uint8_t b[4], h[16] = { 0 };
	int total = 16 + ((len + 5 + 3) & ~3), i;

	memcpy(h, da, 6);
	memcpy(h + 6, sa, 6);
	h[12] = prio;
	for (i = 0; i < total; i++) {
		int o = i - 16;
		b[i & 3] = i < 16 ? h[i] : o < len ? data[o] : o == len ? 0x5a : 0;
		if ((i & 3) == 3) {
			l ^= le32(b);
			r ^= rol(l, 17); l += r;
			r ^= (l & 0xff00ff00) >> 8 | (l & 0x00ff00ff) << 8; l += r;
			r ^= rol(l, 3); l += r;
			r ^= ror(l, 2); l += r;
		}
	}
	put_le32(mic, l);
	put_le32(mic + 4, r);
}
