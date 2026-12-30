#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../driver/net80211/crypto.h"

static int fails;

static int hex(const char *s, uint8_t *o)
{
	int n = 0, v;
	while (*s) {
		if (*s == ' ') { s++; continue; }
		sscanf(s, "%2x", &v);
		o[n++] = v;
		s += 2;
	}
	return n;
}

static void check(const char *name, const uint8_t *got, const char *want)
{
	uint8_t w[256];
	int n = hex(want, w), ok = !memcmp(got, w, n);
	printf("%s %s\n", ok ? "ok  " : "FAIL", name);
	fails += !ok;
}

int main(void)
{
	uint8_t a[256], b[256], c[256], out[256], mic[8];
	struct aes_key k;
	int n;

	pbkdf2_sha1("password", (const uint8_t *)"IEEE", 4, out);
	check("pbkdf2 802.11 vector 1", out, "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e");
	pbkdf2_sha1("ThisIsAPassword", (const uint8_t *)"ThisIsASSID", 11, out);
	check("pbkdf2 802.11 vector 2", out, "0dc0d6eb90555ed6419756b9a15ec3e3209b63df707dd508d14581f8982721af");

	memset(a, 0x0b, 20);
	prf_sha1(a, 20, "prefix", (const uint8_t *)"Hi There", 8, out, 64);
	check("prf 802.11 vector", out, "bcd4c650b30b9684951829e0d75f9d54b862175ed9f00606e17d8da35402ffee75df78c3d31e0f889f012120c0862beb67753e7439ae242edb8373698356cf5a");

	hex("000102030405060708090a0b0c0d0e0f", a);
	hex("00112233445566778899aabbccddeeff", b);
	aes_setkey(&k, a);
	aes_encrypt(&k, b, out);
	check("aes fips197 encrypt", out, "69c4e0d86a7b0430d8cdb78070b4c55a");
	aes_decrypt(&k, out, c);
	check("aes fips197 decrypt", c, "00112233445566778899aabbccddeeff");

	n = hex("1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5", b);
	if (aes_unwrap(a, b, n, out)) { printf("FAIL unwrap\n"); fails++; }
	check("aes key unwrap rfc3394", out, "00112233445566778899aabbccddeeff");
	b[3] ^= 1;
	n = aes_unwrap(a, b, n, out);
	printf("%s unwrap rejects damage\n", n ? "ok  " : "FAIL"); fails += !n;

	hex("c97c1f67ce371185514a8a19f2bdd52f", a);
	n = hex("0848c32c0fd2e128a57c5030f1844408abaea5b8fcba8033", b);
	hex("f8ba1a55d02f85ae967bb62fb6cda8eb7e78a050", c);
	aes_setkey(&k, a);
	ccmp_encrypt(&k, b, n, 0xb5039776e70cULL, c, 20, mic);
	check("ccmp 802.11 vector data", c, "f3d0a2fe9a3dbf2342a643e43246e80c3c04d019");
	check("ccmp 802.11 vector mic", mic, "7845ce0b16f97623");
	n = ccmp_decrypt(&k, b, n, 0xb5039776e70cULL, c, 20, mic);
	printf("%s ccmp decrypt\n", n ? "FAIL" : "ok  "); fails += !!n;
	check("ccmp plaintext", c, "f8ba1a55d02f85ae967bb62fb6cda8eb7e78a050");
	return !!fails;
}
