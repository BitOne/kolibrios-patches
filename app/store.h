#ifndef STORE_H
#define STORE_H
#include "kos.h"
#include "../driver/wifi_api.h"

#define STORE_PATH 64

struct __attribute__((packed)) file_request {
	uint32_t fn, pos, high, size;
	void *data;
	char zero;
	const char *name;
};

struct folder { uint32_t version, blocks, total, reserved[5]; struct { uint8_t info[40]; char name[264]; } e[32]; };

/** Do a file operation. Returns the KolibriOS error code, 0 is success. */
static int file(int fn, const char *name, void *data, int size)
{
	struct file_request f = { fn, 0, 0, size, data, 0, name };

	return sys(70, (int)&f, 0, 0, 0, 0);
}

static int file_exists(const char *folder, const char *name)
{
	char path[STORE_PATH + 16];
	uint8_t info[40];

	put(put(path, folder), name);
	return !file(5, path, info, 0);
}

/** List a folder. Returns the number of entries. */
static int list(const char *name, struct folder *f)
{
	int e;

	f->blocks = 0;
	e = file(1, name, f, 32);
	return (e && e != 6) || f->blocks > 32 ? 0 : (int)f->blocks;
}

/**
 * Call fn with the settings path of every place that KolibriOS starts from:
 * a folder with kolibri.img, or a disk that holds the system files. USB disks
 * come first. Stops when fn returns nonzero, and returns that value.
 */
static int each_place(int (*fn)(const char *path, void *arg), void *arg)
{
	static const char *const kinds[] = { "usbhd", "hd", "sd" }, *const folders[] = { "/", "/kolibri/", "/kolibrios/" };
	static struct folder disks, parts;
	char path[STORE_PATH], *o, *end;
	int k, d, p, i, r, n = list("/", &disks), m;

	for (k = 0; k < 3; k++)
		for (d = 0; d < n; d++) {
			const char *name = disks.e[d].name;

			for (i = 0; kinds[k][i] && (name[i] | 32) == kinds[k][i]; i++)
				;
			if (kinds[k][i] || len(name) > 10)
				continue;
			o = put(put(path, "/"), name);
			m = list(path, &parts);
			for (p = 0; p < m; p++) {
				if (len(parts.e[p].name) > 4)
					continue;
				end = put(put(o, "/"), parts.e[p].name);
				for (i = 0; i < 3; i++) {
					char *f = put(end, folders[i]);

					if (!file_exists(path, "kolibri.img") && (i || !file_exists(path, "kernel.mnt")))
						continue;
					put(f, "wifi.ini");
					r = fn(path, arg);
					if (r)
						return r;
				}
			}
		}
	return 0;
}

/** Copy the value of a "key=value" line. Returns 0 on success. */
static int value(const char *t, const char *key, char *out, int max)
{
	int i, n = len(key);

	while (*t) {
		for (i = 0; i < n && t[i] == key[i]; i++)
			;
		if (i == n && t[n] == '=') {
			t += n + 1;
			for (i = 0; t[i] && t[i] != '\r' && t[i] != '\n'; i++) {
				if (i == max - 1)
					return -1;
				out[i] = t[i];
			}
			out[i] = 0;
			return 0;
		}
		while (*t && *t++ != '\n')
			;
	}
	return -1;
}

struct store { struct wifi_config *cfg; char *card, *where; int found, failed; char text[256]; int size; };

static int load_one(const char *path, void *arg)
{
	struct store *s = arg;
	struct wifi_config c;
	int i, e;

	for (i = 0; i < (int)sizeof(s->text); i++)
		s->text[i] = 0;
	e = file(0, path, s->text, sizeof(s->text) - 1);
	if ((e && e != 6) || value(s->text, "ssid", c.ssid, sizeof(c.ssid)) || !c.ssid[0])
		return 0;
	if (value(s->text, "password", c.password, sizeof(c.password)))
		c.password[0] = 0;
	if (value(s->text, "card", s->card, 12))
		s->card[0] = 0;
	*s->cfg = c;
	put(s->where, path);
	return 1;
}

/** Overwrite the file in one place. With found set, only where it exists already. */
static int save_one(const char *path, void *arg)
{
	struct store *s = arg;

	if (s->found && !file_exists(path, ""))
		return 0;
	put(s->where, path);
	s->failed = file(2, path, s->text, s->size);
	return s->failed || !s->found;
}

static int find_one(const char *path, void *arg)
{
	(void)arg;
	return file_exists(path, "");
}

static int forget_one(const char *path, void *arg)
{
	struct store *s = arg;

	if (file_exists(path, "") && file(8, path, 0, 0))
		s->failed = 1;
	return 0;
}

/** Read the saved network. card gets the name of its driver or nothing, where the path of the file. Returns 0 on success. */
static int store_load(struct wifi_config *cfg, char card[12], char *where)
{
	static struct store s;

	s.cfg = cfg;
	s.card = card;
	s.where = where;
	card[0] = 0;
	where[0] = 0;
	return !each_place(load_one, &s);
}

/** Save the network everywhere it was saved before, or else on the first suitable disk. Returns 0 on success. */
static int store_save(const struct wifi_config *cfg, const char *card, char *where)
{
	static struct store s;
	char *o = put(put(s.text, "[wifi]\r\nssid="), cfg->ssid);

	o = put(put(put(o, "\r\npassword="), cfg->password), "\r\n");
	if (card[0])
		o = put(put(put(o, "card="), card), "\r\n");
	s.size = o - s.text;
	s.where = where;
	s.failed = 0;
	where[0] = 0;
	s.found = each_place(find_one, 0);
	each_place(save_one, &s);
	return s.failed || !where[0];
}

/** Delete the saved network from all disks. Returns 0 on success. */
static int store_forget(char *where)
{
	static struct store s;

	s.failed = 0;
	each_place(forget_one, &s);
	if (!s.failed)
		where[0] = 0;
	return s.failed;
}
#endif
