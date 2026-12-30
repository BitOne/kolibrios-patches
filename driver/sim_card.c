#include "core.h"

static const u8 sim_bssid[6] = { 0x02, 0x51, 0x4d, 0, 0, 1 };
static u8 answer[64];
static int channel, answer_len, sent;
static u32 next_beacon;
static struct sta_txinfo done[16];

/**
 * This is a pretend wifi card with one open network, "SimNet". It needs the "edu" device of QEMU and no
 * radio. Use it to test the core and the WIFI program, and as an example of the smallest card driver.
 */
static int sim_attach(u8 mac[6])
{
	static const u8 address[6] = { 0x02, 0x51, 0x4d, 0, 0, 2 };

	if (pci32(0) != 0x11e81234)
		return -ENODEV;
	memcpy(mac, address, 6);
	return 0;
}

static int sim_reset(void)
{
	need_reset = 0;
	return 0;
}

static int sim_irq(void) { return 0; }
static void sim_irq_on(void) { }
static u32 sim_events(void) { return 0; }
static int sim_room(void) { return ARRAY_SIZE(done) - sent; }
static void sim_channel(void *ctx, int ch) { (void)ctx; channel = ch; }
static void sim_bss(void *ctx, const u8 *b, int aid, int assoc, int slot, int bi)
{
	(void)ctx; (void)b; (void)aid; (void)assoc; (void)slot; (void)bi;
}

/** Write the header of a management frame from the access point. Returns its length. */
static int sim_header(u8 *f, u8 type, const u8 *to)
{
	memset(f, 0, 24);
	f[0] = type;
	memcpy(f + 4, to, 6);
	memcpy(f + 10, sim_bssid, 6);
	memcpy(f + 16, sim_bssid, 6);
	return 24;
}

/** Accept every frame, and answer requests to join as an access point does. */
static void sim_tx(void *ctx, const u8 *f, int len, const struct sta_txinfo *ti)
{
	static const u8 auth_ok[6] = { 0, 0, 2, 0, 0, 0 };
	static const u8 assoc_ok[12] = { 1, 0, 0, 0, 1, 0xc0, 1, 4, 0x82, 0x84, 0x8b, 0x96 };

	(void)ctx; (void)len;
	if (sent < (int)ARRAY_SIZE(done))
		done[sent++] = *ti;
	if (memcmp(f + 4, sim_bssid, 6))
		return;
	if (f[0] == 0xb0) {
		answer_len = sim_header(answer, 0xb0, f + 10);
		memcpy(answer + answer_len, auth_ok, sizeof(auth_ok));
		answer_len += sizeof(auth_ok);
	} else if (f[0] == 0x00) {
		answer_len = sim_header(answer, 0x10, f + 10);
		memcpy(answer + answer_len, assoc_ok, sizeof(assoc_ok));
		answer_len += sizeof(assoc_ok);
	}
}

static void sim_receive(void)
{
	static const u8 body[] = { 0, 0, 0, 0, 0, 0, 0, 0, 100, 0, 1, 0, 0, 6, 'S', 'i', 'm', 'N', 'e', 't',
				   1, 4, 0x82, 0x84, 0x8b, 0x96, 3, 1, 6 };
	static const u8 all[6] = { 255, 255, 255, 255, 255, 255 };
	u8 f[64];
	int i, n = sent;

	sent = 0;
	for (i = 0; i < n; i++)
		sta_tx_done(&sta, &done[i], 1, 0, 0);
	if (channel != 6)
		return;
	if (answer_len) {
		n = answer_len;
		answer_len = 0;
		memcpy(f, answer, n);
		sta_rx(&sta, f, n, -40, channel);
	}
	if ((s32)(now_ms() - next_beacon) < 0)
		return;
	next_beacon = now_ms() + 100;
	n = sim_header(f, 0x80, all);
	memcpy(f + n, body, sizeof(body));
	sta_rx(&sta, f, n + sizeof(body), -40, channel);
}

const struct wifi_card card = {
	.service = "WIFISIM",
	.name = "Simulated wifi card",
	.attach = sim_attach,
	.reset = sim_reset,
	.irq = sim_irq,
	.irq_on = sim_irq_on,
	.events = sim_events,
	.receive = sim_receive,
	.room = sim_room,
	.tx = sim_tx,
	.set_channel = sim_channel,
	.set_bss = sim_bss,
};
