#include "sta.h"
#include <string.h>

#define MAC(a) (a)[0], (a)[1], (a)[2], (a)[3], (a)[4], (a)[5]
#define MACF "%02x:%02x:%02x:%02x:%02x:%02x"
#define LOG(...) s->ops.log(s->ops.ctx, __VA_ARGS__)

enum {
	FC_ASSOC_REQ = 0x00, FC_ASSOC_RESP = 0x10, FC_PROBE_REQ = 0x40, FC_PROBE_RESP = 0x50,
	FC_BEACON = 0x80, FC_DISASSOC = 0xa0, FC_AUTH = 0xb0, FC_DEAUTH = 0xc0,
	FC_DATA = 0x08, FC_NULL = 0x48,
	FC1_TODS = 0x01, FC1_FROMDS = 0x02, FC1_MOREFRAG = 0x04, FC1_RETRY = 0x08, FC1_PROT = 0x40
};
enum {
	KI_PAIRWISE = 0x0008, KI_INSTALL = 0x0040, KI_ACK = 0x0080, KI_MIC = 0x0100,
	KI_SECURE = 0x0200, KI_ERROR = 0x0400, KI_REQUEST = 0x0800, KI_ENC = 0x1000
};
enum { EAPOL_HDR = 4, KEY_LEN = 95, SCAN_CHANS = 13, SCAN_STEPS = 13 };

const uint8_t sta_rate_500k[STA_NRATES] = { 2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108 };
static const uint8_t rate_order[] = { 0, 1, 2, 3, 6, 7, 8, 9, 10, 11 };
static const uint8_t ofdm_order[] = { 4, 5, 6, 7, 8, 9, 10, 11 };
static const uint8_t scan_order[SCAN_STEPS] = { 1, 6, 11, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13 };
static const uint8_t bcast[6] = { 255, 255, 255, 255, 255, 255 };
static const uint8_t rsn_oui[3] = { 0x00, 0x0f, 0xac };
static const uint8_t llc_snap[6] = { 0xaa, 0xaa, 0x03, 0, 0, 0 };
static const uint8_t llc_tunnel[6] = { 0xaa, 0xaa, 0x03, 0, 0, 0xf8 };

static uint16_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint16_t be16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static void put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void putbe16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }

/** Mix data into the random pool. */
void sta_entropy(struct sta *s, const void *data, int len)
{
	uint8_t old[20];

	memcpy(old, s->pool, 20);
	hmac_sha1(old, 20, data, len, s->pool);
}

/** Produce len random bytes from the pool, then move the pool forward. */
static void sta_random(struct sta *s, uint8_t *out, int len)
{
	uint8_t block[20];
	int n;

	while (len > 0) {
		s->pool_ctr++;
		hmac_sha1(s->pool, 20, (uint8_t *)&s->pool_ctr, 4, block);
		n = len < 20 ? len : 20;
		memcpy(out, block, n);
		out += n;
		len -= n;
	}
	s->pool_ctr++;
	sta_entropy(s, &s->pool_ctr, 4);
}

/** Name of the current state, for the log and the status window. */
const char *sta_state_name(const struct sta *s)
{
	static const char *const n[] = { "idle", "scanning", "authenticating", "associating",
					 "checking the password", "connected" };
	return n[s->state];
}

static void set_state(struct sta *s, enum sta_state st, uint32_t delay)
{
	s->state = st;
	s->t_state = s->now;
	s->timer = s->now + delay;
	s->tries = 0;
}

static int expired(const struct sta *s, uint32_t t)
{
	return (int32_t)(s->now - t) >= 0;
}

/** Reset the station and store its address. */
void sta_init(struct sta *s, const struct sta_ops *ops, const uint8_t mac[6])
{
	memset(s, 0, sizeof(*s));
	s->ops = *ops;
	memcpy(s->mac, mac, 6);
	s->last_seq = s->last_seq_mc = 0xffff;
	sta_entropy(s, mac, 6);
}

static int hexval(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	c |= 0x20;
	return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static void forget_keys(struct sta *s)
{
	memset(s->tptk, 0, sizeof(s->tptk));
	memset(s->ptk, 0, sizeof(s->ptk));
	memset(&s->tk, 0, sizeof(s->tk));
	memset(s->gtk, 0, sizeof(s->gtk));
	memset(s->rx_pn, 0, sizeof(s->rx_pn));
	memset(s->replay, 0, sizeof(s->replay));
	memset(s->anonce, 0, sizeof(s->anonce));
	s->have_tptk = s->have_ptk = s->sent_m2 = s->have_replay = 0;
	s->tx_pn = 0;
}

static void start_scan(struct sta *s, uint32_t delay)
{
	forget_keys(s);
	s->aid = 0;
	s->scan_idx = -1;
	s->ops.set_bss(s->ops.ctx, bcast, 0, 0, 1, 100);
	set_state(s, STA_SCAN, delay);
}

/** Look at which networks are around, without joining one. */
void sta_survey(struct sta *s)
{
	start_scan(s, 0);
}

static void send_deauth(struct sta *s, int reason);

/**
 * Set the network to join and start scanning for it.
 * An empty password means an open network. 64 hex digits are used as the raw key.
 * Returns 0, or -1 when the name or password cannot be valid.
 */
int sta_config(struct sta *s, const uint8_t *ssid, int ssid_len, const char *pass)
{
	int n = strlen(pass), i, hi, lo;

	if (ssid_len < 1 || ssid_len > 32 || (n && (n < 8 || n > 64)))
		return -1;
	if (n == 64)
		for (i = 0; i < 64; i++)
			if (hexval(pass[i]) < 0)
				return -1;
	if (s->state >= STA_ASSOC)
		send_deauth(s, 3);
	if (s->link_up) {
		s->link_up = 0;
		s->ops.link(s->ops.ctx, 0);
	}
	memcpy(s->ssid, ssid, ssid_len);
	s->ssid_len = ssid_len;
	s->open = !n;
	if (n == 64) {
		for (i = 0; i < 32; i++) {
			hi = hexval(pass[2 * i]);
			lo = hexval(pass[2 * i + 1]);
			s->pmk[i] = hi << 4 | lo;
		}
	} else if (n) {
		pbkdf2_sha1(pass, ssid, ssid_len, s->pmk);
	}
	for (i = 0; i < STA_MAX_BSS; i++)
		s->bss[i].fails = 0;
	s->have_cfg = 1;
	s->quiet_scans = 0;
	start_scan(s, 0);
	return 0;
}

static int bss_has_rate(const struct sta_bss *b, int rate)
{
	int i;

	for (i = 0; i < b->nrates; i++)
		if ((b->rates[i] & 0x7f) == sta_rate_500k[rate])
			return 1;
	return 0;
}

/** Build the ordered list of speeds shared with the access point. */
static void rate_setup(struct sta *s)
{
	const uint8_t *order = rate_order;
	int n = sizeof(rate_order), i;

	if (!bss_has_rate(&s->cur, 0) && !bss_has_rate(&s->cur, 1)) {
		order = ofdm_order;
		n = sizeof(ofdm_order);
	}
	s->nladder = 0;
	for (i = 0; i < n; i++)
		if (bss_has_rate(&s->cur, order[i]))
			s->ladder[s->nladder++] = order[i];
	if (!s->nladder)
		s->ladder[s->nladder++] = 0;
	s->rate_pos = 0;
	for (i = 0; i < s->nladder; i++)
		if (sta_rate_500k[s->ladder[i]] <= 48)
			s->rate_pos = i;
	for (i = 0; i < s->nladder; i++) {
		s->rate_pass[i] = i > s->rate_pos ? 0 : 1000;
		s->rate_tries[i] = s->rate_good[i] = 0;
	}
	s->rate_n = s->rate_turn = s->rate_next = 0;
	s->t_rate = s->now;
}

/**
 * Time to deliver a full frame at a speed when `pass` tries out of 1000 succeed, in microseconds.
 * A lost try costs about 600 us more than its own length: the sender waits for the answer, then for its turn.
 */
static uint32_t rate_cost(const struct sta *s, int pos, uint32_t pass)
{
	uint32_t speed = sta_rate_500k[s->ladder[pos]];
	int slow = speed == 2 || speed == 4 || speed == 11 || speed == 22;
	uint32_t air = 1536 * 16 / speed + (slow ? 600 : 75);

	return pass < 50 ? ~0u : (air * 1000 + (1000 - pass) * 600) / pass;
}

/** Find a speed worth a try: one that would beat the current speed if nothing got lost. Returns -1 if there is none. */
static int rate_sample(struct sta *s)
{
	uint32_t now = rate_cost(s, s->rate_pos, s->rate_pass[s->rate_pos]);
	int i, pos;

	for (i = 0; i < s->nladder; i++) {
		pos = s->rate_next = (s->rate_next + 1) % s->nladder;
		if (pos != s->rate_pos && rate_cost(s, pos, 1000) < now)
			return pos;
	}
	return -1;
}

/** Fill in the speeds and retry counts of the next frame. One data frame out of 16 tries another speed first. */
static void rate_pick(struct sta *s, struct sta_txinfo *ti, int data)
{
	int p = data ? s->rate_pos : 0, i, other = -1;
	static const uint8_t back[4] = { 0, 1, 3, 255 }, tries[4] = { 3, 2, 2, 4 };

	memset(ti, 0, sizeof(*ti));
	ti->data = data;
	for (i = 0; i < 4; i++) {
		ti->rate[i] = s->ladder[p > back[i] ? p - back[i] : 0];
		ti->tries[i] = tries[i];
	}
	if (data && !(++s->rate_turn & 15))
		other = rate_sample(s);
	if (other >= 0) {
		ti->rate[2] = ti->rate[1];
		ti->rate[1] = ti->rate[0];
		ti->rate[0] = s->ladder[other];
		ti->tries[0] = 1;
		ti->tries[1] = 3;
	}
	ti->protect = data && (s->cur.erp & 2) && sta_rate_500k[ti->rate[0]] != 2 &&
		      sta_rate_500k[ti->rate[0]] != 4 && sta_rate_500k[ti->rate[0]] != 11 &&
		      sta_rate_500k[ti->rate[0]] != 22;
}

/** Count the tries of a frame at one speed. */
static void rate_count(struct sta *s, int rate, int tries, int good)
{
	int i;

	for (i = 0; i < s->nladder; i++)
		if (s->ladder[i] == rate) {
			s->rate_tries[i] += tries;
			s->rate_good[i] += good;
		}
}

/** Update the share of good tries of each speed, then take the speed that delivers a frame in the shortest time. */
static void rate_choose(struct sta *s)
{
	int i, j, best = 0;

	for (i = 0; i < s->nladder; i++) {
		if (s->rate_tries[i] < 8)
			continue;
		s->rate_pass[i] = (s->rate_pass[i] + s->rate_good[i] * 1000 / s->rate_tries[i]) / 2;
		s->rate_tries[i] = s->rate_good[i] = 0;
		for (j = 0; j < i; j++)
			if (s->rate_pass[j] < s->rate_pass[i])
				s->rate_pass[j] = s->rate_pass[i];
	}
	for (i = 1; i < s->nladder; i++)
		if (rate_cost(s, i, s->rate_pass[i]) < rate_cost(s, best, s->rate_pass[best]))
			best = i;
	s->rate_pos = best;
}

/** Account for a finished frame: `series` is the speed that ended it, `retries` the lost tries at that speed. */
void sta_tx_done(struct sta *s, const struct sta_txinfo *ti, int ok, int series, int retries)
{
	int i;

	if (ok)
		s->st.tx_ok++;
	else
		s->st.tx_fail++;
	s->st.tx_retry += retries;
	for (i = 0; i < series && i < 4; i++)
		s->st.tx_retry += ti->tries[i];
	if (!ti->data || !s->nladder || series < 0 || series > 3)
		return;
	for (i = 0; i < series; i++)
		rate_count(s, ti->rate[i], ti->tries[i], 0);
	rate_count(s, ti->rate[series], retries + !!ok, !!ok);
	if (++s->rate_n < 10 || (s->now - s->t_rate < 100 && s->rate_n < 50))
		return;
	rate_choose(s);
	s->rate_n = 0;
	s->t_rate = s->now;
}

/** Write a management or data header. Returns its length. */
static int put_hdr(struct sta *s, uint8_t *f, int fc0, int fc1, const uint8_t *a1,
		   const uint8_t *a2, const uint8_t *a3)
{
	memset(f, 0, 24);
	f[0] = fc0;
	f[1] = fc1;
	memcpy(f + 4, a1, 6);
	memcpy(f + 10, a2, 6);
	memcpy(f + 16, a3, 6);
	put16(f + 22, s->seq << 4);
	s->seq = (s->seq + 1) & 0xfff;
	return 24;
}

static void send_mgmt(struct sta *s, uint8_t *f, int len)
{
	struct sta_txinfo ti;

	rate_pick(s, &ti, 0);
	s->ops.tx(s->ops.ctx, f, len, &ti);
}

static int put_rates(uint8_t *p)
{
	int i, n = 0;

	p[n++] = 1;
	p[n++] = 8;
	for (i = 0; i < 8; i++)
		p[n++] = sta_rate_500k[i] | (i < 4 ? 0x80 : 0);
	p[n++] = 50;
	p[n++] = 4;
	for (; i < STA_NRATES; i++)
		p[n++] = sta_rate_500k[i];
	return n;
}

/** Ask the access points on this channel to announce themselves. */
static void send_probe(struct sta *s, int directed, int rate)
{
	uint8_t *f = s->buf;
	int n = put_hdr(s, f, FC_PROBE_REQ, 0, bcast, s->mac, bcast), len = directed ? s->ssid_len : 0;
	struct sta_txinfo ti = { { rate, rate, rate, rate }, { 1, 0, 0, 0 }, 0, 0 };

	f[n++] = 0;
	f[n++] = len;
	memcpy(f + n, s->ssid, len);
	n += len;
	n += put_rates(f + n);
	s->ops.tx(s->ops.ctx, f, n, &ti);
}

static void send_auth(struct sta *s)
{
	uint8_t *f = s->buf;
	int n = put_hdr(s, f, FC_AUTH, 0, s->cur.bssid, s->mac, s->cur.bssid);

	put16(f + n, 0);
	put16(f + n + 2, 1);
	put16(f + n + 4, 0);
	send_mgmt(s, f, n + 6);
}

/** Security element offered to the access point: WPA2, password, CCMP. */
static int put_rsne(const struct sta *s, uint8_t *p)
{
	static const uint8_t ie[22] = { 48, 20, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4,
					1, 0, 0, 0x0f, 0xac, 2, 0, 0 };

	memcpy(p, ie, 22);
	p[7] = s->cur.group == CIPHER_TKIP ? 2 : 4;
	return 22;
}

static void send_assoc(struct sta *s)
{
	uint8_t *f = s->buf;
	int n = put_hdr(s, f, FC_ASSOC_REQ, 0, s->cur.bssid, s->mac, s->cur.bssid);
	int cap = 0x0001 | 0x0400 | (s->open ? 0 : 0x0010);

	put16(f + n, cap);
	put16(f + n + 2, 10);
	n += 4;
	f[n++] = 0;
	f[n++] = s->ssid_len;
	memcpy(f + n, s->ssid, s->ssid_len);
	n += s->ssid_len;
	n += put_rates(f + n);
	if (!s->open)
		n += put_rsne(s, f + n);
	send_mgmt(s, f, n);
}

static void send_deauth(struct sta *s, int reason)
{
	uint8_t *f = s->buf;
	int n = put_hdr(s, f, FC_DEAUTH, 0, s->cur.bssid, s->mac, s->cur.bssid);

	put16(f + n, reason);
	send_mgmt(s, f, n + 2);
}

static void send_null(struct sta *s)
{
	int n = put_hdr(s, s->buf, FC_NULL, FC1_TODS, s->cur.bssid, s->mac, s->cur.bssid);

	send_mgmt(s, s->buf, n);
}

/** Send one packet to the network, encrypted once the keys are in place. */
static void send_data(struct sta *s, const uint8_t *da, const uint8_t *sa, const uint8_t *type,
		      const uint8_t *p, int len, int prot)
{
	uint8_t *f = s->buf;
	int n = put_hdr(s, f, FC_DATA, FC1_TODS | (prot ? FC1_PROT : 0), s->cur.bssid, sa, da), h;
	int eapol = be16(type) == 0x888e;
	struct sta_txinfo ti;
	uint64_t pn = 0;

	if (prot) {
		pn = ++s->tx_pn;
		f[n] = pn;
		f[n + 1] = pn >> 8;
		f[n + 2] = 0;
		f[n + 3] = 0x20;
		f[n + 4] = pn >> 16;
		f[n + 5] = pn >> 24;
		f[n + 6] = pn >> 32;
		f[n + 7] = pn >> 40;
		n += 8;
	}
	h = n;
	memcpy(f + n, be16(type) == 0x80f3 || be16(type) == 0x8137 ? llc_tunnel : llc_snap, 6);
	memcpy(f + n + 6, type, 2);
	memcpy(f + n + 8, p, len);
	n += 8 + len;
	if (prot) {
		ccmp_encrypt(&s->tk, f, 24, pn, f + h, n - h, f + n);
		n += 8;
	}
	rate_pick(s, &ti, !eapol);
	s->t_txidle = s->now;
	s->ops.tx(s->ops.ctx, f, n, &ti);
}

/** Send an Ethernet frame coming from the operating system. Returns -1 when not connected. */
int sta_tx_eth(struct sta *s, const uint8_t *eth, int len)
{
	if (s->state != STA_RUN || len < 14 || len > 1514)
		return -1;
	send_data(s, eth, s->mac, eth + 12, eth + 14, len - 14, !s->open);
	return 0;
}

static void lost(struct sta *s, uint32_t delay)
{
	int i;

	if (s->state == STA_RUN)
		s->t_loss = s->now;
	for (i = 0; i < STA_MAX_BSS; i++)
		if (!memcmp(s->bss[i].bssid, s->cur.bssid, 6) && s->bss[i].fails < 10)
			s->bss[i].fails++;
	start_scan(s, delay);
}

static void connected(struct sta *s)
{
	int i;

	for (i = 0; i < STA_MAX_BSS; i++)
		if (!memcmp(s->bss[i].bssid, s->cur.bssid, 6))
			s->bss[i].fails = 0;
	set_state(s, STA_RUN, 0);
	s->t_rx = s->t_txidle = s->now;
	s->probing = 0;
	LOG("connected to %.*s (" MACF "), channel %d, signal %d dBm\n", s->ssid_len,
	    (const char *)s->ssid, MAC(s->cur.bssid), s->cur.chan, s->cur.rssi);
}

/** Read the security element of an access point. */
static void parse_rsne(struct sta_bss *b, const uint8_t *p, int len)
{
	int n, i, ccmp = 0, psk = 0;

	b->sec = SEC_UNSUPPORTED;
	if (len < 6 || le16(p) != 1 || memcmp(p + 2, rsn_oui, 3))
		return;
	b->group = p[5] == 4 ? CIPHER_CCMP : p[5] == 2 ? CIPHER_TKIP : CIPHER_NONE;
	p += 6;
	len -= 6;
	if (len < 2)
		return;
	n = le16(p);
	p += 2;
	len -= 2;
	if (n > 16 || len < 4 * n)
		return;
	for (i = 0; i < n; i++)
		ccmp |= !memcmp(p + 4 * i, rsn_oui, 3) && p[4 * i + 3] == 4;
	p += 4 * n;
	len -= 4 * n;
	if (len < 2)
		return;
	n = le16(p);
	p += 2;
	len -= 2;
	if (n > 16 || len < 4 * n)
		return;
	for (i = 0; i < n; i++)
		psk |= !memcmp(p + 4 * i, rsn_oui, 3) && p[4 * i + 3] == 2;
	p += 4 * n;
	len -= 4 * n;
	if (len >= 2 && (le16(p) & 0x40))
		return;
	if (ccmp && psk && b->group != CIPHER_NONE)
		b->sec = SEC_WPA2;
}

/** Read a beacon or probe response into b. Returns 0 when it is usable. */
static int parse_beacon(struct sta_bss *b, const uint8_t *f, int len, int rssi, int chan)
{
	const uint8_t *p = f + 36, *end = f + len;
	int n;

	if (len < 36)
		return -1;
	memset(b, 0, sizeof(*b));
	memcpy(b->bssid, f + 16, 6);
	b->beacon_int = le16(f + 32);
	b->capab = le16(f + 34);
	b->rssi = rssi;
	b->chan = chan;
	b->sec = b->capab & 0x10 ? SEC_UNSUPPORTED : SEC_OPEN;
	if (!(b->capab & 1))
		return -1;
	while (end - p >= 2 && end - p - 2 >= p[1]) {
		n = p[1];
		switch (p[0]) {
		case 0:
			if (n > 32)
				return -1;
			memcpy(b->ssid, p + 2, n);
			b->ssid_len = n;
			break;
		case 1:
		case 50:
			if (n > (int)sizeof(b->rates) - b->nrates)
				n = sizeof(b->rates) - b->nrates;
			memcpy(b->rates + b->nrates, p + 2, n);
			b->nrates += n;
			break;
		case 3:
			if (n == 1 && p[2] >= 1 && p[2] <= 14)
				b->chan = p[2];
			break;
		case 42:
			if (n >= 1)
				b->erp = p[2];
			break;
		case 48:
			if (n + 2 <= (int)sizeof(b->rsne)) {
				memcpy(b->rsne, p, n + 2);
				b->rsne_len = n + 2;
				parse_rsne(b, p + 2, n);
			}
			break;
		}
		p += 2 + p[1];
	}
	return 0;
}

/** Remember an access point, replacing the oldest entry when the table is full. */
static void store_bss(struct sta *s, struct sta_bss *b)
{
	struct sta_bss *slot = &s->bss[0], *e;
	int i;

	if (!b->beacon_int)
		b->beacon_int = 100;
	b->seen = s->now;
	for (i = 0; i < STA_MAX_BSS; i++) {
		e = &s->bss[i];
		if (e->beacon_int && !memcmp(e->bssid, b->bssid, 6)) {
			b->fails = e->fails;
			if ((!b->ssid_len || !b->ssid[0]) && e->ssid_len) {
				memcpy(b->ssid, e->ssid, 32);
				b->ssid_len = e->ssid_len;
			}
			slot = e;
			break;
		}
		if (slot->beacon_int && (!e->beacon_int || (int32_t)(e->seen - slot->seen) < 0))
			slot = e;
	}
	*slot = *b;
}

static int fresh(const struct sta *s, const struct sta_bss *b)
{
	return b->beacon_int && s->now - b->seen < 15000;
}

/** Choose the best access point of the wanted network and start joining it. */
static void scan_done(struct sta *s)
{
	struct sta_bss *best = 0, *b;
	int i, total = 0, wrong = 0, score, top = -10000;

	if (!s->have_cfg) {
		start_scan(s, 3000);
		return;
	}
	for (i = 0; i < STA_MAX_BSS; i++) {
		b = &s->bss[i];
		if (!fresh(s, b))
			continue;
		total++;
		if (b->ssid_len != s->ssid_len || memcmp(b->ssid, s->ssid, s->ssid_len))
			continue;
		if (b->sec != (s->open ? SEC_OPEN : SEC_WPA2)) {
			wrong++;
			continue;
		}
		score = b->rssi - 15 * b->fails;
		if (score > top) {
			top = score;
			best = b;
		}
	}
	if (!best) {
		if (s->quiet_scans++ % 8 == 0) {
			if (wrong)
				LOG("%.*s is in range but its security does not match: this driver "
				    "needs WPA2 with a password, or an open network with no password\n",
				    s->ssid_len, (const char *)s->ssid);
			else
				LOG("%.*s not found, %d networks in range\n", s->ssid_len,
				    (const char *)s->ssid, total);
		}
		start_scan(s, 2000);
		return;
	}
	s->quiet_scans = 0;
	s->cur = *best;
	forget_keys(s);
	rate_setup(s);
	s->last_seq = s->last_seq_mc = 0xffff;
	s->ops.set_channel(s->ops.ctx, s->cur.chan);
	s->ops.set_bss(s->ops.ctx, s->cur.bssid, 0, 0, !!(s->cur.capab & 0x400), s->cur.beacon_int);
	LOG("joining " MACF ", channel %d, signal %d dBm\n", MAC(s->cur.bssid), s->cur.chan,
	    s->cur.rssi);
	set_state(s, STA_AUTH, 0);
}

static void scan_step(struct sta *s)
{
	int chan;

	if (s->scan_idx >= 0 && s->scan_sent < 2 && (scan_order[s->scan_idx] <= 11 || s->heard)) {
		send_probe(s, 1, s->scan_sent ? 4 : 0);
		send_probe(s, 0, s->scan_sent ? 4 : 0);
		s->scan_sent++;
		s->timer = s->now + 40;
		return;
	}
	if (++s->scan_idx >= SCAN_STEPS) {
		scan_done(s);
		return;
	}
	chan = scan_order[s->scan_idx];
	s->scan_sent = 0;
	s->heard = 0;
	s->ops.set_channel(s->ops.ctx, chan);
	s->timer = s->now + (chan <= 11 ? 10 : 120);
}

/**
 * Advance timers. The network stack is told that the link is up a moment after the key
 * exchange, because an access point drops packets that arrive before it has installed the keys.
 * Call at least every few tens of milliseconds. */
void sta_tick(struct sta *s, uint32_t now_ms)
{
	s->now = now_ms;
	if (s->link_up && s->state != STA_RUN && s->now - s->t_loss > 10000) {
		s->link_up = 0;
		LOG("connection lost\n");
		s->ops.link(s->ops.ctx, 0);
	}
	if (s->state == STA_IDLE || (s->state != STA_RUN && !expired(s, s->timer)))
		return;
	switch (s->state) {
	case STA_SCAN:
		scan_step(s);
		break;
	case STA_AUTH:
	case STA_ASSOC:
		if (s->tries++ >= 5) {
			LOG("no answer from " MACF "\n", MAC(s->cur.bssid));
			lost(s, 500);
			break;
		}
		s->timer = s->now + 250;
		if (s->state == STA_AUTH)
			send_auth(s);
		else
			send_assoc(s);
		break;
	case STA_KEYS:
		LOG(s->sent_m2 ? "the access point did not accept the password\n"
			       : "the access point did not start the key exchange\n");
		send_deauth(s, 15);
		lost(s, 3000);
		break;
	case STA_RUN:
		if (!s->link_up && s->now - s->t_state > 200) {
			s->link_up = 1;
			s->ops.link(s->ops.ctx, 1);
		}
		if (s->now - s->t_rx > 8000) {
			LOG("access point out of range\n");
			lost(s, 0);
			break;
		}
		if (s->now - s->t_rx > 3000 + 1000u * s->probing) {
			s->probing++;
			send_null(s);
		}
		if (s->now - s->t_txidle > 30000) {
			s->t_txidle = s->now;
			send_null(s);
		}
		break;
	default:
		break;
	}
}

static void rx_mgmt(struct sta *s, const uint8_t *f, int len, int rssi, int chan)
{
	struct sta_bss b;
	const uint8_t *p = f + 24;
	int code;

	if (f[1] & FC1_PROT)
		return;
	if (f[0] == FC_BEACON || f[0] == FC_PROBE_RESP) {
		if (parse_beacon(&b, f, len, rssi, chan))
			return;
		s->heard = 1;
		store_bss(s, &b);
		if (s->state > STA_SCAN && !memcmp(b.bssid, s->cur.bssid, 6)) {
			s->cur.erp = b.erp;
			s->cur.rssi = (s->cur.rssi * 7 + b.rssi) / 8;
			s->t_rx = s->now;
			s->probing = 0;
		}
		return;
	}
	if (s->state < STA_AUTH || memcmp(f + 4, s->mac, 6) || memcmp(f + 10, s->cur.bssid, 6) ||
	    memcmp(f + 16, s->cur.bssid, 6)) {
		if (s->state < STA_AUTH || memcmp(f + 4, bcast, 6) || memcmp(f + 10, s->cur.bssid, 6))
			return;
	}
	switch (f[0]) {
	case FC_AUTH:
		if (s->state != STA_AUTH || len < 30 || le16(p) != 0 || le16(p + 2) != 2)
			return;
		code = le16(p + 4);
		if (code) {
			LOG("access point refused authentication, code %d\n", code);
			lost(s, 3000);
			return;
		}
		set_state(s, STA_ASSOC, 0);
		break;
	case FC_ASSOC_RESP:
		if (s->state != STA_ASSOC || len < 30)
			return;
		code = le16(p + 2);
		if (code) {
			LOG("access point refused association, code %d\n", code);
			lost(s, 3000);
			return;
		}
		s->aid = le16(p + 4) & 0x3fff;
		s->ops.set_bss(s->ops.ctx, s->cur.bssid, s->aid, 1, !!(s->cur.capab & 0x400),
			       s->cur.beacon_int);
		if (s->open)
			connected(s);
		else
			set_state(s, STA_KEYS, 8000);
		break;
	case FC_DEAUTH:
	case FC_DISASSOC:
		if (len < 26)
			return;
		code = le16(p);
		if (s->state == STA_KEYS && s->sent_m2)
			LOG("access point closed the connection during the key exchange (reason %d): "
			    "the password is probably wrong\n", code);
		else
			LOG("access point closed the connection, reason %d\n", code);
		lost(s, s->state == STA_RUN ? 300 : 3000);
		break;
	}
}

/** Derive the session keys from the two nonces and addresses. */
static void derive_ptk(struct sta *s)
{
	uint8_t d[76];
	int c = memcmp(s->mac, s->cur.bssid, 6) < 0;

	memcpy(d, c ? s->mac : s->cur.bssid, 6);
	memcpy(d + 6, c ? s->cur.bssid : s->mac, 6);
	c = memcmp(s->snonce, s->anonce, 32) < 0;
	memcpy(d + 12, c ? s->snonce : s->anonce, 32);
	memcpy(d + 44, c ? s->anonce : s->snonce, 32);
	prf_sha1(s->pmk, 32, "Pairwise key expansion", d, 76, s->tptk, 48);
}

/** Answer a key message of the access point. */
static void send_key(struct sta *s, const uint8_t *kck, int info, const uint8_t *replay,
		     const uint8_t *nonce, const uint8_t *data, int dlen, int prot)
{
	static const uint8_t type[2] = { 0x88, 0x8e };
	uint8_t m[EAPOL_HDR + KEY_LEN + 32], mic[20];

	memset(m, 0, sizeof(m));
	m[0] = 1;
	m[1] = 3;
	putbe16(m + 2, KEY_LEN + dlen);
	m[4] = 2;
	putbe16(m + 5, info);
	memcpy(m + 9, replay, 8);
	if (nonce)
		memcpy(m + 17, nonce, 32);
	putbe16(m + 97, dlen);
	if (dlen)
		memcpy(m + 99, data, dlen);
	hmac_sha1(kck, 16, m, EAPOL_HDR + KEY_LEN + dlen, mic);
	memcpy(m + 81, mic, 16);
	send_data(s, s->cur.bssid, s->mac, type, m, EAPOL_HDR + KEY_LEN + dlen, prot);
}

/** Store a group key, unless it is the one already in use. */
static void install_gtk(struct sta *s, int idx, const uint8_t *key, int len, const uint8_t *rsc)
{
	struct sta_gkey *g = &s->gtk[idx];
	int want = s->cur.group == CIPHER_TKIP ? 32 : 16, i;

	if (len != want) {
		LOG("group key has an unexpected size (%d)\n", len);
		return;
	}
	if (g->valid && !memcmp(g->raw, key, len))
		return;
	memset(g, 0, sizeof(*g));
	memcpy(g->raw, key, len);
	if (s->cur.group == CIPHER_CCMP)
		aes_setkey(&g->aes, key);
	for (i = 5; i >= 0; i--)
		g->pn = g->pn << 8 | rsc[i];
	g->valid = 1;
}

/** Find the group key and the security element in decrypted key data. */
static int parse_kde(const uint8_t *p, int len, const uint8_t **gtk, int *gtk_len, int *idx,
		     const uint8_t **rsne)
{
	*gtk = *rsne = 0;
	while (len >= 2 && p[1] <= len - 2) {
		if (p[0] == 0xdd && p[1] == 0)
			break;
		if (p[0] == 48 && !*rsne)
			*rsne = p;
		if (p[0] == 0xdd && p[1] >= 6 && !memcmp(p + 2, rsn_oui, 3) && p[5] == 1) {
			*gtk = p + 8;
			*gtk_len = p[1] - 6;
			*idx = p[6] & 3;
		}
		len -= 2 + p[1];
		p += 2 + p[1];
	}
	return *gtk ? 0 : -1;
}

static int mic_ok(struct sta *s, const uint8_t *kck, const uint8_t *m, int len)
{
	uint8_t mic[20];

	memcpy(s->out, m, len);
	memset(s->out + 81, 0, 16);
	hmac_sha1(kck, 16, s->out, len, mic);
	return !ct_differs(mic, m + 81, 16);
}

/** Handle one EAPOL-Key message of the four-way or group handshake. */
static void rx_key(struct sta *s, const uint8_t *m, int len, int prot)
{
	int info, dlen, idx = 0, glen = 0, fresh_ptk;
	const uint8_t *keys, *gtk, *rsne;
	uint8_t ie[22];

	if (len < EAPOL_HDR + KEY_LEN || m[1] != 3 || m[4] != 2 || s->open)
		return;
	if (be16(m + 2) < KEY_LEN || be16(m + 2) + EAPOL_HDR > len)
		return;
	len = be16(m + 2) + EAPOL_HDR;
	info = be16(m + 5);
	dlen = be16(m + 97);
	if (dlen > len - EAPOL_HDR - KEY_LEN || !(info & KI_ACK) || (info & (KI_ERROR | KI_REQUEST)))
		return;
	if ((info & 7) != 2) {
		LOG("unsupported key message version %d\n", info & 7);
		return;
	}
	if (s->have_replay && memcmp(m + 9, s->replay, 8) <= 0)
		return;

	if ((info & KI_PAIRWISE) && !(info & KI_MIC)) {
		if (!s->have_tptk || memcmp(s->anonce, m + 17, 32)) {
			memcpy(s->anonce, m + 17, 32);
			sta_random(s, s->snonce, 32);
			derive_ptk(s);
			s->have_tptk = 1;
		}
		put_rsne(s, ie);
		send_key(s, s->tptk, 2 | KI_PAIRWISE | KI_MIC, m + 9, s->snonce, ie, 22, prot);
		s->sent_m2 = 1;
		return;
	}
	if (!(info & KI_MIC) || !(info & KI_SECURE) || !(info & KI_ENC))
		return;
	fresh_ptk = (info & KI_PAIRWISE) && s->have_tptk;
	if (!fresh_ptk && !s->have_ptk)
		return;
	keys = fresh_ptk ? s->tptk : s->ptk;
	if (!mic_ok(s, keys, m, len)) {
		LOG("key message with a bad signature ignored\n");
		return;
	}
	if ((info & KI_PAIRWISE) && memcmp(s->anonce, m + 17, 32))
		return;
	if (dlen < 24 || (dlen & 7) || dlen > (int)sizeof(s->kde) ||
	    aes_unwrap(keys + 16, m + 99, dlen, s->kde)) {
		LOG("cannot decrypt the group key\n");
		return;
	}
	if (parse_kde(s->kde, dlen - 8, &gtk, &glen, &idx, &rsne)) {
		LOG("no group key in key message\n");
		return;
	}
	memcpy(s->replay, m + 9, 8);
	s->have_replay = 1;
	if (info & KI_PAIRWISE) {
		if (!rsne || rsne[1] + 2 != s->cur.rsne_len ||
		    memcmp(rsne, s->cur.rsne, s->cur.rsne_len)) {
			LOG("security settings changed during the key exchange, leaving\n");
			send_deauth(s, 17);
			lost(s, 3000);
			return;
		}
		send_key(s, keys, 2 | KI_PAIRWISE | KI_MIC | KI_SECURE, m + 9, 0, 0, 0, prot);
		if (fresh_ptk) {
			memcpy(s->ptk, s->tptk, 48);
			memset(s->tptk, 0, 48);
			s->have_tptk = 0;
			s->have_ptk = 1;
			aes_setkey(&s->tk, s->ptk + 32);
			s->tx_pn = 0;
			memset(s->rx_pn, 0, sizeof(s->rx_pn));
		}
	} else {
		send_key(s, keys, 2 | KI_MIC | KI_SECURE, m + 9, 0, 0, 0, prot);
		LOG("group key renewed\n");
	}
	install_gtk(s, idx, gtk, glen, m + 65);
	memset(s->kde, 0, sizeof(s->kde));
	if (s->state == STA_KEYS)
		connected(s);
}

/** Decrypt a data frame in place. Returns the plain length or -1. */
static int decrypt(struct sta *s, uint8_t *f, int hl, int len)
{
	uint8_t *iv = f + hl, mic[8];
	int n = len - hl - 8, kid = iv[3] >> 6, tid = 16, group = f[4] & 1;
	struct sta_gkey *g = &s->gtk[kid];
	uint64_t pn, *last;

	if (len < hl + 8 + 8 || !(iv[3] & 0x20))
		return -1;
	if ((f[0] & 0x80) && !group)
		tid = f[hl - 2] & 15;
	if (!group || s->cur.group == CIPHER_CCMP) {
		if (group ? !g->valid : (!s->have_ptk || kid))
			return -1;
		pn = iv[0] | iv[1] << 8 | (uint64_t)iv[4] << 16 | (uint64_t)iv[5] << 24 |
		     (uint64_t)iv[6] << 32 | (uint64_t)iv[7] << 40;
		last = group ? &g->pn : &s->rx_pn[tid];
		if (pn <= *last) {
			s->st.rx_replay++;
			return -1;
		}
		n -= 8;
		if (ccmp_decrypt(group ? &g->aes : &s->tk, f, hl, pn, iv + 8, n, iv + 8 + n)) {
			s->st.rx_badmic++;
			return -1;
		}
		*last = pn;
		return n;
	}
	if (!g->valid || len < hl + 8 + 12)
		return -1;
	pn = iv[2] | iv[0] << 8 | (uint64_t)iv[4] << 16 | (uint64_t)iv[5] << 24 |
	     (uint64_t)iv[6] << 32 | (uint64_t)iv[7] << 40;
	if (pn <= g->pn) {
		s->st.rx_replay++;
		return -1;
	}
	if (tkip_decrypt(g->raw, f + 10, pn >> 16, pn & 0xffff, iv, iv + 8, n)) {
		s->st.rx_badmic++;
		return -1;
	}
	n -= 12;
	michael(g->raw + 16, f + 4, f + 16, 0, iv + 8, n, mic);
	if (ct_differs(mic, iv + 8 + n, 8)) {
		s->st.rx_badmic++;
		return -1;
	}
	g->pn = pn;
	return n;
}

static void rx_data(struct sta *s, const uint8_t *in, int len)
{
	int hl = 24 + (in[0] & 0x80 ? 2 : 0), n, prot = in[1] & FC1_PROT, type;
	uint8_t *f = s->buf, *p, *eth;
	uint16_t seq = le16(in + 22), *last;

	if (s->state < STA_KEYS || (in[1] & 3) != FC1_FROMDS || memcmp(in + 10, s->cur.bssid, 6))
		return;
	s->t_rx = s->now;
	s->probing = 0;
	if (!(in[4] & 1) && memcmp(in + 4, s->mac, 6))
		return;
	if ((in[0] & 0x40) || !memcmp(in + 16, s->mac, 6) || len < hl + 8)
		return;
	last = in[4] & 1 ? &s->last_seq_mc : &s->last_seq;
	if ((in[1] & FC1_RETRY) && seq == *last) {
		s->st.rx_dup++;
		return;
	}
	*last = seq;
	if ((in[1] & FC1_MOREFRAG) || (seq & 15)) {
		s->st.rx_frag++;
		return;
	}
	if (len > (int)sizeof(s->buf))
		return;
	memcpy(f, in, len);
	p = f + hl;
	n = len - hl;
	if (prot) {
		n = decrypt(s, f, hl, len);
		p += 8;
		if (n < 0)
			return;
	}
	if (n < 8 || (memcmp(p, llc_snap, 6) && memcmp(p, llc_tunnel, 6)))
		return;
	type = be16(p + 6);
	if (type == 0x888e) {
		if (!(in[4] & 1)) {
			n = n - 8 < 700 ? n - 8 : 700;
			memcpy(s->out + sizeof(s->out) / 2, p + 8, n);
			rx_key(s, s->out + sizeof(s->out) / 2, n, prot && s->have_ptk);
		}
		return;
	}
	if (s->state != STA_RUN || (!prot && !s->open))
		return;
	eth = s->out;
	memcpy(eth, in + 4, 6);
	memcpy(eth + 6, in + 16, 6);
	memcpy(eth + 12, p + 6, n - 6);
	s->st.rx_data++;
	s->ops.deliver(s->ops.ctx, eth, 12 + n - 6);
}

/** Handle a received frame, without its checksum. chan is the tuned channel. */
void sta_rx(struct sta *s, const uint8_t *f, int len, int rssi, int chan)
{
	if (len < 24 || (f[0] & 3) || s->state == STA_IDLE)
		return;
	s->st.rx_frames++;
	if ((f[0] & 0x0c) == 0)
		rx_mgmt(s, f, len, rssi, chan);
	else if ((f[0] & 0x0c) == 0x08)
		rx_data(s, f, len);
}
