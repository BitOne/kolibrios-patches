#include "kos.h"
#include "../driver/wifi_api.h"

static uint8_t buf[3 << 20];
static struct wifi_status st;

/** Open a TCP connection to a host on the test network. Returns the socket or -1. */
static int dial_host(int host, int port)
{
	uint8_t a[18] = { 2, 0, port >> 8, port, 192, 168, 77, host };
	int s = sys(75, 0, 2, 1, 0, 0);

	if (s == -1)
		return -1;
	if (sys(75, 4, s, (int)a, 18, 0) != -1)
		return s;
	sys(75, 1, s, 0, 0, 0);
	return -1;
}

/** Open a TCP connection to the test access point. Returns the socket or -1. */
static int dial(int port)
{
	return dial_host(1, port);
}

/** Have connections refused and time out, wait until the kernel's connect timer has passed, then check that TCP still works. */
static void refused(void)
{
	char msg[128], *o;
	int i, s, t0, t1, t2, accepted = 0;

	board("NETTEST: refused connections start\n");
	t0 = sys(26, 9, 0, 0, 0, 0);
	for (i = 0; i < 200; i++) {
		s = dial(81);
		if (s != -1) {
			accepted++;
			sys(75, 1, s, 0, 0, 0);
		}
	}
	t1 = sys(26, 9, 0, 0, 0, 0);
	for (i = 0; i < 2; i++)
		accepted += dial_host(99, 80) != -1;
	t2 = sys(26, 9, 0, 0, 0, 0);
	sys(5, 400, 0, 0, 0, 0);
	s = dial(80);
	o = num(put(msg, "NETTEST: 200 refused in "), (t1 - t0) * 10);
	o = num(put(o, " ms, 2 timed out in "), (t2 - t1) * 10);
	o = num(put(o, " ms, wrongly accepted "), accepted);
	put(o, s == -1 ? ", TCP is dead\n" : ", TCP still works\n");
	board(msg);
	if (s != -1)
		sys(75, 1, s, 0, 0, 0);
}

/** Download a file over HTTP, send the same bytes back on port 9000 and report on the debug board. */
void main(void)
{
	static const char get[] = "GET /big.bin HTTP/1.0\r\n\r\n";
	char msg[128], *o;
	int s = -1, n, got = 0, body = 0, sent = 0, t0, t1, t2, ip, i;

	for (i = 0; i < 60; i++) {
		ip = sys(76, 0x10102, 0, 0, 0, 0);
		if (ip && ip != -1 && (ip & 0xffff) != 0xfea9)
			break;
		sys(5, 100, 0, 0, 0, 0);
	}
	t0 = sys(26, 9, 0, 0, 0, 0);
	for (i = 0; i < 10 && (s = dial(80)) == -1; i++)
		sys(5, 100, 0, 0, 0, 0);
	if (s == -1) {
		board("NETTEST: no connection\n");
		return;
	}
	sys(75, 6, s, (int)get, sizeof(get) - 1, 0);
	while (got < (int)sizeof(buf)) {
		n = sys(75, 7, s, (int)(buf + got), (int)sizeof(buf) - got, 0);
		if (n <= 0)
			break;
		got += n;
	}
	sys(75, 1, s, 0, 0, 0);
	t1 = sys(26, 9, 0, 0, 0, 0);
	while (body < got - 4 && !(buf[body] == '\r' && buf[body + 1] == '\n' && buf[body + 2] == '\r'))
		body++;
	body += 4;
	s = dial(9000);
	while (s != -1 && body + sent < got) {
		n = got - body - sent;
		n = sys(75, 6, s, (int)(buf + body + sent), n > 1400 ? 1400 : n, 0);
		if (n == -1) {
			sys(5, 1, 0, 0, 0, 0);
			if (i++ > 3000)
				break;
			continue;
		}
		sent += n;
	}
	t2 = sys(26, 9, 0, 0, 0, 0);
	if (s != -1)
		sys(75, 1, s, 0, 0, 0);
	o = num(put(msg, "NETTEST: down "), got - body);
	o = num(put(o, " bytes in "), (t1 - t0) * 10);
	o = num(put(o, " ms, up "), sent);
	o = num(put(o, " bytes in "), (t2 - t1) * 10);
	o = put(o, " ms\n");
	board(msg);
	ioctl(driver("ATH5K"), WIFI_STATUS, 0, 0, &st, sizeof(st));
	o = num(put(msg, "NETTEST: free stack "), st.stack_left);
	o = num(put(o, ", interrupts "), st.irqs);
	o = num(put(o, ", sent "), st.tx_ok);
	o = num(put(o, ", retries "), st.tx_retry);
	o = num(put(o, ", failed "), st.tx_fail);
	put(o, "\n");
	board(msg);
	refused();
}
