#ifndef COMPAT_H
#define COMPAT_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef u8 u_int8_t;
typedef u16 u_int16_t;
typedef u32 u_int32_t;
typedef unsigned int u_int;
typedef u16 __le16;
typedef u32 __le32;
typedef u64 __le64;
typedef u16 __be16;
typedef u32 dma_addr_t;
typedef int spinlock_t;
typedef int gfp_t;

#define __iomem
#define __packed __attribute__((packed))
#define __aligned(x) __attribute__((aligned(x)))
#define __printf(a, b)
#define __always_inline inline __attribute__((always_inline))
#define __maybe_unused __attribute__((unused))
#define fallthrough __attribute__((fallthrough))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define EXPORT_SYMBOL(x) struct compat_unused_##x
#define struct_group(name, ...) union { struct { __VA_ARGS__ }; struct { __VA_ARGS__ } name; }

#define BITS_PER_LONG 32
#define BIT(n) (1UL << (n))
#define DECLARE_BITMAP(name, bits) unsigned long name[((bits) + 31) / 32]
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define roundup(x, y) ((((x) + (y) - 1) / (y)) * (y))
#define min(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a < _b ? _a : _b; })
#define max(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a > _b ? _a : _b; })
#define min_t(t, a, b) min((t)(a), (t)(b))
#define max_t(t, a, b) max((t)(a), (t)(b))
#define clamp(v, lo, hi) min(max(v, lo), hi)
#define swap(a, b) do { __typeof__(a) _t = (a); (a) = (b); (b) = _t; } while (0)
#define abs(x) __builtin_abs(x)

#define EIO 5
#define EAGAIN 11
#define ENOMEM 12
#define EFAULT 14
#define EBUSY 16
#define ENODEV 19
#define EINVAL 22
#define ERANGE 34
#define EINPROGRESS 115
#define ENOTSUPP 524
#define EOPNOTSUPP 95
#define ETIMEDOUT 110

#define GFP_KERNEL 0
#define GFP_ATOMIC 0
#define ETH_ALEN 6
#define IEEE80211_MAX_FRAME_LEN 2352
#define FCS_LEN 4

void drv_log(const char *fmt, ...) __attribute__((format(gnu_printf, 1, 2)));
void *drv_zalloc(size_t n);
void udelay(unsigned int us);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
void sort(void *base, size_t num, size_t size,
	  int (*cmp)(const void *, const void *), void *swap_fn);

#define mdelay(ms) udelay((ms) * 1000)
#define usleep_range(lo, hi) udelay(lo)
#define kzalloc(n, f) drv_zalloc(n)
#define kmalloc(n, f) drv_zalloc(n)
#define kcalloc(n, s, f) drv_zalloc((n) * (s))
#define kmalloc_array(n, s, f) drv_zalloc((n) * (s))
#define kfree(p) ((void)(p))

#define WARN_ON(c) ({ int _c = !!(c); if (_c) drv_log("WARN %s:%d\n", __FILE__, __LINE__); _c; })
#define WARN_ON_ONCE(c) WARN_ON(c)
#define WARN(c, ...) WARN_ON(c)
#define BUG_ON(c) ((void)WARN_ON(c))

#define KERN_INFO ""
#define KERN_WARNING "warn: "
#define KERN_ERR "error: "
#define pr_warn(fmt, ...) drv_log("warn: " fmt, ##__VA_ARGS__)
#define net_ratelimit() 1
#define dev_printk(level, dev, fmt, ...) drv_log(level fmt, ##__VA_ARGS__)
#define READ_ONCE(x) (*(const volatile __typeof__(x) *)&(x))
#define ECANCELED 125
#define local_irq_save(f) ((f) = compat_irq_save())
#define local_irq_restore(f) compat_irq_restore(f)

static inline unsigned long compat_irq_save(void)
{
	unsigned long f;
	__asm__ __volatile__("pushf; pop %0; cli" : "=r"(f) : : "memory");
	return f;
}
static inline void compat_irq_restore(unsigned long f)
{
	__asm__ __volatile__("push %0; popf" : : "r"(f) : "memory", "cc");
}
static inline s32 sign_extend32(u32 v, int bit) { return (s32)(v << (31 - bit)) >> (31 - bit); }
static inline bool is_power_of_2(u32 v) { return v && !(v & (v - 1)); }
static inline bool ath_is_49ghz_allowed(u16 rd) { (void)rd; return false; }

#define spin_lock_init(l) ((void)(l))
#define spin_lock_bh(l) ((void)(l))
#define spin_unlock_bh(l) ((void)(l))

#define le16_to_cpu(x) (x)
#define le32_to_cpu(x) (x)
#define cpu_to_le16(x) ((u16)(x))
#define cpu_to_le32(x) ((u32)(x))

static inline u32 ioread32(const volatile void *a) { return *(const volatile u32 *)a; }
static inline void iowrite32(u32 v, volatile void *a) { *(volatile u32 *)a = v; }
static inline u16 get_unaligned_le16(const void *p) { const u8 *b = p; return b[0] | b[1] << 8; }
static inline u32 get_unaligned_le32(const void *p) { const u8 *b = p; return b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24; }
static inline void eth_broadcast_addr(u8 *a) { memset(a, 0xff, 6); }
static inline void __set_bit(int n, unsigned long *p) { p[n / 32] |= 1UL << (n % 32); }
static inline void __clear_bit(int n, unsigned long *p) { p[n / 32] &= ~(1UL << (n % 32)); }
static inline int test_bit(int n, const unsigned long *p) { return p[n / 32] >> (n % 32) & 1; }
static inline int ilog2(u32 v) { return 31 - __builtin_clz(v); }
static inline u32 roundup_pow_of_two(u32 v) { return v <= 1 ? 1 : 1U << (32 - __builtin_clz(v - 1)); }

struct list_head { struct list_head *next, *prev; };
struct mutex { int unused; };
struct work_struct { int unused; };
struct delayed_work { int unused; };
struct timer_list { int unused; };
struct tasklet_struct { int unused; };
struct led_classdev { int unused; };
struct survey_info { int unused; };
struct device { int unused; };
struct pci_dev { int is_pcie; };
struct platform_device { int id; };
#define to_platform_device(d) ((struct platform_device *)(d))
struct sk_buff;
struct ieee80211_vif;
struct ieee80211_sta;
struct ieee80211_hdr;
struct ieee80211_key_conf;
struct ieee80211_ops;
extern u8 ani_due;
#define tasklet_schedule(t) ((void)(t), ani_due = 1)
#define pci_is_pcie(d) ((d)->is_pcie)

enum nl80211_band { NL80211_BAND_2GHZ, NL80211_BAND_5GHZ, NUM_NL80211_BANDS };
enum nl80211_iftype {
	NL80211_IFTYPE_UNSPECIFIED, NL80211_IFTYPE_ADHOC, NL80211_IFTYPE_STATION,
	NL80211_IFTYPE_AP, NL80211_IFTYPE_AP_VLAN, NL80211_IFTYPE_WDS,
	NL80211_IFTYPE_MONITOR, NL80211_IFTYPE_MESH_POINT
};
enum nl80211_dfs_regions { NL80211_DFS_UNSET };
enum { IEEE80211_RATE_SHORT_PREAMBLE = 1, IEEE80211_RATE_ERP_G = 16,
       IEEE80211_RATE_SUPPORTS_5MHZ = 32, IEEE80211_RATE_SUPPORTS_10MHZ = 64 };

struct ieee80211_channel {
	enum nl80211_band band;
	u32 center_freq;
	u16 hw_value;
	int max_power;
};
struct ieee80211_rate {
	u32 flags;
	u16 bitrate;
	u16 hw_value, hw_value_short;
};
struct ieee80211_supported_band {
	struct ieee80211_channel *channels;
	struct ieee80211_rate *bitrates;
	enum nl80211_band band;
	int n_channels, n_bitrates;
};
struct ieee80211_conf { int unused; };
struct ieee80211_hw { void *priv; struct ieee80211_conf conf; };
struct ieee80211_tx_rate { s8 idx; u16 count, flags; };

static inline int ieee80211_frequency_to_channel(int f)
{
	return f == 2484 ? 14 : f < 2484 ? (f - 2407) / 5 : (f - 5000) / 5;
}

u16 compat_frame_duration(int len, int rate_100k, int short_pre);
#define ieee80211_generic_frame_duration(hw, vif, band, len, rate) \
	compat_frame_duration(len, (rate)->bitrate, 0)

#define DECLARE_EWMA(name, precision, weight)					\
struct ewma_##name { unsigned long internal; };					\
static inline void ewma_##name##_init(struct ewma_##name *e) { e->internal = 0; } \
static inline unsigned long ewma_##name##_read(struct ewma_##name *e)		\
{ return e->internal >> (precision); }						\
static inline void ewma_##name##_add(struct ewma_##name *e, unsigned long v)	\
{ e->internal = e->internal ? (e->internal * ((weight) - 1) + (v << (precision))) / (weight) \
			    : v << (precision); }
#endif
