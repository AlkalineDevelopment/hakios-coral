/*
 * The Pixel 4 XL's Bluetooth: the WCN3990 beside its Wi-Fi, on serial engine 13 (qupv3_se13_4uart in Google's tree).
 * The wiring is as on iPadOS-nabu's tablet. No pin enables the part: it starts with its supplies and two pulses.
 */
#ifndef CORAL_BT_H
#define CORAL_BT_H

/* What HakiOS's board description would say. Constant, so that no other file has to change. */
static const struct {
	uint64_t serial_engine, wrapper;
	uint32_t clocks[3], clock_source, vote_register;
	uint8_t votes[5], uart_pins[4], uart_function;
	int16_t sw_ctrl, enable_gpio;
	uint16_t enable_ppid;
	uint8_t supply_count;
	bool qca6390, wcn3990;
	const char *supplies[8], *rf_clock;
	uint16_t supply_mv[8];
	const char *firmware, *rampatch, *nvm;
} coral_bt = {
	.serial_engine = 0x00c8c000, .wrapper = 0x00cc0000,
	.clocks = { 0x1e004, 0x1e008, 0x1e4d4 }, .clock_source = 0x1e4d8, .vote_register = 0x52014,
	.votes = { 32, 32, 2, 1, 7 }, .uart_pins = { 43, 44, 45, 46 }, .uart_function = 1,
	.sw_ctrl = -1, .enable_gpio = -1, .supply_count = 3, .wcn3990 = true,
	.supplies = { "ldoa7", "ldoc2", "ldoc11" }, .supply_mv = { 1800, 1304, 3312 },
};
#define CORAL_GCC       0x00100000u

/* The SM8150's pins lie in four blocks. These four are in the one at 0x03500000, a page each, and only they are mapped. */
#define CORAL_BT_PINS   0x0352b000u
#define TLMM_SIZE       0x4000u
#define GPIO_CFG(n)     (tlmm + 0x1000ul * ((n) - 43u))
#define GPIO_IO(n)      (GPIO_CFG(n) + 4)
#define PULL_NONE       0
#define PULL_DOWN       1
#define PULL_UP         3
#define CFG_FUNCTION(f) ((uint32_t)(f) << 2)
#define CFG_OUTPUT      (1u << 9)
#define CFG_GPIO_MASK   0x3ffu
#define IO_PAD          (1u << 0)
#define IO_LATCH        (1u << 1)
_Static_assert(CORAL_BT_PINS == 0x03000000u + 0x500000u + 43u * 0x1000u, "pin 43's page");

/* Bit 11: an island may hold the pin. Bit 12 takes it. */
static inline uint32_t
sm8150_gpio_ownership(uint32_t cfg)
{
	return cfg & (1u << 11) ? 1u << 12 : 0;
}

static inline void
gpio_configure(unsigned pin, unsigned function, unsigned pull, unsigned ma, bool output)
{
	wr(GPIO_CFG(pin), pull | CFG_FUNCTION(function) | (ma / 2 - 1) << 6 | (output ? CFG_OUTPUT : 0));
}

static inline void
gpio_set(unsigned pin, bool high)
{
	wr(GPIO_IO(pin), high ? 2 : 0);
}

static inline bool
gpio_get(unsigned pin)
{
	return rd(GPIO_IO(pin)) & 1;
}

/* mpss.c: the buses under these registers, and the files of the vendor partition that the kernel carries */
extern bool coral_buses_for_bluetooth(void);
extern const uint8_t *coral_radio_file(const char *name, uint64_t *size);

#endif
