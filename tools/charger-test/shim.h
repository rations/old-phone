/* Just enough of the kernel to run pm7250b_charger.c on a computer, with a pretend chip. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
typedef uint8_t u8; typedef uint16_t u16; typedef int16_t s16; typedef uint32_t u32; typedef int64_t s64; typedef uint64_t u64; typedef s64 ktime_t;
#define BIT(n) (1u << (n))
#define GENMASK(h, l) ((~0u >> (31 - (h))) & (~0u << (l)))
#define FIELD_PREP(m, v) (((v) << __builtin_ctz(m)) & (m))
#define ARRAY_SIZE(a) (int)(sizeof(a) / sizeof((a)[0]))
#define min(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a < _b ? _a : _b; })
#define max(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a > _b ? _a : _b; })
#define clamp(v, lo, hi) min(max(v, lo), hi)
#define READ_ONCE(x) (*(volatile __typeof__(x) *)&(x))
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define div_s64(a, b) ((s64)(a) / (s64)(b))
#define div64_s64(a, b) ((s64)(a) / (s64)(b))
#define div_u64(a, b) ((u64)(a) / (u64)(b))
#define get_unaligned_le16(p) ((u16)((p)[0] | (p)[1] << 8))
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define IS_ERR(p) ((uintptr_t)(p) > (uintptr_t)-4096)
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define GFP_KERNEL 0
#define HZ 1
#define IRQF_ONESHOT 0
#define IRQ_HANDLED 1
#define ENODATA_ ENODATA
#define module_param(a, b, c)
#define MODULE_PARM_DESC(a, b)
#define MODULE_DEVICE_TABLE(a, b)
#define MODULE_DESCRIPTION(a)
#define MODULE_LICENSE(a)
#define module_platform_driver(d) static struct platform_driver *the_driver __attribute__((unused)) = &d
typedef int irqreturn_t;
struct device { struct device *parent; void *drv; };
struct platform_device { struct device dev; };
struct of_device_id { const char *compatible; };
struct device_driver { const char *name; const struct of_device_id *of_match_table; bool suppress_bind_attrs; };
struct platform_driver { struct device_driver driver; int (*probe)(struct platform_device *); void (*shutdown)(struct platform_device *); };
struct mutex { int n; };
struct work_struct { int x; };
struct delayed_work { struct work_struct work; };
struct regmap { int x; };
struct iio_channel { int id; };
extern u8 chip[0x10000]; extern int fail_write, fail_temp, temp_mdeg, pets, powered_off; extern s64 now_ms;
#define mutex_lock(m) ((void)(m))
#define mutex_unlock(m) ((void)(m))
#define guard(x) (void)
#define devm_mutex_init(d, m) 0
#define dev_info(d, ...) printf(__VA_ARGS__)
#define dev_err(d, ...) printf(__VA_ARGS__)
#define dev_err_ratelimited(d, ...) printf(__VA_ARGS__)
#define dev_crit(d, ...) printf(__VA_ARGS__)
#define dev_err_probe(d, e, ...) (printf(__VA_ARGS__), (e))
static inline int regmap_read(struct regmap *m, unsigned r, unsigned *v) { *v = chip[r]; return 0; }
static inline int regmap_bulk_read(struct regmap *m, unsigned r, void *v, int n) { memcpy(v, chip + r, n); return 0; }
static inline int regmap_write(struct regmap *m, unsigned r, unsigned v) { if (fail_write) return -EIO; if (r == 0x1643) pets++; else chip[r] = v; return 0; }
static inline int regmap_update_bits(struct regmap *m, unsigned r, unsigned mask, unsigned v) { return regmap_write(m, r, (chip[r] & ~mask) | (v & mask)); }
static inline int iio_read_channel_processed(struct iio_channel *c, int *v) { *v = temp_mdeg; return fail_temp ? -EIO : 1; }
#define iio_read_channel_processed_scale(c, v, s) iio_read_channel_processed(c, v)
static inline ktime_t ktime_get_boottime(void) { return now_ms; }
#define ktime_ms_delta(a, b) ((a) - (b))
static inline void orderly_poweroff(bool f) { powered_off++; }
#define schedule_delayed_work(w, t) ((void)(w))
#define mod_delayed_work(q, w, t) ((void)(w))
#define disable_delayed_work_sync(w) ((void)(w))
#define devm_delayed_work_autocancel(d, w, f) ((void)f, 0)
enum power_supply_property { POWER_SUPPLY_PROP_STATUS, POWER_SUPPLY_PROP_PRESENT, POWER_SUPPLY_PROP_ONLINE, POWER_SUPPLY_PROP_HEALTH, POWER_SUPPLY_PROP_TECHNOLOGY, POWER_SUPPLY_PROP_CAPACITY, POWER_SUPPLY_PROP_VOLTAGE_NOW, POWER_SUPPLY_PROP_CURRENT_NOW, POWER_SUPPLY_PROP_TEMP, POWER_SUPPLY_PROP_CHARGE_FULL, POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN, POWER_SUPPLY_PROP_CHARGE_NOW, POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE, POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT, POWER_SUPPLY_PROP_USB_TYPE, POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT };
enum { POWER_SUPPLY_STATUS_UNKNOWN, POWER_SUPPLY_STATUS_CHARGING, POWER_SUPPLY_STATUS_DISCHARGING, POWER_SUPPLY_STATUS_NOT_CHARGING, POWER_SUPPLY_STATUS_FULL };
enum { POWER_SUPPLY_HEALTH_UNKNOWN, POWER_SUPPLY_HEALTH_GOOD, POWER_SUPPLY_HEALTH_OVERHEAT, POWER_SUPPLY_HEALTH_OVERVOLTAGE, POWER_SUPPLY_HEALTH_COLD };
enum { POWER_SUPPLY_USB_TYPE_UNKNOWN, POWER_SUPPLY_USB_TYPE_SDP, POWER_SUPPLY_USB_TYPE_DCP, POWER_SUPPLY_USB_TYPE_CDP };
enum { POWER_SUPPLY_TYPE_BATTERY, POWER_SUPPLY_TYPE_USB }; enum { POWER_SUPPLY_TECHNOLOGY_LIPO };
union power_supply_propval { int intval; const char *strval; };
struct power_supply { void *drv; };
struct power_supply_config { void *drv_data; void *fwnode; };
struct power_supply_desc { const char *name; int type; u32 usb_types; const enum power_supply_property *properties; int num_properties; int (*get_property)(struct power_supply *, enum power_supply_property, union power_supply_propval *); };
struct power_supply_battery_info { int charge_full_design_uah, constant_charge_current_max_ua, constant_charge_voltage_max_uv, factory_internal_resistance_uohm; };
extern struct power_supply_battery_info battery_info; extern struct pm7250b_charger *made;
int power_supply_batinfo_ocv2cap(struct power_supply_battery_info *i, int uv, int temp);
#define power_supply_get_drvdata(p) ((p)->drv)
#define power_supply_changed(p) ((void)(p))
static inline struct power_supply *devm_power_supply_register(struct device *d, const struct power_supply_desc *s, struct power_supply_config *c) { struct power_supply *p = calloc(1, sizeof(*p)); p->drv = c->drv_data; return p; }
static inline int power_supply_get_battery_info(struct power_supply *p, struct power_supply_battery_info **i) { *i = &battery_info; return 0; }
#define devm_kzalloc(d, n, f) calloc(1, n)
#define dev_fwnode(d) NULL
#define platform_set_drvdata(p, v) ((p)->dev.drv = (v))
#define platform_get_drvdata(p) ((p)->dev.drv)
static inline struct regmap *dev_get_regmap(struct device *d, const char *n) { static struct regmap r; return &r; }
static inline struct iio_channel *devm_iio_channel_get(struct device *d, const char *n) { static struct iio_channel c; return &c; }
#define platform_get_irq(p, n) 5
#define devm_request_threaded_irq(d, i, a, b, f, n, x) ((void)(b), 0)
