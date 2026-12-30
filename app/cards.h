#ifndef CARDS_H
#define CARDS_H
#include "kos.h"
#include "store.h"
#include "../driver/wifi_api.h"

#define MAX_CARDS 4
#define CARD_FILE "/sys/settings/wifidrv.ini"

struct card { char driver[12]; int handle; };

/** Read 4 bytes of the PCI settings of a device. */
static unsigned pci_read(int bus, int devfn, int reg)
{
	return sys(62, 6 | bus << 8, reg | devfn << 8, 0, 0, 0);
}

/** Append a 16 bit number as 4 hexadecimal digits. Returns the new end. */
static char *hex16(char *o, unsigned v)
{
	int i;

	for (i = 12; i >= 0; i -= 4)
		*o++ = "0123456789abcdef"[v >> i & 15];
	*o = 0;
	return o;
}

/** Tell if a driver speaks our language and runs a card. */
static int card_works(int handle)
{
	struct wifi_status st;
	uint32_t version = 0;

	return !ioctl(handle, WIFI_VERSION, 0, 0, &version, 4) && version >> 16 == WIFI_API_VERSION >> 16 &&
	       !ioctl(handle, WIFI_STATUS, 0, 0, &st, sizeof(st));
}

/**
 * Find the wifi cards of this computer. CARD_FILE names the driver of each known card in lines like
 * "168c:001c=ATH5K". The driver is loaded and started if the system has not done it. Only one card per
 * driver is supported. Returns the number of cards that work.
 */
static int find_cards(struct card *cards)
{
	static char text[2048];
	int bus, devfn, last, i, n = 0;
	unsigned id;

	for (i = 0; i < (int)sizeof(text); i++)
		text[i] = 0;
	i = file(0, CARD_FILE, text, sizeof(text) - 1);
	if (i && i != 6)
		return 0;
	sys(21, 12, 1, 0, 0, 0);
	last = sys(62, 1, 0, 0, 0, 0) & 0xff;
	if (last == 0xff)
		return 0;
	for (bus = 0; bus <= last; bus++)
		for (devfn = 0; devfn < 256 && n < MAX_CARDS; devfn++) {
			struct card *c = &cards[n];
			uint8_t where[3] = { 1, bus, devfn };
			char name[12];

			id = pci_read(bus, devfn, 0);
			if (id == 0xffffffff || !id)
				continue;
			hex16(put(hex16(name, id & 0xffff), ":"), id >> 16);
			if (value(text, name, c->driver, sizeof(c->driver)))
				continue;
			for (i = 0; i < n && cards[i].handle != driver(c->driver); i++)
				;
			if (i < n)
				continue;
			c->handle = driver(c->driver);
			if (!c->handle || c->handle == -1)
				continue;
			if (!card_works(c->handle))
				ioctl(c->handle, WIFI_HOOK, where, sizeof(where), 0, 0);
			n += card_works(c->handle);
		}
	return n;
}
#endif
