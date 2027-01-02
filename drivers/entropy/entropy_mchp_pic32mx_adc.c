/*
 * Copyright (c) 2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX ADC-noise entropy consumer (DS60001156K §23). The MX795 has no
 * TRNG: thermal/quantization noise on an unconnected analog input is sampled
 * through the standard ADC API, health-checked and conditioned before
 * seeding a PRNG. Not a certified TRNG; validate min-entropy on hardware
 * before TLS use.
 */

#define DT_DRV_COMPAT microchip_pic32mx_adc_entropy

#include <errno.h>
#include <stdint.h>

#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/entropy.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>

/* Condition 16 ADC samples (2 LSBs each = 32 raw bits) into one byte. */
#define RAW_SAMPLES_PER_BYTE 16U

/* NIST SP 800-90B style health limits on the raw bit stream. */
#define RCT_CUTOFF       16U  /* max consecutive equal bits */
#define APT_WINDOW       64U  /* bits per adaptive proportion window */
#define APT_ONES_MIN     10U
#define APT_ONES_MAX     54U
#define ADC_ACQ_JITTER   0x1FU

struct entropy_pic32mx_adc_data {
	struct adc_dt_spec channel;
};

/* Reflected CRC-32C over one raw bit, followed by a 32-bit finalizer for
 * output whitening. Conditioning is linear in the raw bits; the 4:1
 * compression (32 raw bits -> 8 output bits) is conservative but does not
 * replace min-entropy measurement.
 */
static uint8_t entropy_pic32mx_adc_condition(uint32_t crc)
{
	uint32_t v = crc;

	v ^= v >> 16;
	v *= 0x85ebca6bU;
	v ^= v >> 13;
	v *= 0xc2b2ae35U;
	v ^= v >> 16;

	return (uint8_t)(v >> 24);
}

static int entropy_pic32mx_adc_get_entropy(const struct device *dev,
					   uint8_t *buffer, uint16_t length)
{
	const struct entropy_pic32mx_adc_data *data = dev->data;
	uint32_t crc = 0x9e3779b9U;
	int run_bit = -1;
	uint32_t run_len = 0U;
	uint32_t apt_ones = 0U;
	uint32_t apt_bits = 0U;
	uint8_t acq_jitter = 0U;

	if (length == 0U) {
		return 0;
	}

	for (uint16_t i = 0U; i < length; i++) {
		for (uint32_t s = 0U; s < RAW_SAMPLES_PER_BYTE; s++) {
			uint16_t sample;
			struct adc_sequence seq = {
				.channels = BIT(data->channel.channel_id),
				.buffer = &sample,
				.buffer_size = sizeof(sample),
				.resolution = 10U,
			};
			int ret;

			/* Variable delay decorrelates periodic interference
			 * using the previous sample's noise.
			 */
			if (acq_jitter != 0U) {
				k_busy_wait(acq_jitter);
			}
			ret = adc_read_dt(&data->channel, &seq);
			if (ret < 0) {
				return ret;
			}
			acq_jitter = (uint8_t)(sample & ADC_ACQ_JITTER);

			for (uint32_t b = 0U; b < 2U; b++) {
				uint32_t bit = (sample >> b) & 1U;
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
		}
		buffer[i] = entropy_pic32mx_adc_condition(crc);
	}
	return 0;
}

static int entropy_pic32mx_adc_init(const struct device *dev)
{
	struct entropy_pic32mx_adc_data *data = dev->data;

	if (!adc_is_ready_dt(&data->channel)) {
		return -ENODEV;
	}
	return adc_channel_setup_dt(&data->channel);
}

static const struct entropy_driver_api entropy_pic32mx_adc_api = {
	.get_entropy = entropy_pic32mx_adc_get_entropy,
};

static struct entropy_pic32mx_adc_data entropy_pic32mx_adc_data_0 = {
	.channel = ADC_DT_SPEC_INST_GET(0),
};

DEVICE_DT_INST_DEFINE(0, entropy_pic32mx_adc_init, NULL,
		      &entropy_pic32mx_adc_data_0, NULL,
		      POST_KERNEL, CONFIG_ENTROPY_INIT_PRIORITY,
		      &entropy_pic32mx_adc_api);
