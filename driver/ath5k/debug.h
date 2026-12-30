#ifndef _ATH5K_DEBUG_H
#define _ATH5K_DEBUG_H

struct ath5k_hw;

enum ath5k_debug_level {
	ATH5K_DEBUG_RESET = 1, ATH5K_DEBUG_INTR = 2, ATH5K_DEBUG_MODE = 4,
	ATH5K_DEBUG_XMIT = 8, ATH5K_DEBUG_BEACON = 0x10,
	ATH5K_DEBUG_CALIBRATE = 0x20, ATH5K_DEBUG_TXPOWER = 0x40,
	ATH5K_DEBUG_LED = 0x80, ATH5K_DEBUG_DMA = 0x800,
	ATH5K_DEBUG_ANI = 0x2000, ATH5K_DEBUG_DESC = 0x4000,
	ATH5K_DEBUG_ANY = -1
};

#define ATH5K_DBG(_sc, _m, _fmt, ...) do { } while (0)
#define ATH5K_DBG_UNLIMIT(_sc, _m, _fmt, ...) do { } while (0)
#endif
