/*
 * Atheros AR2425 (AR5007EG) model for testing wifi drivers.
 * Frames travel between machines as UDP datagrams on the loopback interface.
 * Register behaviour follows the Linux ath5k driver (reg.h, desc.h).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "qemu/timer.h"
#include "qemu/sockets.h"
#include "qemu/error-report.h"
#include "qemu/guest-random.h"
#include "qemu/module.h"
#include "qapi/error.h"
#include "hw/pci/pci_device.h"
#include "hw/qdev-properties.h"
#include "net/net.h"

#define TYPE_AR2425 "ath5k-ar2425"
OBJECT_DECLARE_SIMPLE_TYPE(AR2425State, AR2425)

#define NQ 10
#define AIR_MAGIC 0x35687461
#define R(s, a) ((s)->regs[(a) >> 2])
enum { AIR_FRAME = 1, AIR_ACK = 2 };

typedef struct {
    uint32_t magic, type, freq, rate, seq;
} QEMU_PACKED AirHdr;

struct AR2425State {
    PCIDevice dev;
    MemoryRegion mem;
    MACAddr mac;
    uint16_t txport, rxport;
    uint32_t loss;
    bool noirq;
    bool storm;
    uint32_t calus;
    int64_t cal_end;
    bool trace;
    int fd;
    uint32_t regs[0x4000];
    uint16_t eeprom[0x400];
    uint32_t rfbuf_last, freq;
    int64_t tsf_off;
    bool qdone[NQ];
    int cur_q;
    uint32_t cur_desc, cur_seq;
    int tries_left, series, tries_done;
    uint8_t frame[4096];
    int frame_len;
    uint32_t frame_rate[4], frame_tries[4];
    bool noack;
    bool in_air;
    QEMUTimer *ack_timer, *beacon_timer;
    uint64_t n_tx, n_rx, n_retry;
};

static uint64_t tsf(AR2425State *s)
{
    return qemu_clock_get_us(QEMU_CLOCK_VIRTUAL) + s->tsf_off;
}

static uint32_t rd32(AR2425State *s, uint32_t a)
{
    uint32_t v = 0;
    pci_dma_read(&s->dev, a, &v, 4);
    return le32_to_cpu(v);
}

static void wr32(AR2425State *s, uint32_t a, uint32_t v)
{
    v = cpu_to_le32(v);
    pci_dma_write(&s->dev, a, &v, 4);
}

static void update_irq(AR2425State *s)
{
    bool pend = R(s, 0x80) & R(s, 0xa0);
    pci_set_irq(&s->dev, pend && (R(s, 0x24) & 1) && !s->noirq);
}

static void raise_isr(AR2425State *s, uint32_t bits)
{
    R(s, 0x80) |= bits;
    update_irq(s);
}

static void tx_isr(AR2425State *s, int q, bool ok, bool intreq, bool eol)
{
    uint32_t m0 = R(s, 0xa4), m1 = R(s, 0xa8), b = 1u << q;

    if (ok && (m0 & b)) {
        R(s, 0x84) |= b;
        R(s, 0x80) |= 0x40;
    }
    if (intreq && (m0 & b << 16)) {
        R(s, 0x84) |= b << 16;
        R(s, 0x80) |= 0x80;
    }
    if (!ok && (m1 & b)) {
        R(s, 0x88) |= b;
        R(s, 0x80) |= 0x100;
    }
    if (eol && (m1 & b << 16)) {
        R(s, 0x88) |= b << 16;
        R(s, 0x80) |= 0x400;
    }
    update_irq(s);
}

static int hdr_len(const uint8_t *f, int len)
{
    int type = f[0] >> 2 & 3, sub = f[0] >> 4, n;

    if (type == 1) {
        return MIN(len, sub == 12 || sub == 13 ? 10 : 16);
    }
    n = 24;
    if (type == 2) {
        if ((f[1] & 3) == 3) {
            n += 6;
        }
        if (sub & 8) {
            n += 2;
        }
    }
    return MIN(len, n);
}

static void air_send(AR2425State *s, uint32_t type, uint32_t rate, uint32_t seq,
                     const uint8_t *data, int len)
{
    uint8_t buf[4200];
    AirHdr h = { AIR_MAGIC, type, s->freq, rate, seq };
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(s->txport),
                             .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    memcpy(buf, &h, sizeof(h));
    memcpy(buf + sizeof(h), data, len);
    if (sendto(s->fd, buf, sizeof(h) + len, 0, (void *)&a, sizeof(a)) < 0) {
        return;
    }
}

static void tx_run(AR2425State *s);

/** Time on air in microseconds for a frame at a hardware rate code. */
static int airtime(int len, uint32_t code)
{
    static const uint8_t half_mbps[32] = {
        [0x1b] = 2, [0x1a] = 4, [0x19] = 11, [0x18] = 22, [0x1e] = 4, [0x1d] = 11, [0x1c] = 22,
        [0x0b] = 12, [0x0f] = 18, [0x0a] = 24, [0x0e] = 36, [0x09] = 48, [0x0d] = 72,
        [0x08] = 96, [0x0c] = 108,
    };
    int r = half_mbps[code & 31] ? half_mbps[code & 31] : 2;

    return (code & 0x10 ? 192 : 26) + (len + 4) * 16 / r + 50;
}

/** Start one transmission: the frame reaches the other card after its time on air. */
static void tx_attempt(AR2425State *s)
{
    s->in_air = true;
    timer_mod(s->ack_timer, qemu_clock_get_us(QEMU_CLOCK_VIRTUAL) +
              airtime(s->frame_len, s->frame_rate[s->series]));
}

static void tx_on_air(AR2425State *s)
{
    s->in_air = false;
    air_send(s, AIR_FRAME, s->frame_rate[s->series], s->cur_seq, s->frame, s->frame_len);
    s->tries_done++;
    s->tries_left--;
    timer_mod(s->ack_timer, qemu_clock_get_us(QEMU_CLOCK_VIRTUAL) + (s->noack ? 60 : 4000));
}

static void tx_finish(AR2425State *s, bool ok)
{
    uint32_t d = s->cur_desc, ctl0 = rd32(s, d + 8), link;
    uint32_t st0 = (ok ? 1 : 2) | (MIN(ok ? s->tries_done - 1 : s->tries_done, 15) << 8) |
                   (uint32_t)(tsf(s) & 0xffff) << 16;
    int q = s->cur_q;

    timer_del(s->ack_timer);
    wr32(s, d + 24, st0);
    wr32(s, d + 28, 1 | (s->cur_seq & 0xfff) << 1 | 40 << 13 | s->series << 21);
    s->cur_q = -1;
    s->qdone[q] = true;
    link = rd32(s, d);
    if (!link) {
        R(s, 0x840) &= ~(1u << q);
    }
    tx_isr(s, q, ok, ctl0 & 0x20000000, !link);
    tx_run(s);
}

static void ack_timeout(void *opaque)
{
    AR2425State *s = opaque;

    if (s->cur_q < 0) {
        return;
    }
    if (s->in_air) {
        tx_on_air(s);
        return;
    }
    if (s->noack) {
        tx_finish(s, true);
        return;
    }
    s->n_retry++;
    if (s->tries_left <= 0) {
        if (s->series < 3 && s->frame_tries[s->series + 1]) {
            s->series++;
            s->tries_left = s->frame_tries[s->series];
            s->tries_done = 0;
        } else {
            tx_finish(s, false);
            return;
        }
    }
    s->frame[1] |= 0x08;
    tx_attempt(s);
}

static void tx_start(AR2425State *s, int q)
{
    uint32_t d = R(s, 0x800 + 4 * q), ctl[4], buf, blen, flen;
    uint8_t raw[4096];
    int hl, pad, i, type;

    for (i = 0; i < 4; i++) {
        ctl[i] = rd32(s, d + 8 + 4 * i);
    }
    buf = rd32(s, d + 4);
    blen = ctl[1] & 0xfff;
    flen = (ctl[0] & 0xfff) - 4;
    pci_dma_read(&s->dev, buf, raw, blen);
    hl = hdr_len(raw, blen);
    pad = hl & 3;
    if (blen - pad != flen && (ctl[1] >> 20 & 15) != 3) {
        warn_report("ar2425: frame length %u does not match buffer %u pad %d", flen, blen, pad);
    }
    memcpy(s->frame, raw, hl);
    memcpy(s->frame + hl, raw + hl + pad, blen - hl - pad);
    s->frame_len = flen;
    type = ctl[1] >> 20 & 15;
    if (type == 3 || type == 4) {
        stq_le_p(s->frame + 24, tsf(s));
    }
    for (i = 0; i < 4; i++) {
        s->frame_tries[i] = ctl[2] >> (16 + 4 * i) & 15;
        s->frame_rate[i] = ctl[3] >> (5 * i) & 31;
    }
    s->noack = (ctl[1] & 0x01000000) || (s->frame[4] & 1);
    s->cur_q = q;
    s->cur_desc = d;
    s->cur_seq = (s->cur_seq + 1) & 0xffffff;
    s->series = 0;
    s->tries_done = 0;
    s->tries_left = MAX(1, s->frame_tries[0]);
    s->n_tx++;
    if (s->trace) {
        fprintf(stderr, "%" PRId64 " ar2425 %u tx q%d freq %u fc %02x%02x len %d rate %x/%x/%x/%x\n",
                qemu_clock_get_ms(QEMU_CLOCK_REALTIME) % 1000000, s->rxport, q, s->freq, s->frame[0], s->frame[1], s->frame_len,
                s->frame_rate[0], s->frame_rate[1], s->frame_rate[2], s->frame_rate[3]);
    }
    tx_attempt(s);
}

static void tx_run(AR2425State *s)
{
    int q;

    for (q = NQ - 1; q >= 0 && s->cur_q < 0; q--) {
        uint32_t dp;

        if (!(R(s, 0x840) & 1u << q) || (R(s, 0x880) & 1u << q)) {
            continue;
        }
        dp = R(s, 0x800 + 4 * q);
        if (s->qdone[q]) {
            dp = rd32(s, dp);
            if (!dp) {
                R(s, 0x840) &= ~(1u << q);
                continue;
            }
            R(s, 0x800 + 4 * q) = dp;
            s->qdone[q] = false;
        }
        if (dp) {
            tx_start(s, q);
        }
    }
}

static bool rx_filter(AR2425State *s, const uint8_t *f, int len, bool *mine)
{
    uint32_t flt = R(s, 0x803c), id0 = R(s, 0x8000), id1 = R(s, 0x8004);
    uint8_t mac[6], bss[6];
    int type = f[0] >> 2 & 3, sub = f[0] >> 4, i;
    static const uint8_t bc[6] = { 255, 255, 255, 255, 255, 255 };

    stl_le_p(mac, id0);
    stw_le_p(mac + 4, id1);
    stl_le_p(bss, R(s, 0x8008));
    stw_le_p(bss + 4, R(s, 0x800c));
    *mine = !memcmp(f + 4, mac, 6);
    if (flt & 0x20) {
        return true;
    }
    if (*mine) {
        return flt & 1;
    }
    if (type == 0 && sub == 8) {
        if (flt & 0x10) {
            return true;
        }
        return !memcmp(f + 16, bss, 6);
    }
    if (type == 0 && sub == 4) {
        return flt & 0x80;
    }
    if (!memcmp(f + 4, bc, 6)) {
        if (!(flt & 4)) {
            return false;
        }
    } else if (f[4] & 1) {
        uint32_t v = ldl_le_p(f + 4), pos;
        if (!(flt & 2)) {
            return false;
        }
        pos = (v >> 18) ^ (v >> 12) ^ (v >> 6) ^ v;
        v = ldl_le_p(f + 7);
        pos ^= (v >> 18) ^ (v >> 12) ^ (v >> 6) ^ v;
        pos &= 0x3f;
        if (!(R(s, 0x8040 + 4 * (pos / 32)) >> (pos % 32) & 1)) {
            return false;
        }
    } else {
        return false;
    }
    if (type == 2 && (f[1] & 3) == 2 && !(id1 & 0x10000)) {
        for (i = 0; i < 6; i++) {
            if (f[10 + i] != bss[i]) {
                return false;
            }
        }
    }
    return true;
}

static void rx_deliver(AR2425State *s, const uint8_t *f, int len, uint32_t rate)
{
    uint32_t dp = R(s, 0x0c), data, size, link, total;
    int hl = hdr_len(f, len), pad = len > hl ? hl & 3 : 0;
    uint8_t buf[4200] = { 0 };

    if (!dp) {
        raise_isr(s, 0x10);
        return;
    }
    memcpy(buf, f, hl);
    memcpy(buf + hl + pad, f + hl, len - hl);
    total = len + pad + 4;
    data = rd32(s, dp + 4);
    size = rd32(s, dp + 12) & 0xfff;
    if (total > size) {
        warn_report("ar2425: rx frame %u larger than buffer %u", total, size);
        return;
    }
    pci_dma_write(&s->dev, data, buf, total);
    wr32(s, dp + 16, total | rate << 15 | 45u << 20 | 1u << 28);
    wr32(s, dp + 20, 3 | (uint32_t)(tsf(s) & 0x7fff) << 16);
    link = rd32(s, dp);
    if (link) {
        R(s, 0x0c) = link;
    } else {
        R(s, 0x08) &= ~4u;
        raise_isr(s, 0x10);
    }
    s->n_rx++;
    raise_isr(s, 1);
}

static void air_receive(void *opaque)
{
    AR2425State *s = opaque;
    uint8_t buf[4200], *f = buf + sizeof(AirHdr);
    AirHdr h;
    ssize_t n;
    bool mine;
    uint8_t roll;

    while ((n = recv(s->fd, buf, sizeof(buf), 0)) >= (ssize_t)sizeof(h)) {
        memcpy(&h, buf, sizeof(h));
        n -= sizeof(h);
        if (h.magic != AIR_MAGIC || h.freq != s->freq) {
            continue;
        }
        if (h.type == AIR_ACK) {
            if (s->cur_q >= 0 && !s->in_air && !s->noack && h.seq == s->cur_seq) {
                tx_finish(s, true);
            }
            continue;
        }
        qemu_guest_getrandom_nofail(&roll, 1);
        if (roll * 100u < s->loss * 256u) {
            continue;
        }
        if (!(R(s, 0x08) & 4) || (R(s, 0x8048) & 0x20) || n < 10) {
            continue;
        }
        if (!rx_filter(s, f, n, &mine)) {
            continue;
        }
        if (mine && (f[0] >> 2 & 3) != 1) {
            air_send(s, AIR_ACK, h.rate, h.seq, f + 10, 6);
        }
        if ((f[0] & 0xfc) == 0x80 && !(R(s, 0x8004) & 0x10000) && n > 32) {
            uint8_t bss[6];
            stl_le_p(bss, R(s, 0x8008));
            stw_le_p(bss + 4, R(s, 0x800c));
            if (!memcmp(bss, f + 16, 6)) {
                s->tsf_off += ldq_le_p(f + 24) - tsf(s);
            }
        }
        if (s->trace) {
            fprintf(stderr, "%" PRId64 " ar2425 %u rx freq %u fc %02x%02x len %zd rate %x\n",
                    qemu_clock_get_ms(QEMU_CLOCK_REALTIME) % 1000000, s->rxport, h.freq, f[0], f[1], n, h.rate);
        }
        rx_deliver(s, f, n, h.rate);
    }
}

static void beacon_arm(AR2425State *s)
{
    uint32_t b = R(s, 0x8020);
    int64_t period = (int64_t)(b & 0xffff) * 1024;

    if (!(b & 0x00800000) || !period) {
        timer_del(s->beacon_timer);
        return;
    }
    timer_mod(s->beacon_timer, qemu_clock_get_us(QEMU_CLOCK_VIRTUAL) +
              period - (int64_t)(tsf(s) % period));
}

static void beacon_tick(void *opaque)
{
    AR2425State *s = opaque;

    raise_isr(s, 0x10000);
    beacon_arm(s);
}

static uint32_t bitrev8(uint32_t v)
{
    uint32_t r = 0;
    int i;

    for (i = 0; i < 8; i++) {
        r = r << 1 | (v >> i & 1);
    }
    return r;
}

static uint64_t ar_read(void *opaque, hwaddr a, unsigned size)
{
    AR2425State *s = opaque;
    uint32_t v = R(s, a);

    switch (a) {
    case 0x4008:
        return (R(s, 0x80) & R(s, 0xa0)) ? 1 : 0;
    case 0x4010:
        return v & ~0x00010000u;
    case 0x4020:
        return 0xe2;
    case 0x600c:
        return 2;
    case 0x804c:
        return (uint32_t)tsf(s);
    case 0x8050:
        return (uint32_t)(tsf(s) >> 32);
    case 0x80f8:
        return (uint32_t)(tsf(s) * 40);
    case 0x9818:
        return 0x70;
    case 0x9860:
        return qemu_clock_get_us(QEMU_CLOCK_VIRTUAL) < s->cal_end ? v : v & ~3u;
    case 0x9864:
        return (uint32_t)((-95 & 0x1ff) << 19);
    case 0x9920:
        return v & ~0x00010000u;
    case 0x9c00:
        return 0;
    case 0x9c20:
        return 1;
    default:
        return v;
    }
}

static void ar_write(void *opaque, hwaddr a, uint64_t val, unsigned size)
{
    AR2425State *s = opaque;
    uint32_t v = val, old = R(s, a);
    int q;

    switch (a) {
    case 0x08:
        if (v & 0x20) {
            R(s, a) &= ~4u;
        } else if (v & 4) {
            R(s, a) |= 4;
        }
        return;
    case 0x9860:
        R(s, a) = v;
        if (v & 3) {
            s->cal_end = qemu_clock_get_us(QEMU_CLOCK_VIRTUAL) + s->calus;
        }
        return;
    case 0x24:
        R(s, a) = v;
        if (s->storm && (v & 1)) {
            R(s, 0x80) |= R(s, 0xa0) & 0x1000;
        }
        update_irq(s);
        return;
    case 0x80:
        R(s, a) &= ~v;
        update_irq(s);
        return;
    case 0x84: case 0x88: case 0x8c: case 0x90: case 0x94:
        R(s, a) &= ~v;
        if (a == 0x84) {
            R(s, 0x80) &= ~(((R(s, a) & 0x3ff) ? 0 : 0x40) | ((R(s, a) >> 16) ? 0 : 0x80));
        }
        if (a == 0x88) {
            R(s, 0x80) &= ~(((R(s, a) & 0x3ff) ? 0 : 0x100) | ((R(s, a) >> 16) ? 0 : 0x400));
        }
        update_irq(s);
        return;
    case 0xa0:
        R(s, a) = v;
        update_irq(s);
        return;
    case 0x840:
        R(s, a) |= v & ~R(s, 0x880);
        tx_run(s);
        return;
    case 0x880:
        R(s, a) = v;
        if (v) {
            if (s->cur_q >= 0 && (v & 1u << s->cur_q)) {
                timer_del(s->ack_timer);
                s->cur_q = -1;
            }
            R(s, 0x840) &= ~v;
        }
        return;
    case 0x4000:
        R(s, a) = v;
        if (v & 1) {
            uint32_t bsr = R(s, 0x4000), sl = R(s, 0x4004);
            memset(s->regs, 0, 0x4000);
            memset(&R(s, 0x8000), 0, 0x1800);
            R(s, 0x4000) = bsr;
            R(s, 0x4004) = sl;
            memset(s->qdone, 0, sizeof(s->qdone));
            s->cur_q = -1;
            timer_del(s->ack_timer);
            timer_del(s->beacon_timer);
            update_irq(s);
        }
        return;
    case 0x6008:
        if (v & 1) {
            R(s, 0x6004) = s->eeprom[R(s, 0x6000) & 0x3ff];
        }
        return;
    case 0x8020:
        if (v & 0x01000000) {
            s->tsf_off -= tsf(s);
            v &= ~0x01000000u;
        }
        R(s, a) = v;
        beacon_arm(s);
        return;
    case 0x804c:
        s->tsf_off += (int64_t)((tsf(s) & ~0xffffffffULL) | v) - (int64_t)tsf(s);
        return;
    case 0x989c:
        s->rfbuf_last = v;
        R(s, a) = v;
        return;
    case 0x98d8: {
        uint32_t d = (s->rfbuf_last & 0xff) | (v & 0x7f) << 8;
        uint32_t f = bitrev8(d >> 4 & 0xff) + 2272;
        if ((d & 0x100f) == 0x1001 && f >= 2412 && f <= 2484) {
            s->freq = f;
        }
        R(s, a) = v;
        return;
    }
    default:
        break;
    }
    for (q = 0; q < NQ; q++) {
        if (a == 0x800 + 4 * q) {
            s->qdone[q] = false;
        }
    }
    (void)old;
    R(s, a) = v;
}

static const MemoryRegionOps ar_ops = {
    .read = ar_read,
    .write = ar_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

static void put_cal(uint16_t *e, int off)
{
    int i;

    e[off] = (2437 - 2300) << 8 | (2412 - 2300);
    e[off + 1] = 2472 - 2300;
    off += 2;
    for (i = 0; i < 3; i++) {
        e[off++] = 2 | 10 << 5 | 4 << 12;
        e[off++] = 10 | 4 << 6 | 10 << 10;
        e[off++] = 4 | 10 << 4 | 8 << 10;
        e[off++] = 5 | 4 << 6 | 10 << 10;
        e[off++] = 4 | 10 << 4 | 4 << 10 | 2 << 14;
        e[off++] = 2 | 4 << 4 | 10 << 8;
    }
}

static void build_eeprom(AR2425State *s)
{
    uint16_t *e = s->eeprom, x = 0;
    int i, f;
    const uint8_t *m = s->mac.a;

    memset(e, 0, sizeof(s->eeprom));
    e[0x3d] = 0x5aa5;
    e[0x1f] = m[0] << 8 | m[1];
    e[0x1e] = m[2] << 8 | m[3];
    e[0x1d] = m[4] << 8 | m[5];
    e[0xbf] = 0x60;
    e[0xc1] = 0x5003;
    e[0xc2] = 0x6 | 8 | 3 << 11;
    e[0xc4] = 0x8000;
    e[0xc5] = 0x1b0;
    e[0xc8] = 0x150 << 4;
    e[0xde] = 3 << 1 | 1;
    e[0xfb] = 3 << 1 | 1;
    e[0x116] = 3 << 1 | 1;
    put_cal(e, 0x150);
    put_cal(e, 0x150 + 20);
    for (i = 0; i < 5; i++) {
        f = (i % 2 ? 2472 : 2412) - 2300;
        e[0x1c0 + 2 * i] = f << 8 | 36 << 2 | 34 >> 4;
        e[0x1c1 + 2 * i] = (34 & 15) << 12 | 32 << 6 | 30;
    }
    for (i = 0; i < 10; i++) {
        e[0x128 + 32 + i] = 0x8000;
    }
    for (i = 0xc0; i < 0x400; i++) {
        x ^= e[i];
    }
    e[0xc0] = x ^ 0xffff;
}

static void ar_realize(PCIDevice *d, Error **errp)
{
    AR2425State *s = AR2425(d);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(s->rxport),
                             .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    int cap;

    qemu_macaddr_default_if_unset(&s->mac);
    build_eeprom(s);
    d->config[PCI_INTERRUPT_PIN] = 1;
    cap = pci_add_capability(d, PCI_CAP_ID_EXP, 0x60, 0x14, errp);
    if (cap < 0) {
        return;
    }
    pci_set_word(d->config + cap + 2, 0x0011);
    pci_set_word(d->config + cap + 0x10, 0x0003);
    pci_set_word(d->wmask + cap + 0x10, 0x01ff);
    memory_region_init_io(&s->mem, OBJECT(s), &ar_ops, s, "ar2425", 0x10000);
    pci_register_bar(d, 0, PCI_BASE_ADDRESS_SPACE_MEMORY, &s->mem);
    s->cur_q = -1;
    s->ack_timer = timer_new_us(QEMU_CLOCK_VIRTUAL, ack_timeout, s);
    s->beacon_timer = timer_new_us(QEMU_CLOCK_VIRTUAL, beacon_tick, s);
    s->fd = qemu_socket(AF_INET, SOCK_DGRAM, 0);
    if (s->fd < 0 || bind(s->fd, (void *)&a, sizeof(a)) < 0) {
        error_setg_errno(errp, errno, "ar2425: cannot bind port %u", s->rxport);
        return;
    }
    qemu_socket_set_nonblock(s->fd);
    qemu_set_fd_handler(s->fd, air_receive, NULL, s);
}

static const Property ar_props[] = {
    DEFINE_PROP_MACADDR("mac", AR2425State, mac),
    DEFINE_PROP_UINT16("txport", AR2425State, txport, 5501),
    DEFINE_PROP_UINT16("rxport", AR2425State, rxport, 5502),
    DEFINE_PROP_UINT32("loss", AR2425State, loss, 0),
    DEFINE_PROP_BOOL("noirq", AR2425State, noirq, false),
    DEFINE_PROP_BOOL("storm", AR2425State, storm, false),
    DEFINE_PROP_UINT32("calus", AR2425State, calus, 0),
    DEFINE_PROP_BOOL("trace", AR2425State, trace, false),
};

static void ar_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    PCIDeviceClass *k = PCI_DEVICE_CLASS(klass);

    k->realize = ar_realize;
    k->vendor_id = 0x168c;
    k->device_id = 0x001c;
    k->subsystem_vendor_id = 0x1a3b;
    k->subsystem_id = 0x1026;
    k->revision = 1;
    k->class_id = PCI_CLASS_NETWORK_ETHERNET;
    device_class_set_props(dc, ar_props);
    set_bit(DEVICE_CATEGORY_NETWORK, dc->categories);
}

static const TypeInfo ar_info = {
    .name = TYPE_AR2425,
    .parent = TYPE_PCI_DEVICE,
    .instance_size = sizeof(AR2425State),
    .class_init = ar_class_init,
    .interfaces = (const InterfaceInfo[]) {
        { INTERFACE_CONVENTIONAL_PCI_DEVICE },
        { },
    },
};

static void ar_register(void)
{
    type_register_static(&ar_info);
}

type_init(ar_register)
