/*
 * Copyright (c) 2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * Basic API tests for PIC32MX Type B 16-bit and 32-bit counter drivers.
 * Alarm channels, guard periods and calibration are not implemented by these
 * drivers (channels = 0) and are intentionally not exercised here.
 */

#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/drivers/counter.h>
#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>

#include <pic32mx_regs.h>

#define DEVS_FOR_COMPAT(compat) \
	DT_FOREACH_STATUS_OKAY(compat, DEVICE_DT_GET_COMMA)

static const struct device *const devs[] = {
	DEVS_FOR_COMPAT(microchip_pic32mx_timer16)
	DEVS_FOR_COMPAT(microchip_pic32mx_timer32)
};

static const uint32_t pic32mx_prescalers[8] = {
	1U, 2U, 4U, 8U, 16U, 32U, 64U, 256U
};

static atomic_val_t top_calls;

static void top_cb(const struct device *dev, void *user_data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(user_data);

	atomic_inc(&top_calls);
}

static uint32_t expected_freq(uint32_t prescaler)
{
	uint32_t pbdiv = (PIC32MX_REG(PIC32MX_OSCCON) & OSCCON_PBDIV_MASK) >>
			 OSCCON_PBDIV_SHIFT;
	uint32_t pbclk = (2U * CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC) >> pbdiv;

	return pbclk / pic32mx_prescalers[prescaler];
}

#define ASSERT_FREQ(node_id)						\
	zassert_equal(counter_get_frequency(DEVICE_DT_GET(node_id)),	\
		      expected_freq(DT_PROP(node_id, prescaler)),	\
		      "%s: unexpected frequency", DEVICE_DT_GET(node_id)->name);

#define ASSERT_TOP_CB(node_id)						\
	{ \
		const struct device *dev = DEVICE_DT_GET(node_id);	\
		struct counter_top_cfg cfg = {				\
			.ticks = counter_get_frequency(dev) / 10U,	\
			.callback = top_cb,				\
			.flags = COUNTER_TOP_CFG_DONT_RESET,		\
		};							\
		struct counter_top_cfg stop_cfg = {			\
			.ticks = counter_get_max_top_value(dev),	\
			.flags = COUNTER_TOP_CFG_DONT_RESET,		\
		};							\
									\
		zassert_true(cfg.ticks <= counter_get_max_top_value(dev), \
			     "%s: ticks exceed max_top", dev->name);	\
		zassert_ok(counter_reset(dev), "%s: reset", dev->name);	\
		zassert_ok(counter_start(dev), "%s: start", dev->name);	\
		atomic_set(&top_calls, 0); \
		zassert_ok(counter_set_top_value(dev, &cfg),		\
			   "%s: set_top_value", dev->name);		\
		k_msleep(250);						\
		zassert_true(atomic_get(&top_calls) >= 2, \
			     "%s: expected >=2 top callbacks, got %u",	\
			     dev->name, (uint32_t)atomic_get(&top_calls)); \
		zassert_ok(counter_set_top_value(dev, &stop_cfg),	\
			   "%s: clear top callback", dev->name);	\
		zassert_ok(counter_stop(dev), "%s: stop", dev->name);	\
	}

ZTEST(pic32mx_counter, test_config_info)
{
	zassert_true(ARRAY_SIZE(devs) > 0, "No PIC32MX counter enabled");

	for (size_t i = 0; i < ARRAY_SIZE(devs); i++) {
		const struct device *dev = devs[i];
		uint32_t max_top = counter_get_max_top_value(dev);

		zassert_true(device_is_ready(dev), "%s: not ready", dev->name);
		zassert_equal(counter_get_num_of_channels(dev), 0,
			      "%s: unexpected alarm channels", dev->name);
		zassert_true(counter_is_counting_up(dev),
			     "%s: not counting up", dev->name);
		zassert_true((max_top == 0xFFFFU) || (max_top == 0xFFFFFFFFU),
			     "%s: unexpected max_top %u", dev->name, max_top);
		zassert_true(counter_get_frequency(dev) > 0,
			     "%s: zero frequency", dev->name);
	}

	DT_FOREACH_STATUS_OKAY(microchip_pic32mx_timer16, ASSERT_FREQ);
	DT_FOREACH_STATUS_OKAY(microchip_pic32mx_timer32, ASSERT_FREQ);
}

ZTEST(pic32mx_counter, test_top_callback)
{
	DT_FOREACH_STATUS_OKAY(microchip_pic32mx_timer16, ASSERT_TOP_CB);
	DT_FOREACH_STATUS_OKAY(microchip_pic32mx_timer32, ASSERT_TOP_CB);
}

ZTEST(pic32mx_counter, test_set_top_value_late)
{
	for (size_t i = 0; i < ARRAY_SIZE(devs); i++) {
		const struct device *dev = devs[i];
		struct counter_top_cfg cfg = {
			.ticks = MIN(counter_get_frequency(dev) / 2U,
				     counter_get_max_top_value(dev)),
			.flags = COUNTER_TOP_CFG_DONT_RESET,
		};
		uint32_t cur;

		zassert_ok(counter_start(dev), "%s: start", dev->name);
		zassert_ok(counter_set_top_value(dev, &cfg),
			   "%s: set_top_value", dev->name);
		k_busy_wait(2000);

		/* New top below current counter with DONT_RESET: -ETIME. */
		zassert_ok(counter_get_value(dev, &cur), "%s: get_value",
			   dev->name);
		cfg.ticks = cur / 2U;
		zassert_true(cfg.ticks > 0U, "%s: counter too small",
			     dev->name);
		zassert_equal(counter_set_top_value(dev, &cfg), -ETIME,
			      "%s: expected -ETIME", dev->name);
		zassert_ok(counter_get_value(dev, &cur), "%s: get_value",
			   dev->name);
		zassert_true(cur >= cfg.ticks, "%s: counter was reset",
			     dev->name);

		/* RESET_WHEN_LATE: still -ETIME, but counter reset. */
		cfg.flags |= COUNTER_TOP_CFG_RESET_WHEN_LATE;
		zassert_equal(counter_set_top_value(dev, &cfg), -ETIME,
			      "%s: expected -ETIME with reset", dev->name);
		zassert_ok(counter_get_value(dev, &cur), "%s: get_value",
			   dev->name);
		zassert_true(cur < cfg.ticks, "%s: counter not reset",
			     dev->name);

		zassert_ok(counter_stop(dev), "%s: stop", dev->name);
	}
}

ZTEST_SUITE(pic32mx_counter, NULL, NULL, NULL, NULL, NULL);
