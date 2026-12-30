#ifndef WIFI_CORE_H
#define WIFI_CORE_H
#include "compat/compat.h"
#include "net80211/sta.h"

struct wifi_card {
	const char *service;
	const char *name;
	int (*attach)(u8 mac[6]);
	int (*reset)(void);
	int (*irq)(void);
	void (*irq_on)(void);
	u32 (*events)(void);
	void (*receive)(void);
	int (*room)(void);
	void (*calibrate)(u32 now);
	void (*tx)(void *ctx, const u8 *frame, int len, const struct sta_txinfo *ti);
	void (*set_channel)(void *ctx, int channel);
	void (*set_bss)(void *ctx, const u8 *bssid, int aid, int assoc, int short_slot, int beacon_int);
};

struct net_device {
	u32 type, mtu;
	const char *name;
	void *unload, *reset, *transmit;
	u32 link_state, hwacc;
	u64 bytes_tx, bytes_rx;
	u32 packets_tx, tx_err, tx_drop, tx_ovr;
	u32 packets_rx, rx_err, rx_drop, rx_ovr;
	u8 mac[8];
};

extern const struct wifi_card card;
extern struct net_device netdev;
extern struct sta sta;
extern volatile u8 need_reset;
extern struct pci_dev pdev;

u32 pci8(u32 reg);
u32 pci16(u32 reg);
u32 pci32(u32 reg);
void pci_set8(u32 reg, u32 v);
void pci_set16(u32 reg, u32 v);
void *map_registers(u32 address, u32 size);
void *dma_pages(int n);
u32 dma_address(const void *page);
u64 rdtsc(void);
u32 now_ms(void);
void breathe(void);
void drv_log(const char *f, ...);
void drv_vlog(const char *f, va_list ap);
int frame_hdr_len(const u8 *f);
#endif
