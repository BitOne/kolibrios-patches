#include "ath5k/ath5k.h"
#include "ath5k/reg.h"
#include "ath5k/base.h"
#include "core.h"

#define NRX 40
#define NTX 64
#define DMA_DATA 128
#define TX_BUF 2048

struct slot { struct ath5k_desc *desc; u8 *data; u32 daddr, dataaddr; struct sta_txinfo ti; u32 when; u8 done; };

static struct ath5k_hw hw;
static struct ieee80211_hw hw80211;
static struct slot rxs[NRX], txs[NTX];
static u32 *tx_link;
static int rx_head, tx_head, tx_tail, tx_count, txq;
static u8 rxframe[2500];
static struct ieee80211_channel *chan;
static u32 t_short, t_full, t_ani;
u8 ani_due;

void _ath5k_printk(const struct ath5k_hw *ah, const char *level, const char *f, ...)
{
	va_list ap;

	(void)ah;
	va_start(ap, f);
	drv_log("%s", level);
	drv_vlog(f, ap);
	va_end(ap);
}

/** Air time in microseconds of an answer or frame, including the gap before it. */
u16 compat_frame_duration(int len, int rate, int short_pre)
{
	int bits = 8 * (len + FCS_LEN);

	if (rate == 10 || rate == 20 || rate == 55 || rate == 110)
		return 10 + (short_pre ? 96 : 192) + DIV_ROUND_UP(bits * 10, rate);
	return 16 + 16 + 4 + 4 * DIV_ROUND_UP((16 + bits + 6) * 10, 4 * rate);
}

static void bus_cachesize(struct ath_common *common, int *csz)
{
	(void)common;
	*csz = pci8(0x0c);
	if (!*csz)
		*csz = 16;
}

static bool bus_eeprom_read(struct ath_common *common, u32 off, u16 *data)
{
	struct ath5k_hw *ah = common->ah;
	u32 status;
	int i;

	ath5k_hw_reg_write(ah, off, AR5K_EEPROM_BASE);
	AR5K_REG_ENABLE_BITS(ah, AR5K_EEPROM_CMD, AR5K_EEPROM_CMD_READ);
	for (i = AR5K_TUNE_REGISTER_TIMEOUT; i > 0; i--) {
		status = ath5k_hw_reg_read(ah, AR5K_EEPROM_STATUS);
		if (status & AR5K_EEPROM_STAT_RDDONE) {
			if (status & AR5K_EEPROM_STAT_RDERR)
				return false;
			*data = ath5k_hw_reg_read(ah, AR5K_EEPROM_DATA);
			return true;
		}
		udelay(15);
	}
	return false;
}

static int bus_eeprom_mac(struct ath5k_hw *ah, u8 *mac)
{
	u32 total = 0;
	u16 v;
	int i;

	for (i = 0; i < 3; i++) {
		if (!bus_eeprom_read(&ah->common, 0x1f - i, &v))
			return -EIO;
		total += v;
		mac[2 * i] = v >> 8;
		mac[2 * i + 1] = v;
	}
	return !total || total == 3 * 0xffff ? -EINVAL : 0;
}

static const struct ath_bus_ops bus_ops = {
	.ath_bus_type = ATH_PCI,
	.read_cachesize = bus_cachesize,
	.eeprom_read = bus_eeprom_read,
	.eeprom_read_mac = bus_eeprom_mac,
};

/** Read the chip revision. Called by the hardware layer. */
int ath5k_hw_read_srev(struct ath5k_hw *ah)
{
	ah->ah_mac_srev = ath5k_hw_reg_read(ah, AR5K_SREV);
	return 0;
}

static unsigned int reg_read(void *ah, u32 off) { return ath5k_hw_reg_read(ah, off); }
static void reg_write(void *ah, u32 v, u32 off) { ath5k_hw_reg_write(ah, v, off); }
static const struct ath_ops reg_ops = { .read = reg_read, .write = reg_write };

static const struct ieee80211_rate rates[STA_NRATES] = {
	{ 0, 10, ATH5K_RATE_CODE_1M, 0 },
	{ IEEE80211_RATE_SHORT_PREAMBLE, 20, ATH5K_RATE_CODE_2M, ATH5K_RATE_CODE_2M | AR5K_SET_SHORT_PREAMBLE },
	{ IEEE80211_RATE_SHORT_PREAMBLE, 55, ATH5K_RATE_CODE_5_5M, ATH5K_RATE_CODE_5_5M | AR5K_SET_SHORT_PREAMBLE },
	{ IEEE80211_RATE_SHORT_PREAMBLE, 110, ATH5K_RATE_CODE_11M, ATH5K_RATE_CODE_11M | AR5K_SET_SHORT_PREAMBLE },
	{ 0, 60, ATH5K_RATE_CODE_6M, 0 }, { 0, 90, ATH5K_RATE_CODE_9M, 0 },
	{ 0, 120, ATH5K_RATE_CODE_12M, 0 }, { 0, 180, ATH5K_RATE_CODE_18M, 0 },
	{ 0, 240, ATH5K_RATE_CODE_24M, 0 }, { 0, 360, ATH5K_RATE_CODE_36M, 0 },
	{ 0, 480, ATH5K_RATE_CODE_48M, 0 }, { 0, 540, ATH5K_RATE_CODE_54M, 0 },
};

static void rx_slot_setup(int i)
{
	struct slot *b = &rxs[i];

	b->desc->ds_link = b->daddr;
	b->desc->ds_data = b->dataaddr;
	ath5k_hw_setup_rx_desc(&hw, b->desc, hw.common.rx_bufsize, 0);
	if (hw.rxlink)
		*hw.rxlink = b->daddr;
	hw.rxlink = &b->desc->ds_link;
}

static void rx_start(void)
{
	int i;

	hw.common.rx_bufsize = roundup(IEEE80211_MAX_FRAME_LEN, hw.common.cachelsz);
	hw.rxlink = NULL;
	rx_head = 0;
	for (i = 0; i < NRX; i++)
		rx_slot_setup(i);
	ath5k_hw_set_rxdp(&hw, rxs[0].daddr);
	ath5k_hw_start_rx_dma(&hw);
	eth_broadcast_addr(hw.bssidmask);
	ath5k_hw_set_opmode(&hw, NL80211_IFTYPE_STATION);
	ath5k_hw_set_bssid_mask(&hw, hw.bssidmask);
	ath5k_hw_set_mcast_filter(&hw, 0xffffffff, 0xffffffff);
	hw.filter_flags = AR5K_RX_FILTER_UCAST | AR5K_RX_FILTER_BCAST | AR5K_RX_FILTER_MCAST |
			  AR5K_RX_FILTER_BEACON;
	ath5k_hw_set_rx_filter(&hw, hw.filter_flags);
	ath5k_hw_start_rx_pcu(&hw);
}

/**
 * Reset the chip on the given channel and start receiving. Pending transmits are dropped. The power table is
 * computed again each time, because only that writes the limits of its curves.
 */
static int chip_reset(struct ieee80211_channel *c, bool skip_pcu)
{
	int ani = hw.ani_state.ani_mode, ret;
	u32 t = now_ms();

	need_reset = 0;
		ath5k_hw_set_imr(&hw, 0);
	ath5k_ani_init(&hw, ATH5K_ANI_MODE_OFF);
	tx_head = tx_tail = tx_count = 0;
	tx_link = NULL;
	ath5k_hw_stop_rx_pcu(&hw);
	ath5k_hw_dma_stop(&hw);
	hw.curchan = c;
	hw.ah_txpower.txp_setup = false;
	ret = ath5k_hw_reset(&hw, NL80211_IFTYPE_STATION, c, false, skip_pcu);
	if (ret) {
		drv_log("chip reset failed (%d)\n", ret);
		hw.ani_state.ani_mode = ani;
		need_reset = 1;
		return ret;
	}
	rx_start();
	ath5k_ani_init(&hw, ani);
	t_short = t + ATH5K_TUNE_CALIBRATION_INTERVAL_SHORT;
	t_full = t + ATH5K_TUNE_CALIBRATION_INTERVAL_FULL;
	t_ani = t + ATH5K_TUNE_CALIBRATION_INTERVAL_ANI;
	ewma_beacon_rssi_init(&hw.ah_beacon_rssi_avg);
	ath_hw_cycle_counters_update(&hw.common);
	memset(&hw.common.cc_ani, 0, sizeof(hw.common.cc_ani));
	ath5k_hw_set_imr(&hw, hw.imask);
	return 0;
}

static void sta_set_channel(void *ctx, int ch)
{
	int i;

	(void)ctx;
	for (i = 0; i < 14; i++)
		if (ieee80211_frequency_to_channel(hw.channels[i].center_freq) == ch) {
			chan = &hw.channels[i];
			chip_reset(chan, false);
			return;
		}
}

static void sta_set_bss(void *ctx, const u8 *bssid, int aid, int assoc, int short_slot, int bi)
{
	(void)ctx;
	memcpy(hw.common.curbssid, bssid, 6);
	hw.common.curaid = aid;
	hw.bintval = bi;
	hw.assoc = assoc;
	hw.ah_short_slot = short_slot;
	ath5k_hw_set_bssid(&hw);
	ath5k_hw_set_ifs_intervals(&hw, ath5k_hw_get_default_slottime(&hw));
	ath5k_hw_set_ledstate(&hw, assoc ? AR5K_LED_ASSOC : AR5K_LED_INIT);
	ath5k_hw_set_gpio_output(&hw, 3);
	ath5k_hw_set_gpio(&hw, 3, assoc ? 0 : 1);
}

/** Highest speed the other side may use to acknowledge a frame. */
static const struct ieee80211_rate *ack_rate(const struct ieee80211_rate *r)
{
	if (r->bitrate == 10)
		return &rates[0];
	if (r->bitrate == 20 || r->bitrate == 55 || r->bitrate == 110)
		return &rates[1];
	return r->bitrate >= 240 ? &rates[8] : r->bitrate >= 120 ? &rates[6] : &rates[4];
}

/** Put one 802.11 frame on the transmit ring. */
static void sta_tx(void *ctx, const u8 *f, int len, const struct sta_txinfo *ti)
{
	struct slot *b = &txs[tx_head];
	const struct ieee80211_rate *r = &rates[ti->rate[0]];
	int hl = frame_hdr_len(f), pad = len > hl ? hl & 3 : 0, group = f[4] & 1, ack, i;
	unsigned int flags = AR5K_TXDESC_INTREQ | AR5K_TXDESC_CLRDMASK, tr[3], tt[3], dur = 0;

	(void)ctx;
	if (need_reset || tx_count >= NTX - 2 || len + pad > TX_BUF) {
		netdev.tx_drop++;
		return;
	}
	ack = compat_frame_duration(10, ack_rate(r)->bitrate, 0);
	memcpy(b->data, f, hl);
	memcpy(b->data + hl + pad, f + hl, len - hl);
	b->data[2] = group ? 0 : ack;
	b->data[3] = group ? 0 : ack >> 8;
	if (group)
		flags |= AR5K_TXDESC_NOACK;
	if (ti->protect) {
		flags |= AR5K_TXDESC_CTSENA;
		dur = compat_frame_duration(len, r->bitrate, 0) + ack;
	}
	if (hw.ah_setup_tx_desc(&hw, b->desc, len + pad, hl, pad, AR5K_PKT_TYPE_NORMAL,
				hw.ah_txpower.txp_requested * 2, r->hw_value, ti->tries[0],
				AR5K_TXKEYIX_INVALID, hw.ah_tx_ant, flags,
				ti->protect ? rates[1].hw_value : 0, dur)) {
		netdev.tx_err++;
		return;
	}
	for (i = 0; i < 3; i++) {
		tr[i] = ti->tries[i + 1] ? rates[ti->rate[i + 1]].hw_value : 0;
		tt[i] = ti->tries[i + 1];
	}
	ath5k_hw_setup_mrr_tx_desc(&hw, b->desc, tr[0], tt[0], tr[1], tt[1], tr[2], tt[2]);
	b->desc->ds_link = 0;
	b->desc->ds_data = b->dataaddr;
	b->ti = *ti;
	b->when = now_ms();
	b->done = 0;
	if (tx_link)
		*tx_link = b->daddr;
	else
		ath5k_hw_set_txdp(&hw, txq, b->daddr);
	tx_link = &b->desc->ds_link;
	ath5k_hw_start_tx_dma(&hw, txq);
	tx_head = (tx_head + 1) % NTX;
	tx_count++;
}

/**
 * Collect finished transmits. The last descriptor stays in the ring until the chip
 * has moved past it, because the chip may still read its link.
 */
static void tx_reap(void)
{
	struct ath5k_tx_status ts;
	struct slot *b;
	int i, n = tx_count;

	for (i = 0; i < n; i++) {
		b = &txs[(tx_tail + i) % NTX];
		if (b->done)
			continue;
		memset(&ts, 0, sizeof(ts));
		if (hw.ah_proc_tx_desc(&hw, b->desc, &ts))
			break;
		b->done = 1;
		sta_tx_done(&sta, &b->ti, !ts.ts_status, ts.ts_final_idx, ts.ts_final_retry);
		if (ts.ts_status)
			netdev.tx_err++;
	}
	while (tx_count && txs[tx_tail].done && ath5k_hw_get_txdp(&hw, txq) != txs[tx_tail].daddr) {
		tx_tail = (tx_tail + 1) % NTX;
		tx_count--;
	}
	b = &txs[tx_tail];
	if (tx_count && !b->done && now_ms() - b->when > 2000) {
		drv_log("transmitter stuck, resetting\n");
		need_reset = 1;
	}
}

static void rx_frame(const u8 *d, const struct ath5k_rx_status *rs)
{
	int hl = frame_hdr_len(d), pad = hl & 3, len = rs->rs_datalen - FCS_LEN, rssi;

	if (len < hl + pad)
		pad = 0;
	if (len < 24 || len > (int)sizeof(rxframe))
		return;
	memcpy(rxframe, d, hl);
	memcpy(rxframe + hl, d + hl + pad, len - hl - pad);
	len -= pad;
	rssi = hw.ah_noise_floor + rs->rs_rssi;
	if (rssi < -100)
		rssi = -100;
	if (rssi > -10)
		rssi = -10;
	if (rxframe[0] == 0x80 && !memcmp(rxframe + 16, hw.common.curbssid, 6))
		ewma_beacon_rssi_add(&hw.ah_beacon_rssi_avg, max(rs->rs_rssi, 1));
	sta_rx(&sta, rxframe, len, rssi, ieee80211_frequency_to_channel(chan->center_freq));
}

static void rx_poll(void)
{
	struct ath5k_rx_status rs;
	struct slot *b;
	int budget = 4 * NRX;

	while (budget-- && !need_reset) {
		b = &rxs[rx_head];
		if (ath5k_hw_get_rxdp(&hw) == b->daddr)
			return;
		memset(&rs, 0, sizeof(rs));
		if (hw.ah_proc_rx_desc(&hw, b->desc, &rs))
			return;
		if (rs.rs_status & (AR5K_RXERR_CRC | AR5K_RXERR_PHY | AR5K_RXERR_FIFO))
			netdev.rx_err++;
		else if (!rs.rs_more)
			rx_frame(b->data, &rs);
		breathe();
		if (b != &rxs[rx_head] || !hw.rxlink || need_reset)
			continue;
		rx_slot_setup(rx_head);
		rx_head = (rx_head + 1) % NRX;
	}
}

/**
 * Handle and clear the causes of the last interrupts. Returns them. The status is read without a look at the
 * pending register: that one stays 0 while the interrupt handler keeps the interrupts of the card off.
 */
static u32 card_events(void)
{
	enum ath5k_int st;
	u32 causes = 0;
	int loops = 20;

	while (loops--) {
		if (ath5k_hw_get_isr(&hw, &st) || st == AR5K_INT_NOCARD) {
			need_reset = 1;
			return causes;
		}
		st &= hw.imask & ~AR5K_INT_GLOBAL;
		if (!st)
			break;
		causes |= st;
		if (st & AR5K_INT_FATAL) {
			drv_log("bus error, resetting\n");
			need_reset = 1;
			return causes;
		}
		if (st & AR5K_INT_TXURN)
			ath5k_hw_update_tx_triglevel(&hw, true);
		if (st & AR5K_INT_MIB) {
			ath5k_hw_update_mib_counters(&hw);
			ath5k_ani_mib_intr(&hw);
		}
	}
	return causes;
}

/** Keep the radio tuned while temperature and noise change. */
static void calibrate(u32 t)
{
	if (ani_due || (s32)(t - t_ani) >= 0) {
		ani_due = 0;
		t_ani = t + ATH5K_TUNE_CALIBRATION_INTERVAL_ANI;
		hw.ah_cal_mask |= AR5K_CALIBRATION_ANI;
		ath5k_ani_calibration(&hw);
		hw.ah_cal_mask &= ~AR5K_CALIBRATION_ANI;
	}
	if ((s32)(t - t_short) < 0)
		return;
	t_short = t + ATH5K_TUNE_CALIBRATION_INTERVAL_SHORT;
	if ((s32)(t - t_full) >= 0) {
		t_full = t + ATH5K_TUNE_CALIBRATION_INTERVAL_FULL;
		hw.ah_cal_mask |= AR5K_CALIBRATION_FULL;
		if (ath5k_hw_gainf_calibrate(&hw) == AR5K_RFGAIN_NEED_CHANGE)
			need_reset = 1;
	} else {
		hw.ah_cal_mask |= AR5K_CALIBRATION_SHORT;
	}
	if (ath5k_hw_phy_calibrate(&hw, chan))
		drv_log("radio calibration failed\n");
	hw.ah_cal_mask &= ~(AR5K_CALIBRATION_FULL | AR5K_CALIBRATION_SHORT);
}

static int setup_dma(void)
{
	u8 *mem = dma_pages(NRX + NTX);
	struct slot *b;
	int i;

	if (!mem)
		return -ENOMEM;
	for (i = 0; i < NRX + NTX; i++, mem += 4096) {
		b = i < NRX ? &rxs[i] : &txs[i - NRX];
		b->desc = (void *)mem;
		b->data = mem + DMA_DATA;
		b->daddr = dma_address(mem);
		b->dataaddr = b->daddr + DMA_DATA;
	}
	return 0;
}

/** Turn off the PCI Express low power state this chip cannot handle. */
static void pcie_setup(void)
{
	u32 p = pci16(0x06) & 0x10 ? pci8(0x34) & 0xfc : 0;
	int guard = 48;

	while (p && guard--) {
		if (pci8(p) == 0x10) {
			pdev.is_pcie = 1;
			pci_set16(p + 0x10, pci16(p + 0x10) & ~3u);
			return;
		}
		p = pci8(p + 1) & 0xfc;
	}
}

static int attach(u8 mac[6])
{
	struct ath5k_txq_info qi = {
		.tqi_subtype = AR5K_WME_AC_BE, .tqi_aifs = AR5K_TUNE_AIFS,
		.tqi_cw_min = AR5K_TUNE_CWMIN, .tqi_cw_max = AR5K_TUNE_CWMAX,
		.tqi_flags = AR5K_TXQ_FLAG_TXEOLINT_ENABLE | AR5K_TXQ_FLAG_TXDESCINT_ENABLE,
	};
	u32 io, i;
	int ret;

	pcie_setup();
	pci_set16(0x04, (pci16(0x04) | 0x06) & ~0x400u);
	if (!pci8(0x0c))
		pci_set8(0x0c, 16);
	pci_set8(0x0d, 0xa8);
	pci_set8(0x41, 0);
	io = pci32(0x10) & ~0xfu;
	if (!io)
		return -ENODEV;
	hw.iobase = map_registers(io, 0x10000);
	if (!hw.iobase || setup_dma())
		return -ENOMEM;
	hw.pdev = &pdev;
	hw.hw = &hw80211;
	hw80211.priv = &hw;
	hw.opmode = NL80211_IFTYPE_STATION;
	hw.bintval = 100;
	hw.common.ops = &reg_ops;
	hw.common.bus_ops = &bus_ops;
	hw.common.ah = &hw;
	hw.common.priv = &hw;
	hw.common.hw = &hw80211;
	hw.common.clockrate = 40;
	bus_cachesize(&hw.common, (int *)&i);
	hw.common.cachelsz = i << 2;
	ret = ath5k_hw_init(&hw);
	if (ret)
		return ret;
	if (!test_bit(AR5K_MODE_11G, hw.ah_capabilities.cap_mode))
		return -ENODEV;
	memcpy(hw.rates[0], rates, sizeof(rates));
	hw.sbands[0].bitrates = hw.rates[0];
	hw.sbands[0].n_bitrates = STA_NRATES;
	hw.sbands[0].channels = hw.channels;
	hw.sbands[0].n_channels = 14;
	for (i = 0; i < 14; i++) {
		hw.channels[i].band = NL80211_BAND_2GHZ;
		hw.channels[i].center_freq = i == 13 ? 2484 : 2412 + 5 * i;
		hw.channels[i].hw_value = AR5K_MODE_11G;
	}
	txq = ath5k_hw_setup_tx_queue(&hw, AR5K_TX_QUEUE_DATA, &qi);
	if (txq < 0)
		return txq;
	ret = bus_eeprom_mac(&hw, mac);
	if (ret)
		return ret;
	ath5k_hw_set_lladdr(&hw, mac);
	hw.imask = AR5K_INT_RXOK | AR5K_INT_RXERR | AR5K_INT_RXEOL | AR5K_INT_RXORN | AR5K_INT_TXDESC |
		   AR5K_INT_TXEOL | AR5K_INT_FATAL | AR5K_INT_GLOBAL | AR5K_INT_MIB;
	hw.ah_txpower.txp_requested = 20;
	hw.ah_ack_bitrate_high = true;
	chan = &hw.channels[0];
	ret = chip_reset(chan, false);
	if (ret)
		return ret;
	for (i = 0; i < 128; i++) {
		u32 k = 0x8800 + i * 32;
		int j;

		for (j = 0; j < 5; j++)
			ath5k_hw_reg_write(&hw, 0, k + 4 * j);
		ath5k_hw_reg_write(&hw, 7, k + 20);
		ath5k_hw_reg_write(&hw, 0, k + 24);
		ath5k_hw_reg_write(&hw, 0, k + 28);
	}
	ath5k_hw_set_gpio_output(&hw, hw.ah_capabilities.cap_eeprom.ee_rfkill_pin);
	ath5k_hw_set_gpio(&hw, hw.ah_capabilities.cap_eeprom.ee_rfkill_pin,
			  !hw.ah_capabilities.cap_eeprom.ee_rfkill_pol);
	drv_log("Atheros MAC %x PHY %x radio %x, address %02x:%02x:%02x:%02x:%02x:%02x\n",
		hw.ah_mac_srev, hw.ah_phy_revision, hw.ah_radio_5ghz_revision,
		mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
	return 0;
}

static int card_irq(void)
{
	if (!ath5k_hw_is_intr_pending(&hw))
		return 0;
	ath5k_hw_reg_write(&hw, AR5K_IER_DISABLE, AR5K_IER);
	ath5k_hw_reg_read(&hw, AR5K_IER);
	return 1;
}

static void card_irq_on(void)
{
	ath5k_hw_reg_write(&hw, AR5K_IER_ENABLE, AR5K_IER);
}

static void card_receive(void)
{
	tx_reap();
	rx_poll();
}

static int card_room(void)
{
	return max(NTX - 6 - tx_count, 0);
}

static int card_reset(void)
{
	return chip_reset(chan, false);
}

const struct wifi_card card = {
	.service = "ATH5K",
	.name = "Atheros AR5007EG wifi",
	.attach = attach,
	.reset = card_reset,
	.irq = card_irq,
	.irq_on = card_irq_on,
	.events = card_events,
	.receive = card_receive,
	.room = card_room,
	.calibrate = calibrate,
	.tx = sta_tx,
	.set_channel = sta_set_channel,
	.set_bss = sta_set_bss,
};
