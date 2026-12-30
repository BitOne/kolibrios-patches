#include "kos.h"
#include "../driver/wifi_api.h"
#include "store.h"
#include "cards.h"

#define W 500
#define H 378
#define FONT 0x90000000
#define ROWS 6
#define LOG_ROWS 6

enum { B_CLOSE = 1, B_CONNECT, B_SHOW, B_SSID, B_PASS, B_KEEP, B_CARD, B_ROW = 20 };

static struct wifi_net nets[32];
static struct wifi_config cfg;
static struct wifi_status st;
static char logtext[4096], line[160], message[80];
static char saved[STORE_PATH];
static struct card cards[MAX_CARDS];
static int ncards, current, handle, count, field = 1, show, top, keep;
extern char params[256];

static void text(int x, int y, const char *s, int color)
{
	sys(4, x << 16 | y, FONT | color, (int)s, 0, 0);
}

static void rect(int x, int y, int w, int h, int color)
{
	sys(13, x << 16 | w, y << 16 | h, color, 0, 0);
}

static void button(int id, int x, int y, int w, int h, int color, const char *s)
{
	sys(8, x << 16 | (w - 1), y << 16 | (h - 1), id, color, 0);
	if (s)
		text(x + (w - len(s) * 8) / 2, y + (h - 14) / 2, s, 0xffffff);
}

/** Read the state, the networks and the log from the driver, strongest network first. */
/** Work with one of the cards. */
static void use_card(int i)
{
	current = i;
	handle = ncards ? cards[i].handle : -1;
	top = 0;
	message[0] = 0;
}

static void refresh(void)
{
	struct wifi_net t;
	int i, j;

	if (!ncards) {
		ncards = find_cards(cards);
		use_card(0);
	}
	if (ioctl(handle, WIFI_STATUS, 0, 0, &st, sizeof(st)))
		st.state_name[0] = 0;
	count = ioctl(handle, WIFI_LIST, 0, 0, nets, sizeof(nets));
	if (count < 0 || count > 32)
		count = 0;
	for (i = 1; i < count; i++)
		for (j = i; j && nets[j].signal > nets[j - 1].signal; j--) {
			t = nets[j];
			nets[j] = nets[j - 1];
			nets[j - 1] = t;
		}
	logtext[0] = 0;
	ioctl(handle, WIFI_LOG, 0, 0, logtext, sizeof(logtext));
}

static const char *security(int s)
{
	return s == 0 ? "open" : s == 1 ? "WPA2" : "not supported";
}

static void draw_field(int id, int y, const char *name, const char *value, int hide)
{
	char b[70];
	int i, n = len(value), from = n > 34 ? n - 34 : 0;

	text(10, y + 4, name, 0);
	sys(8, 90 << 16 | 289, y << 16 | 23, id | 0x40000000, 0, 0);
	rect(90, y, 290, 24, field == id - B_SSID ? 0x2060c0 : 0x909090);
	rect(91, y + 1, 288, 22, 0xffffff);
	for (i = 0; value[from + i]; i++)
		b[i] = hide ? '*' : value[from + i];
	if (field == id - B_SSID)
		b[i++] = '_';
	b[i] = 0;
	text(96, y + 4, b, 0);
}

/** Draw the last lines of the driver log. */
static void draw_log(int y)
{
	int n = len(logtext), start = n, lines = 0, i, k;

	while (start > 0 && lines <= LOG_ROWS)
		if (logtext[--start] == '\n' && start != n - 1 && ++lines == LOG_ROWS) {
			start++;
			break;
		}
	for (i = 0; i < LOG_ROWS && start < n; i++) {
		for (k = 0; start < n && logtext[start] != '\n'; start++)
			if (k < 80)
				line[k++] = logtext[start];
		start++;
		line[k] = 0;
		sys(4, 10 << 16 | (y + i * 11), 0x80000000 | 0x404040, (int)line, 0, 0);
	}
}

/** Show how much of the processor the driver uses. */
static void draw_load(int y)
{
	char *o = num(put(line, "driver load "), st.load_permille / 10);

	o = num(put(o, "%, interrupts/s "), st.irqs_per_s);
	o = num(put(o, " cause "), st.irq_causes);
	o = num(put(o, ", longest "), st.longest_us / 1000);
	put(put(o, " ms in "), st.longest_in);
	sys(4, 10 << 16 | y, 0x80000000 | 0x404040, (int)line, 0, 0);
}

static void draw(void)
{
	int skin = sys(48, 4, 0, 0, 0, 0), i, y;
	char *o;

	sys(12, 1, 0, 0, 0, 0);
	sys(0, 60 << 16 | (W + 9), 10 << 16 | (H + skin + 4), 0x34e8e8e8, 0, (int)"Wifi");
	o = put(line, st.state_name[0] ? st.state_name : "no wifi card found");
	if (st.link) {
		o = put(put(o, " to "), st.ssid);
		o = put(num(put(o, ", signal "), st.signal), " dBm");
	}
	text(10, 8, line, st.link ? 0x007000 : 0xa04000);
	if (ncards > 1)
		button(B_CARD, 390, 4, 100, 22, 0x606060, cards[current].driver);
	for (i = 0; i < ROWS && top + i < count; i++) {
		struct wifi_net *n = &nets[top + i];

		y = 32 + i * 22;
		sys(8, 10 << 16 | (W - 21), y << 16 | 20, (B_ROW + i) | 0x40000000, 0, 0);
		rect(10, y, W - 20, 21, 0xffffff);
		text(16, y + 3, n->ssid[0] ? n->ssid : "(hidden)", 0);
		put(num(line, n->signal), " dBm");
		text(300, y + 3, line, 0x606060);
		text(376, y + 3, security(n->security), n->security > 1 ? 0xb00000 : 0x606060);
	}
	if (!count && ncards)
		text(16, 35, "Looking for networks...", 0x606060);
	draw_field(B_SSID, 172, "Network", cfg.ssid, 0);
	draw_field(B_PASS, 204, "Password", cfg.password, !show);
	button(B_SHOW, 390, 204, 100, 24, 0x808080, show ? "Hide" : "Show");
	button(B_CONNECT, 390, 172, 100, 24, 0x2060c0, "Connect");
	sys(8, 90 << 16 | 289, 234 << 16 | 19, B_KEEP | 0x40000000, 0, 0);
	rect(90, 236, 16, 16, 0x606060);
	rect(91, 237, 14, 14, 0xffffff);
	if (keep)
		rect(94, 240, 8, 8, 0x2060c0);
	text(114, 237, "Remember on this disk", 0);
	text(10, 256, message, 0xa00000);
	if (saved[0])
		put(put(line, "Saved as plain text in "), saved);
	else
		put(line, keep && !message[0] ? "Press Connect to save." : "Not saved, kept until power off.");
	text(10, 272, line, 0x404040);
	draw_log(292);
	if (st.irqs_per_s || st.longest_us)
		draw_load(362);
	sys(12, 2, 0, 0, 0, 0);
}

/** Tell if the window shows old information. Small changes of the signal wait up to 5 seconds. */
static int outdated(void)
{
	static unsigned last;
	static int age;
	unsigned sum = st.link + count * 2;
	const char *s;

	for (s = logtext; *s; s++)
		sum = sum * 31 + *s;
	for (s = st.state_name; *s; s++)
		sum = sum * 31 + *s;
	if (sum == last && ++age < 5)
		return 0;
	last = sum;
	age = 0;
	return 1;
}

static void connect(void)
{
	int n = len(cfg.password);

	message[0] = 0;
	if (!cfg.ssid[0])
		put(message, "Choose a network or type its name.");
	else if (n && n < 8)
		put(message, "The password must have 8 to 63 characters.");
	else if (ioctl(handle, WIFI_CONFIG, &cfg, sizeof(cfg), 0, 0))
		put(message, "The driver did not accept the settings.");
	else if (keep && store_save(&cfg, ncards > 1 ? cards[current].driver : "", saved))
		put(message, saved[0] ? "Connecting, but the disk could not be written." :
			"Connecting, but no disk with kolibri.img was found.");
}

static void key(int c)
{
	char *s = field ? cfg.password : cfg.ssid;
	int n = len(s), max = field ? 63 : 32;

	if (c == 13)
		connect();
	else if (c == 9)
		field = !field;
	else if (c == 8 && n)
		s[n - 1] = 0;
	else if (c >= 32 && c < 127 && n < max) {
		s[n] = c;
		s[n + 1] = 0;
	} else if (c == 178 && top)
		top--;
	else if (c == 177 && top + ROWS < count)
		top++;
}

static void press(int id)
{
	if (id == B_CLOSE)
		sys(-1, 0, 0, 0, 0, 0);
	else if (id == B_CONNECT)
		connect();
	else if (id == B_CARD)
		use_card((current + 1) % ncards);
	else if (id == B_SHOW)
		show = !show;
	else if (id == B_KEEP) {
		message[0] = 0;
		keep = !keep;
		if (!keep && store_forget(saved)) {
			put(message, "The file could not be deleted.");
			keep = 1;
		}
	} else if (id == B_SSID || id == B_PASS)
		field = id - B_SSID;
	else if (id >= B_ROW && id < B_ROW + ROWS && top + id - B_ROW < count) {
		put(cfg.ssid, nets[top + id - B_ROW].ssid);
		field = 1;
	}
}

/** Number of the card with this driver, or 0. */
static int card_named(const char *name)
{
	int i, k;

	for (i = 0; i < ncards; i++) {
		for (k = 0; name[k] && name[k] == cards[i].driver[k]; k++)
			;
		if (name[0] && name[k] == cards[i].driver[k])
			return i;
	}
	return 0;
}

/** Give the saved network to the driver. The disk can show up some time after the system starts. */
static void start_saved(void)
{
	char wanted[12];
	int i;

	for (i = 0; i < 60; i++) {
		sys(5, 100, 0, 0, 0, 0);
		if (store_load(&cfg, wanted, saved))
			continue;
		ncards = find_cards(cards);
		if (!ncards)
			continue;
		use_card(card_named(wanted));
		put(put(put(line, "WIFI: using "), saved), "\n");
		board(line);
		ioctl(handle, WIFI_CONFIG, &cfg, sizeof(cfg), 0, 0);
		return;
	}
}

void main(void)
{
	char wanted[12];
	int e, k;

	if (params[0] == 'a') {
		start_saved();
		return;
	}
	ncards = find_cards(cards);
	if (!store_load(&cfg, wanted, saved))
		keep = 1;
	use_card(card_named(wanted));
	refresh();
	if (!keep && st.configured)
		put(cfg.ssid, st.ssid);
	draw();
	for (;;) {
		e = sys(23, 100, 0, 0, 0, 0);
		if (e == 2)
			while (!((k = sys(2, 0, 0, 0, 0, 0)) & 0xff))
				key(k >> 8 & 0xff);
		else if (e == 3)
			press(sys(17, 0, 0, 0, 0, 0) >> 8);
		refresh();
		if (outdated() || e)
			draw();
	}
}
