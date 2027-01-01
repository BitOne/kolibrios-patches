#ifndef WL_STA_H
#define WL_STA_H
#include <stdint.h>
#include "crypto.h"

#define STA_NRATES 12
#define STA_MAX_BSS 32
#define STA_MAX_FRAME 1700

enum sta_state { STA_IDLE, STA_SCAN, STA_AUTH, STA_ASSOC, STA_KEYS, STA_RUN };
enum sta_sec { SEC_OPEN, SEC_WPA2, SEC_UNSUPPORTED };
enum sta_cipher { CIPHER_NONE, CIPHER_TKIP, CIPHER_CCMP };

struct sta_txinfo {
	uint8_t rate[4];
	uint8_t tries[4];
	uint8_t protect;
	uint8_t data;
};

struct sta_ops {
	void (*tx)(void *ctx, const uint8_t *frame, int len, const struct sta_txinfo *ti);
	void (*set_channel)(void *ctx, int chan);
	void (*set_bss)(void *ctx, const uint8_t *bssid, int aid, int assoc, int short_slot,
			int beacon_int);
	void (*deliver)(void *ctx, const uint8_t *eth, int len);
	void (*link)(void *ctx, int up);
	void (*log)(void *ctx, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
	void *ctx;
};

struct sta_bss {
	uint8_t bssid[6];
	uint8_t ssid[32];
	uint8_t ssid_len;
	uint8_t chan;
	int8_t rssi;
	uint8_t sec;
	uint8_t group;
	uint8_t erp;
	uint8_t nrates;
	uint8_t rates[16];
	uint8_t rsne_len;
	uint8_t rsne[66];
	uint8_t fails;
	uint16_t capab;
	uint16_t beacon_int;
	uint32_t seen;
};

struct sta_gkey {
	uint8_t valid;
	uint8_t raw[32];
	struct aes_key aes;
	uint64_t pn;
};

struct sta_stats {
	uint32_t rx_frames, rx_data, rx_dup, rx_replay, rx_badmic, rx_frag, tx_ok, tx_fail, tx_retry;
};

struct sta {
	struct sta_ops ops;
	uint8_t mac[6];
	uint8_t ssid[32];
	uint8_t ssid_len;
	uint8_t have_cfg, open;
	uint8_t pmk[32];

	enum sta_state state;
	uint32_t now, timer, t_state, t_rx, t_txidle, t_loss;
	uint8_t tries, link_up, probing;
	int scan_idx, scan_sent;
	uint8_t heard, quiet_scans;

	struct sta_bss bss[STA_MAX_BSS];
	struct sta_bss cur;
	uint16_t aid;
	uint16_t seq;
	uint16_t last_seq;
	uint16_t last_seq_mc;

	uint8_t anonce[32], snonce[32];
	uint8_t tptk[48], ptk[48];
	uint8_t have_tptk, have_ptk, sent_m2;
	uint8_t replay[8], have_replay;
	struct aes_key tk;
	uint64_t tx_pn, rx_pn[17];
	struct sta_gkey gtk[4];

	uint8_t pool[20];
	uint32_t pool_ctr;

	uint8_t ladder[STA_NRATES], nladder, rate_pos;
	uint8_t rate_turn, rate_next;
	uint16_t rate_pass[STA_NRATES];
	uint32_t rate_tries[STA_NRATES], rate_good[STA_NRATES];
	uint32_t rate_n, t_rate;

	struct sta_stats st;
	uint8_t buf[STA_MAX_FRAME + 64];
	uint8_t out[STA_MAX_FRAME + 64];
	uint8_t kde[512];
};

void sta_init(struct sta *s, const struct sta_ops *ops, const uint8_t mac[6]);
void sta_entropy(struct sta *s, const void *data, int len);
int sta_config(struct sta *s, const uint8_t *ssid, int ssid_len, const char *pass);
void sta_survey(struct sta *s);
void sta_tick(struct sta *s, uint32_t now_ms);
void sta_rx(struct sta *s, const uint8_t *frame, int len, int rssi, int chan);
int sta_tx_eth(struct sta *s, const uint8_t *eth, int len);
void sta_tx_done(struct sta *s, const struct sta_txinfo *ti, int ok, int series, int retries);
const char *sta_state_name(const struct sta *s);
extern const uint8_t sta_rate_500k[STA_NRATES];
#endif
