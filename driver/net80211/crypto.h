#ifndef WL_CRYPTO_H
#define WL_CRYPTO_H
#include <stdint.h>
#include <stddef.h>

struct aes_key { uint32_t rk[44]; };

void hmac_sha1(const uint8_t *key, size_t klen, const uint8_t *msg, size_t mlen, uint8_t out[20]);
void pbkdf2_sha1(const char *pass, const uint8_t *ssid, size_t ssid_len, uint8_t pmk[32]);
void prf_sha1(const uint8_t *key, size_t klen, const char *label,
	      const uint8_t *data, size_t dlen, uint8_t *out, size_t olen);
void aes_setkey(struct aes_key *k, const uint8_t key[16]);
void aes_encrypt(const struct aes_key *k, const uint8_t in[16], uint8_t out[16]);
void aes_decrypt(const struct aes_key *k, const uint8_t in[16], uint8_t out[16]);
int aes_unwrap(const uint8_t kek[16], const uint8_t *in, size_t len, uint8_t *out);
int ccmp_encrypt(const struct aes_key *k, const uint8_t *hdr, int hdrlen,
		 uint64_t pn, uint8_t *data, int len, uint8_t mic[8]);
int ccmp_decrypt(const struct aes_key *k, const uint8_t *hdr, int hdrlen,
		 uint64_t pn, uint8_t *data, int len, const uint8_t mic[8]);
int tkip_decrypt(const uint8_t tk[16], const uint8_t ta[6], uint32_t iv32, uint16_t iv16,
		 const uint8_t wepiv[3], uint8_t *data, int len);
void michael(const uint8_t key[8], const uint8_t *da, const uint8_t *sa,
	     uint8_t prio, const uint8_t *data, int len, uint8_t mic[8]);
int ct_differs(const uint8_t *a, const uint8_t *b, size_t n);
#endif
