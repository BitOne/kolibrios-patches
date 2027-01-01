#include "core.h"
#include "wifi_api.h"

#define IMP(name) extern void *_imp__##name __asm__("__imp__" #name)
IMP(RegService); IMP(KernelAlloc); IMP(KernelFree); IMP(MapIoMem); IMP(GetPgAddr);
IMP(PciRead8); IMP(PciRead16); IMP(PciRead32); IMP(PciWrite8); IMP(PciWrite16);
IMP(AttachIntHandler); IMP(CreateThread); IMP(CreateEvent); IMP(RaiseEvent); IMP(WaitEventTimeout);
IMP(GetTimerTicks); IMP(GetCpuFreq); IMP(LoadFile); IMP(SysMsgBoardStr);
IMP(NetRegDev); IMP(NetLinkChanged); IMP(EthInput); IMP(NetAlloc); IMP(NetFree); IMP(NetPtrToNum);

#define STDCALL __attribute__((stdcall))
#define NQUEUE 128
#define ARENA 65536
#define LOG_SIZE 8192
#define CONFIG_FILE "/sys/settings/wifi.ini"

struct kregs { u32 eax, ebx, ecx, edx, esi, edi; };
int kcall(void *fn, struct kregs *r, int nargs, const u32 *args);
void keth_input(void *fn, void *buffer);
void transmit_entry(void);
void thread_entry(void);
extern u8 thread_stack[];

struct net_buff { void *next, *prev, *device; u32 type, length, offset; u8 data[]; };
u32 net_transmit(struct net_buff *b);

struct ioctl { u32 handle, code; void *in; u32 in_size; void *out; u32 out_size; };

struct net_device netdev;
struct sta sta;
struct pci_dev pdev;
volatile u8 need_reset;
static struct net_buff *volatile queue[NQUEUE];
static volatile u32 q_head, q_tail;
static u8 arena[ARENA] __aligned(16);
static u32 arena_used;
static u32 tsc_per_us = 1000;
static u32 bus, devfn, irq_line, t_reset;
static volatile u32 irq_count;
static u32 ev_handle, ev_uid;
static volatile u8 ev_ready, hooked, config_pending;
static struct wifi_config pending;
static struct { char magic[8]; u32 total; char text[LOG_SIZE]; } logbuf = { "WIFILOG", 0, "" };
static char line[256];
static const char *const stage_name[] = { "reset", "interrupt", "receive", "send", "timers", "calibrate" };
static struct {
	u64 mark, busy, window, stage;
	u32 tick, used, ev, uid, window_irqs, tick_irqs, slow_logs;
	u32 load, irq_rate, causes, longest;
	u8 on, longest_in;
} cpu;
static int line_len;

void *memcpy(void *d, const void *s, size_t n)
{
	void *r = d;
	size_t words = n >> 2;

	n &= 3;
	__asm__ __volatile__("rep movsl" : "+D"(d), "+S"(s), "+c"(words) : : "memory");
	__asm__ __volatile__("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
	return r;
}

void *memset(void *d, int c, size_t n)
{
	void *r = d;
	__asm__ __volatile__("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
	return r;
}

void *memmove(void *d, const void *s, size_t n)
{
	u8 *a = d;
	const u8 *b = s;

	if (a <= b || a >= b + n)
		return memcpy(d, s, n);
	a += n - 1;
	b += n - 1;
	__asm__ __volatile__("std; rep movsb; cld" : "+D"(a), "+S"(b), "+c"(n) : : "memory");
	return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
	const u8 *x = a, *y = b;

	for (; n; n--, x++, y++)
		if (*x != *y)
			return *x - *y;
	return 0;
}

size_t strlen(const char *s)
{
	const volatile char *p = s;

	while (*p)
		p++;
	return p - s;
}

/** Insertion sort. The hardware layer only sorts a few entries. */
void sort(void *base, size_t num, size_t size, int (*cmp)(const void *, const void *), void *swap_fn)
{
	u8 *b = base, tmp[64];
	size_t i, j;

	(void)swap_fn;
	if (size > sizeof(tmp))
		return;
	for (i = 1; i < num; i++)
		for (j = i; j && cmp(b + (j - 1) * size, b + j * size) > 0; j--) {
			memcpy(tmp, b + j * size, size);
			memcpy(b + j * size, b + (j - 1) * size, size);
			memcpy(b + (j - 1) * size, tmp, size);
		}
}

u64 rdtsc(void)
{
	u32 lo, hi;

	__asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
	return (u64)hi << 32 | lo;
}

/** System clock, 100 ticks per second. */
static u32 ticks(void)
{
	struct kregs r = { 0 };

	return kcall(_imp__GetTimerTicks, &r, 0, NULL);
}

/** Add the time the driver thread has run since the last call to its accounts. */
static void cpu_account(void)
{
	u64 now = rdtsc();
	u32 d = now - cpu.mark, t = ticks();

	cpu.mark = now;
	cpu.busy += d;
	cpu.used = t == cpu.tick ? cpu.used + d : d;
	cpu.tick = t;
}

/**
 * Let programs run once the driver has used half of a clock tick. The kernel gives drivers
 * the highest priority, so without this the mouse and the windows stop while the driver works.
 */
void breathe(void)
{
	struct kregs r = { .eax = cpu.ev, .ebx = cpu.uid, .ecx = 1 };

	if (!cpu.on)
		return;
	cpu_account();
	if (cpu.used < 5000 * tsc_per_us)
		return;
	kcall(_imp__WaitEventTimeout, &r, 0, NULL);
	cpu.mark = rdtsc();
	cpu.used = 0;
	cpu.tick = ticks();
}

/** Wait at least this long. Long waits are shared with programs. */
void udelay(unsigned int us)
{
	u64 end = rdtsc() + (u64)us * tsc_per_us;

	while (rdtsc() < end)
		__asm__ __volatile__("pause");
	breathe();
}

/** Take zeroed memory from a fixed area. It is never given back. */
void *drv_zalloc(size_t n)
{
	void *p = arena + arena_used;

	n = (n + 15) & ~15u;
	if (arena_used + n > ARENA)
		return NULL;
	arena_used += n;
	return p;
}

static void log_char(char c)
{
	struct kregs r = { 0 };

	logbuf.text[logbuf.total++ % LOG_SIZE] = c;
	if (line_len < (int)sizeof(line) - 2)
		line[line_len++] = c;
	if (c != '\n')
		return;
	line[line_len] = 0;
	line_len = 0;
	r.esi = (u32)line;
	kcall(_imp__SysMsgBoardStr, &r, 0, NULL);
}

static void log_num(u32 v, int base, int neg, int width, int zero)
{
	char t[12];
	int n = 0;

	do {
		t[n++] = "0123456789abcdef"[v % base];
		v /= base;
	} while (v);
	if (neg)
		t[n++] = '-';
	for (; width > n; width--)
		log_char(zero ? '0' : ' ');
	while (n)
		log_char(t[--n]);
}

void drv_vlog(const char *f, va_list ap)
{
	int width, zero, prec;
	const char *s;
	s32 v;

	for (; *f; f++) {
		if (*f != '%') {
			log_char(*f);
			continue;
		}
		f++;
		zero = *f == '0';
		width = 0;
		prec = -1;
		while (*f >= '0' && *f <= '9')
			width = width * 10 + *f++ - '0';
		if (*f == '.') {
			f++;
			if (*f == '*') {
				prec = va_arg(ap, int);
				f++;
			}
		}
		while (*f == 'l' || *f == 'h')
			f++;
		switch (*f) {
		case 'd':
		case 'i':
			v = va_arg(ap, int);
			log_num(v < 0 ? -(u32)v : (u32)v, 10, v < 0, width, zero);
			break;
		case 'u':
			log_num(va_arg(ap, u32), 10, 0, width, zero);
			break;
		case 'x':
		case 'X':
			log_num(va_arg(ap, u32), 16, 0, width, zero);
			break;
		case 'c':
			log_char(va_arg(ap, int));
			break;
		case 's':
			s = va_arg(ap, const char *);
			for (; s && *s && prec; s++, prec--)
				log_char(*s);
			break;
		default:
			log_char(*f);
		}
	}
}

/** Add text to the driver log and to the system debug board. */
void drv_log(const char *f, ...)
{
	va_list ap;

	va_start(ap, f);
	if (!line_len) {
		log_char('w'); log_char('i'); log_char('f'); log_char('i'); log_char(':'); log_char(' ');
	}
	drv_vlog(f, ap);
	va_end(ap);
}

static void sta_log(void *ctx, const char *f, ...)
{
	va_list ap;

	(void)ctx;
	va_start(ap, f);
	drv_log("%s", "");
	drv_vlog(f, ap);
	va_end(ap);
}

static u32 k1(void *fn, u32 a)
{
	struct kregs r = { 0 };
	return kcall(fn, &r, 1, &a);
}

static u32 k3(void *fn, u32 a, u32 b, u32 c)
{
	struct kregs r = { 0 };
	u32 args[3] = { a, b, c };
	return kcall(fn, &r, 3, args);
}

u32 pci8(u32 reg) { return k3(_imp__PciRead8, bus, devfn, reg) & 0xff; }
u32 pci16(u32 reg) { return k3(_imp__PciRead16, bus, devfn, reg) & 0xffff; }
u32 pci32(u32 reg) { return k3(_imp__PciRead32, bus, devfn, reg); }

u32 now_ms(void)
{
	struct kregs r = { 0 };
	return kcall(_imp__GetTimerTicks, &r, 0, NULL) * 10;
}

static void pci_write(void *fn, u32 reg, u32 v)
{
	struct kregs r = { 0 };
	u32 args[4] = { bus, devfn, reg, v };
	kcall(fn, &r, 4, args);
}

void pci_set8(u32 reg, u32 v) { pci_write(_imp__PciWrite8, reg, v); }
void pci_set16(u32 reg, u32 v) { pci_write(_imp__PciWrite16, reg, v); }

/** Make the registers of the card visible to the driver. */
void *map_registers(u32 address, u32 size)
{
	return (void *)k3(_imp__MapIoMem, address, size, 0x1b);
}

/** Take zeroed pages that the card can read and write. They are never given back. */
void *dma_pages(int n)
{
	void *p = (void *)k1(_imp__KernelAlloc, n * 4096);

	if (p)
		memset(p, 0, n * 4096);
	return p;
}

/** Address of a page as the card sees it. */
u32 dma_address(const void *page)
{
	struct kregs r = { .eax = (u32)page };

	return kcall(_imp__GetPgAddr, &r, 0, NULL) & ~0xfffu;
}

/** Length of the header of an 802.11 frame. */
int frame_hdr_len(const u8 *f)
{
	int n = 24;

	if ((f[0] & 0x0c) == 0x08) {
		if ((f[1] & 3) == 3)
			n += 6;
		if (f[0] & 0x80)
			n += 2;
	}
	return n;
}

/** Hand a received packet to the KolibriOS network stack. */
static void sta_deliver(void *ctx, const u8 *eth, int len)
{
	struct net_buff *b;

	(void)ctx;
	if (len > 1514)
		return;
	b = (void *)k1(_imp__NetAlloc, len + sizeof(*b));
	if (!b) {
		netdev.rx_ovr++;
		return;
	}
	b->device = &netdev;
	b->type = 1;
	b->length = len;
	b->offset = sizeof(*b);
	memcpy(b->data, eth, len);
	netdev.packets_rx++;
	netdev.bytes_rx += len;
	keth_input(_imp__EthInput, b);
}

static void sta_link(void *ctx, int up)
{
	struct kregs r = { .ebx = (u32)&netdev };

	(void)ctx;
	netdev.link_state = up ? 0x0a : 0;
	kcall(_imp__NetLinkChanged, &r, 0, NULL);
}

/**
 * Called by the network stack to send a packet. Only queues it for the driver thread.
 * A packet that does not fit is dropped without an error, as if it was lost on air: TCP
 * sends it again, but the stack leaves a connection stuck after an error.
 */
u32 net_transmit(struct net_buff *b)
{
	struct kregs r = { 0 };
	u32 f = compat_irq_save(), n = q_head;
	int full = n - q_tail >= NQUEUE;

	if (!full) {
		queue[n % NQUEUE] = b;
		q_head = n + 1;
	}
	compat_irq_restore(f);
	if (full) {
		netdev.tx_ovr++;
		k1(_imp__NetFree, (u32)b);
		return 0;
	}
	if (ev_ready) {
		r.eax = ev_handle;
		r.ebx = ev_uid;
		kcall(_imp__RaiseEvent, &r, 0, NULL);
	}
	return 0;
}

static void net_nop(void) { }

static void queue_run(void)
{
	struct net_buff *b;

	while (q_tail != q_head && card.room()) {
		b = queue[q_tail % NQUEUE];
		q_tail++;
		if (sta_tx_eth(&sta, (u8 *)b + b->offset, b->length)) {
			netdev.tx_drop++;
		} else {
			netdev.packets_tx++;
			netdev.bytes_tx += b->length;
		}
		k1(_imp__NetFree, (u32)b);
		breathe();
	}
}

/** Interrupt handler: silence the card and wake the driver thread. */
static int isr(void *data)
{
	struct kregs r = { 0 };

	(void)data;
	if (!card.irq())
		return 0;
	irq_count++;
	if (!ev_ready)
		return 1;
	r.eax = ev_handle;
	r.ebx = ev_uid;
	kcall(_imp__RaiseEvent, &r, 0, NULL);
	return 1;
}

/** Close the accounts of one part of the driver loop. */
static void stage_end(int stage)
{
	u32 us;

	cpu_account();
	us = (u32)(cpu.busy - cpu.stage) / tsc_per_us;
	cpu.stage = cpu.busy;
	if (us > cpu.longest) {
		cpu.longest = us;
		cpu.longest_in = stage;
	}
	if (us > 50000 && cpu.slow_logs++ < 10)
		drv_log("slow: %s took %d ms\n", stage_name[stage], us / 1000);
}

/** Once per second, work out the share of the processor used and the interrupt rate. */
static void cpu_report(void)
{
	u64 now = rdtsc();
	u32 ms = (u32)((now - cpu.window) >> 10) / (tsc_per_us * 1000 >> 10);

	if (ms < 1000)
		return;
	cpu.load = (u32)(cpu.busy >> 10) / (tsc_per_us * ms >> 10);
	cpu.irq_rate = (irq_count - cpu.window_irqs) * 1000 / ms;
	cpu.window = now;
	cpu.window_irqs = irq_count;
	cpu.busy = cpu.stage = 0;
}

/** Copy the value of key from the text of an ini file. Returns its length or -1. */
static int ini_get(const char *t, int n, const char *key, char *out, int max)
{
	int k = strlen(key), i = 0, len = 0;

	while (i < n) {
		while (i < n && (t[i] == ' ' || t[i] == '\t'))
			i++;
		if (n - i > k && !memcmp(t + i, key, k)) {
			i += k;
			while (i < n && t[i] == ' ')
				i++;
			if (i < n && t[i] == '=') {
				i++;
				while (i < n && t[i] == ' ')
					i++;
				while (i < n && t[i] != '\r' && t[i] != '\n') {
					if (len >= max - 1)
						return -1;
					out[len++] = t[i++];
				}
				out[len] = 0;
				return len;
			}
		}
		while (i < n && t[i] != '\n')
			i++;
		i++;
	}
	return -1;
}

static void load_config(void)
{
	struct kregs r = { 0 };
	struct wifi_config c;
	char only[12];
	u32 name = (u32)CONFIG_FILE;
	char *text = (char *)kcall(_imp__LoadFile, &r, 1, &name);
	int n = r.ebx;

	if (!text) {
		drv_log("no " CONFIG_FILE ", scanning only\n");
		return;
	}
	memset(&c, 0, sizeof(c));
	if (ini_get(text, n, "ssid", c.ssid, sizeof(c.ssid)) < 1) {
		drv_log("no network name in " CONFIG_FILE ", scanning only\n");
	} else if (ini_get(text, n, "card", only, sizeof(only)) > 0 && (strlen(only) != strlen(card.service) || memcmp(only, card.service, strlen(only)))) {
		drv_log("the saved network is for %s\n", only);
	} else {
		if (ini_get(text, n, "password", c.password, sizeof(c.password)) < 0)
			c.password[0] = 0;
		pending = c;
		config_pending = 1;
	}
	memset(text, 0, n);
	k1(_imp__KernelFree, (u32)text);
}

static void apply_config(void)
{
	struct wifi_config c = pending;

	memset(&pending, 0, sizeof(pending));
	config_pending = 0;
	if (sta_config(&sta, (u8 *)c.ssid, strlen(c.ssid), c.password))
		drv_log("the network name or password is not valid: a password has 8 to 63 characters\n");
	else
		drv_log("looking for %s\n", c.ssid);
	memset(&c, 0, sizeof(c));
}

/** The driver thread. All card access after start-up happens here. */
void thread_main(void)
{
	struct kregs r = { .ecx = 0x80000000 };
	u32 t, tick = 0;
	u64 e;

	kcall(_imp__CreateEvent, &r, 0, NULL);
	ev_handle = r.eax;
	ev_uid = r.edx;
	r = (struct kregs){ .ecx = 0x80000000 };
	kcall(_imp__CreateEvent, &r, 0, NULL);
	cpu.ev = r.eax;
	cpu.uid = r.edx;
	cpu.mark = cpu.window = rdtsc();
	cpu.on = cpu.ev != 0;
	load_config();
	sta.now = now_ms();
	sta_survey(&sta);
	ev_ready = 1;
	for (;;) {
		r = (struct kregs){ .eax = ev_handle, .ebx = ev_uid, .ecx = 1 };
		cpu_account();
		kcall(_imp__WaitEventTimeout, &r, 0, NULL);
		cpu.mark = rdtsc();
		if (ticks() != tick) {
			tick = ticks();
			cpu.tick_irqs = irq_count;
		}
		cpu_report();
		breathe();
		t = now_ms();
		sta.now = t;
		e = rdtsc();
		if (sta.state != STA_RUN)
			sta_entropy(&sta, &e, 8);
		if (need_reset && t - t_reset > 200) {
			t_reset = t;
			card.reset();
		}
		if (config_pending)
			apply_config();
		stage_end(0);
		if (!need_reset) {
			cpu.causes |= card.events();
			stage_end(1);
			card.receive();
			stage_end(2);
			queue_run();
			stage_end(3);
			sta_tick(&sta, t);
			stage_end(4);
			if (card.calibrate && sta.state != STA_SCAN)
				card.calibrate(t);
			stage_end(5);
		}
		if (!need_reset && irq_count - cpu.tick_irqs < 8)
			card.irq_on();
	}
}

/** Start the card and the 802.11 code. */
static int start_card(void)
{
	struct sta_ops ops = {
		.tx = card.tx, .set_channel = card.set_channel, .set_bss = card.set_bss,
		.deliver = sta_deliver, .link = sta_link, .log = sta_log,
	};
	struct kregs r = { 0 };
	u64 seed[2];
	u8 mac[6];
	int ret;

	kcall(_imp__GetCpuFreq, &r, 0, NULL);
	tsc_per_us = (u32)(((u64)r.edx << 32 | r.eax) / 1000000) + 1;
	irq_line = pci8(0x3c);
	drv_log("chip %x at %x, irq %d\n", pci32(0), pci32(0x10) & ~0xfu, irq_line);
	ret = card.attach(mac);
	if (ret)
		return ret;
	sta_init(&sta, &ops, mac);
	seed[0] = rdtsc();
	seed[1] = now_ms();
	sta_entropy(&sta, seed, sizeof(seed));
	memcpy(netdev.mac, mac, 6);
	return 0;
}

/** Start the card at a PCI address, or find its network device if it runs already. */
static u32 hook(const u8 *in)
{
	static u8 started;
	struct kregs r;
	u32 arg[3];
	int ret;

	if (hooked) {
		if (in[1] != bus || in[2] != devfn)
			return -1;
		r = (struct kregs){ .ebx = (u32)&netdev };
		kcall(_imp__NetPtrToNum, &r, 0, NULL);
		return r.edi;
	}
	if (started)
		return -1;
	started = 1;
	bus = in[1];
	devfn = in[2];
	ret = start_card();
	if (ret) {
		drv_log("cannot start the card (%d)\n", ret);
		return -1;
	}
	netdev.type = 1;
	netdev.mtu = 1500;
	netdev.name = card.name;
	netdev.unload = net_nop;
	netdev.reset = net_nop;
	netdev.transmit = transmit_entry;
	arg[0] = irq_line;
	arg[1] = (u32)isr;
	arg[2] = 0;
	r = (struct kregs){ 0 };
	if (!irq_line || irq_line == 0xff || !kcall(_imp__AttachIntHandler, &r, 3, arg))
		drv_log("no interrupt, polling instead\n");
	hooked = 1;
	r = (struct kregs){ .ebx = (u32)&netdev };
	ret = kcall(_imp__NetRegDev, &r, 0, NULL);
	r = (struct kregs){ .ebx = 1, .ecx = (u32)thread_entry };
	kcall(_imp__CreateThread, &r, 0, NULL);
	return ret;
}

static u32 get_status(struct ioctl *c)
{
	struct wifi_status *s = c->out;
	int i;

	if (c->out_size < sizeof(*s))
		return -1;
	memset(s, 0, sizeof(*s));
	s->state = sta.state;
	s->signal = sta.cur.rssi;
	s->channel = sta.cur.chan;
	s->rate_500k = sta.nladder ? sta_rate_500k[sta.ladder[sta.rate_pos]] : 0;
	s->tx_ok = sta.st.tx_ok;
	s->tx_fail = sta.st.tx_fail;
	s->tx_retry = sta.st.tx_retry;
	s->rx_data = sta.st.rx_data;
	s->irqs = irq_count;
	for (i = 0; i < 32768 && !thread_stack[i]; i++)
		;
	s->stack_left = i;
	memcpy(s->bssid, sta.cur.bssid, 6);
	memcpy(s->mac, sta.mac, 6);
	s->link = sta.link_up;
	s->configured = sta.have_cfg;
	memcpy(s->ssid, sta.ssid, sta.ssid_len);
	s->load_permille = cpu.load;
	s->irqs_per_s = cpu.irq_rate;
	s->irq_causes = cpu.causes;
	s->longest_us = cpu.longest;
	memcpy(s->longest_in, stage_name[cpu.longest_in], strlen(stage_name[cpu.longest_in]));
	memcpy(s->state_name, sta_state_name(&sta), strlen(sta_state_name(&sta)));
	return 0;
}

static u32 get_log(struct ioctl *c)
{
	u32 total = logbuf.total, n = min(total, (u32)LOG_SIZE), i;
	char *o = c->out;

	if (!c->out_size)
		return -1;
	n = min(n, c->out_size - 1);
	for (i = 0; i < n; i++)
		o[i] = logbuf.text[(total - n + i) % LOG_SIZE];
	o[n] = 0;
	return n;
}

static u32 get_list(struct ioctl *c)
{
	struct wifi_net *o = c->out;
	u32 max_n = c->out_size / sizeof(*o), n = 0, i;

	for (i = 0; i < STA_MAX_BSS && n < max_n; i++) {
		struct sta_bss *b = &sta.bss[i];

		if (!b->beacon_int || (sta.state == STA_SCAN && sta.now - b->seen > 15000))
			continue;
		memset(&o[n], 0, sizeof(*o));
		memcpy(o[n].ssid, b->ssid, b->ssid_len);
		o[n].signal = b->rssi;
		o[n].channel = b->chan;
		o[n].security = b->sec;
		n++;
	}
	return n;
}

/** Entry point for requests from programs and from the network set-up tool. */
static u32 STDCALL service(struct ioctl *c)
{
	const struct wifi_config *cfg = c->in;

	switch (c->code) {
	case WIFI_VERSION:
		if (c->out_size < 4)
			return -1;
		*(u32 *)c->out = WIFI_API_VERSION;
		return 0;
	case WIFI_HOOK:
		return c->in_size >= 3 && *(u8 *)c->in == 1 ? hook(c->in) : (u32)-1;
	case WIFI_LOG:
		return get_log(c);
	case WIFI_STATUS:
		return hooked ? get_status(c) : (u32)-1;
	case WIFI_LIST:
		return hooked ? get_list(c) : (u32)-1;
	case WIFI_CONFIG:
		if (!hooked || config_pending || c->in_size < sizeof(*cfg) || !cfg->ssid[0])
			return -1;
		memcpy(&pending, cfg, sizeof(pending));
		pending.ssid[32] = 0;
		pending.password[64] = 0;
		config_pending = 1;
		return 0;
	}
	return -1;
}

/** Called by the kernel when the driver is loaded. */
u32 drvEntry(int action, char *cmdline)
{
	struct kregs r = { 0 };
	u32 args[2] = { (u32)card.service, (u32)service };

	(void)cmdline;
	return action == 1 ? (u32)kcall(_imp__RegService, &r, 2, args) : 0;
}
