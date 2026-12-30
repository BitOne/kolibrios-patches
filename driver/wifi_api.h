#ifndef WIFI_API_H
#define WIFI_API_H
#include <stdint.h>

#define WIFI_API_VERSION ((0x0100 << 16) | 0x0201)

enum { WIFI_VERSION = 0, WIFI_HOOK = 1, WIFI_STATUS = 2, WIFI_LOG = 3, WIFI_CONFIG = 4, WIFI_LIST = 5 };

struct wifi_status {
	uint32_t state;
	int32_t signal;
	uint32_t channel;
	uint32_t rate_500k;
	uint32_t tx_ok, tx_fail, tx_retry, rx_data;
	uint32_t irqs, stack_left;
	uint8_t bssid[6];
	uint8_t mac[6];
	uint8_t link;
	uint8_t configured;
	uint8_t pad[2];
	char ssid[36];
	char state_name[28];
	uint32_t load_permille, irqs_per_s, irq_causes, longest_us;
	char longest_in[12];
};

struct wifi_net {
	char ssid[33];
	int8_t signal;
	uint8_t channel;
	uint8_t security;
};

struct wifi_config {
	char ssid[33];
	char password[65];
};
#endif
