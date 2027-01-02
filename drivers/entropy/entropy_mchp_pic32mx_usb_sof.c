/*
 * Copyright (c) 2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX USB SOF phase-jitter entropy source. CP0 Count timestamps are
 * captured on USB Start-of-Frame interrupts (host crystal, 1 ms) and
 * compared against the PIC32 crystal/PLL (40 MHz). Health-checked and
 * conditioned; not a certified TRNG (validate min-entropy on hardware
 * before TLS use).
 */

#define DT_DRV_COMPAT microchip_pic32mx_usb_sof_entropy

#include <errno.h>
#include <stdint.h>

#include <zephyr/drivers/entropy.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>

#include <usb_sof_jitter.h>

/* CP0 Count SOF interval is ~40000 ticks (1 ms at 40 MHz). Reject gaps
 * caused by dropped SOFs or a suspended/disconnected host.
 */
#define SOF_DELTA_MIN      39000U
#define SOF_DELTA_MAX      41000U
#define SOF_BITS_PER_EVENT 2U
#define SOF_EVENTS_PER_BYTE 8U

/* NIST SP 800-90B style health limits on the raw bit stream. */
#define RCT_CUTOFF         16U  /* max consecutive equal bits */
#define APT_WINDOW         64U  /* bits per adaptive proportion window */
#define APT_ONES_MIN       10U
#define APT_ONES_MAX       54U
#define STUCK_DELTA_CUTOFF 32U  /* max identical consecutive deltas */
#define SOF_WAIT_TRIES     2000U /* 2000 * 50 us = 100 ms timeout */

static int entropy_pic32mx_sof_next_delta(uint32_t *delta)
{
	uint32_t prev;
	uint32_t count;
	uint32_t tries = SOF_WAIT_TRIES;

	if (pic32mx_usb_sof_next_count(&prev) < 0) {
		do {
			k_busy_wait(50U);
		} while ((pic32mx_usb_sof_next_count(&prev) < 0) &&
			 (--tries != 0U));
		if (tries == 0U) {
			return -ETIMEDOUT;
		}
	}

	tries = SOF_WAIT_TRIES;
	do {
		if (pic32mx_usb_sof_next_count(&count) == 0) {
			uint32_t d = count - prev;

			if ((d >= SOF_DELTA_MIN) && (d <= SOF_DELTA_MAX)) {
				*delta = d;
				return 0;
			}
			prev = count;
		} else {
			k_busy_wait(50U);
		}
	} while (--tries != 0U);

	return -ETIMEDOUT;
}

/* Reflected CRC-32C over one raw bit, followed by a 32-bit finalizer for
 * output whitening. 16 raw bits (~11 bits of measured min-entropy) are
 * compressed into 8 output bits (2:1); this is conservative but does not
 * replace a formal min-entropy assessment.
 */
static uint8_t entropy_pic32mx_sof_condition(uint32_t crc)
{
	uint32_t v = crc;

	v ^= v >> 16;
	v *= 0x85ebca6bU;
	v ^= v >> 13;
	v *= 0xc2b2ae35U;
	v ^= v >> 16;

	return (uint8_t)(v >> 24);
}

static int entropy_pic32mx_sof_get_entropy(const struct device *dev,
					   uint8_t *buffer, uint16_t length)
{
	uint32_t crc = 0x9e3779b9U;
	int run_bit = -1;
	uint32_t run_len = 0U;
	uint32_t apt_ones = 0U;
	uint32_t apt_bits = 0U;
	uint32_t stuck_len = 0U;
	uint32_t prev_delta = 0U;
	uint32_t events = 0U;
	int ret = 0;

	ARG_UNUSED(dev);

	if (length == 0U) {
		return 0;
	}

	for (uint16_t i = 0U; i < length; i++) {
		events = 0U;
		while (events < SOF_EVENTS_PER_BYTE) {
			uint32_t delta;

			ret = entropy_pic32mx_sof_next_delta(&delta);
			if (ret < 0) {
				return ret;
			}
			if ((stuck_len > 0U) && (delta == prev_delta)) {
				stuck_len++;
			} else {
				stuck_len = 1U;
			}
			prev_delta = delta;
			if (stuck_len >= STUCK_DELTA_CUTOFF) {
				return -EIO;
			}

			for (uint32_t b = 0U; b < SOF_BITS_PER_EVENT; b++) {
				uint32_t bit = (delta >> b) & 1U;
				uint32_t mix = (crc ^ bit) & 1U;

				crc = (crc >> 1) ^
				      (mix != 0U ? 0x82f63b78U : 0U);

				if ((int)bit == run_bit) {
					run_len++;
				} else {
					run_bit = (int)bit;
					run_len = 1U;
				}
				if (run_len >= RCT_CUTOFF) {
					return -EIO;
				}

				apt_ones += bit;
				apt_bits++;
				if (apt_bits == APT_WINDOW) {
					if ((apt_ones < APT_ONES_MIN) ||
					    (apt_ones > APT_ONES_MAX)) {
						return -EIO;
					}
					apt_ones = 0U;
					apt_bits = 0U;
				}
			}
			events++;
		}
		buffer[i] = entropy_pic32mx_sof_condition(crc);
	}
	return 0;
}

static int entropy_pic32mx_sof_init(const struct device *dev)
{
	ARG_UNUSED(dev);
	return 0;
}

static const struct entropy_driver_api entropy_pic32mx_sof_api = {
	.get_entropy = entropy_pic32mx_sof_get_entropy,
};

DEVICE_DT_INST_DEFINE(0, entropy_pic32mx_sof_init, NULL,
		      NULL, NULL, POST_KERNEL,
		      CONFIG_ENTROPY_INIT_PRIORITY,
		      &entropy_pic32mx_sof_api);
