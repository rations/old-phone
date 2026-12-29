#include <stddef.h>
#include "shim.h"
#include "driver.c"
u8 chip[0x10000]; int fail_write, fail_temp, temp_mdeg = 30000, pets, powered_off; s64 now_ms;
struct power_supply_battery_info battery_info = { 5000000, 2000000, 4350000, 120000 };
static const int curve[][2] = { CURVE };
int power_supply_batinfo_ocv2cap(struct power_supply_battery_info *i, int uv, int temp)
{
	int n = ARRAY_SIZE(curve), k;
	for (k = 0; k < n && uv <= curve[k][0]; k++) ;
	if (!k) return curve[0][1];
	if (k == n) return curve[n - 1][1];
	return curve[k][1] + (curve[k - 1][1] - curve[k][1]) * (uv - curve[k][0]) / (curve[k - 1][0] - curve[k][0]);
}
static struct platform_device pdev; static struct pm7250b_charger *c; static int failed;
static void put16(int r, int v) { chip[r] = v; chip[r + 1] = v >> 8; }
static void battery(int uv, int ua_in) { put16(0x48c0, uv * 1000LL / 194637); put16(0x4882, -ua_in * 1000LL / 152588); put16(0x48c2, -ua_in * 1000LL / 152588); }
static void polls(int n) { while (n--) { now_ms += 10000; pm7250b_poll(&c->poll.work); } }
#define CHECK(x) do { if (!(x)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
#define ON (chip[0x1042] & 1)
int main(void)
{
	u8 before[0x10000]; union power_supply_propval v; int p, i;

	/* As a bootloader might leave it: 4.40 V, 3 A, 9 V chargers allowed, charging on, PC on the cable */
	chip[0x1070] = 80; chip[0x1061] = 60; chip[0x1042] = 1; chip[0x1362] = 0x64; chip[0x1370] = 60; chip[0x4805] = 3; chip[0x1310] = 0x10;
	chip[0x1307] = 1; chip[0x1308] = 1; chip[0x1006] = ST_FULLON; chip[0x4808] = 0x81;
	battery(4000000, 300000); memcpy(before, chip, sizeof(chip));
	CHECK(!pm7250b_probe(&pdev)); c = platform_get_drvdata(&pdev);

	polls(5);
	CHECK(!memcmp(before, chip, sizeof(chip)) && !pets);		/* watch-only changes nothing */
	battery_get(c->battery, POWER_SUPPLY_PROP_CAPACITY, &v); CHECK(v.intval >= 58 && v.intval <= 66);
	battery_get(c->battery, POWER_SUPPLY_PROP_CURRENT_NOW, &v); CHECK(abs(v.intval - 300000) < 1000);
	battery_get(c->battery, POWER_SUPPLY_PROP_VOLTAGE_NOW, &v); CHECK(abs(v.intval - 4000000) < 1000);

	control = 1; polls(1);
	CHECK(ON && chip[0x1070] == 75 && chip[0x1061] == 40 && chip[0x1370] == 10 && !(chip[0x1362] & 0x64));
	CHECK((chip[0x1653] & 0x8f) == 0x8b && (chip[0x1651] & 0x02) && pets > 0);
	chip[0x1308] = 8; polls(1); CHECK(chip[0x1370] == 30);		/* wall charger: 1.5 A */
	chip[0x1307] = 0; polls(1); CHECK(chip[0x1370] == 10);		/* not known yet: 0.5 A */
	chip[0x1307] = 1; chip[0x1308] = 0x10; polls(1); CHECK(chip[0x1370] == 10);

	temp_mdeg = 45000; polls(1); CHECK(ON);
	temp_mdeg = 45200; polls(1); CHECK(!ON);
	temp_mdeg = 44000; polls(1); CHECK(!ON);			/* only again below 43 */
	temp_mdeg = 42900; polls(1); CHECK(ON);
	temp_mdeg = 14000; polls(1); CHECK(ON && chip[0x1061] == 20);	/* cool: 1 A */
	temp_mdeg = 4900; polls(1); CHECK(!ON);
	temp_mdeg = 6000; polls(1); CHECK(!ON);
	temp_mdeg = 7100; polls(1); CHECK(ON);
	temp_mdeg = 30000; fail_temp = 1; polls(1); CHECK(!ON); fail_temp = 0; polls(1); CHECK(ON);
	temp_mdeg = -40000; polls(1); CHECK(!ON); temp_mdeg = 30000;	/* sensor open */
	polls(1); chip[0x1210] = 4; polls(1); CHECK(!ON); chip[0x1210] = 0x20; polls(1); CHECK(!ON); chip[0x1210] = 0; polls(1); CHECK(ON);
	battery(4420000, 100000); polls(1); CHECK(!ON); battery(1000000, 0); polls(1); CHECK(!ON); battery(4000000, 300000); polls(1); CHECK(ON);

	p = pets; fail_write = 1; polls(3); CHECK(pets == p); fail_write = 0;	/* errors: the watchdog is left to stop it */

	/* One hour at 1 A is about 20 %, one hour of use at 0.5 A about 10 %. */
	c->have_charge = false; battery(3860500 + 120000, 1000000); polls(1); p = capacity(c); polls(360); i = capacity(c); printf("charging 1 h: %d %% -> %d %%\n", p, i); CHECK(i > p + 12 && i < p + 22);
	battery(3950000, -500000); p = capacity(c); polls(360); i = capacity(c); printf("using 1 h: %d %% -> %d %%\n", p, i); CHECK(i < p - 5 && i > p - 15);
	put16(0x4882, 0x8000); polls(1); CHECK(c->ua == -500000 || abs(c->ua + 500000) < 1000);

	chip[0x1006] = ST_TERMINATE; polls(1); CHECK(c->status == POWER_SUPPLY_STATUS_FULL);
	chip[0x1310] = 0; polls(1); CHECK(c->status == POWER_SUPPLY_STATUS_DISCHARGING);
	battery(3200000, -500000); polls(2); CHECK(!powered_off); polls(1); CHECK(powered_off == 1); polls(5); CHECK(powered_off == 1);
	powered_off = 0; battery(3600000, -500000); polls(1); battery(0, 0); polls(5); CHECK(!powered_off);	/* nonsense never switches off */

	battery(4000000, 0); pm7250b_shutdown(&pdev);
	for (i = 0; i < ARRAY_SIZE(saved_regs); i++) CHECK(chip[saved_regs[i]] == before[saved_regs[i]]);
	puts(failed ? "FAIL" : "PASS: the charger driver decides as intended");
	return !!failed;
}
