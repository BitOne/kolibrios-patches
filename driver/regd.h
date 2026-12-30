#ifndef REGD_H
#define REGD_H
#include "ath.h"

enum ctl_group { CTL_FCC = 0x10, CTL_MKK = 0x40, CTL_ETSI = 0x30 };
#define NO_CTL 0xff
#define SD_NO_CTL 0xE0

/**
 * Conformance test limit group used for transmit power.
 * ETSI is the group for Europe.
 */
static inline u32 ath_regd_get_band_ctl(struct ath_regulatory *reg,
					enum nl80211_band band)
{
	(void)reg;
	(void)band;
	return CTL_ETSI;
}
#endif
