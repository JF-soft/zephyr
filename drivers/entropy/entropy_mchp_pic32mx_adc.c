/*
 * Copyright (c) 2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX ADC-noise entropy source (DS60001156K §23). The MX795 has no TRNG:
 * thermal/quantization noise on an unconnected analog input is sampled with
 * the 10-bit SAR ADC, health-checked and conditioned before seeding a PRNG.
 * Not a certified TRNG; validate min-entropy on hardware before TLS use.
 */

#define DT_DRV_COMPAT microchip_pic32mx_adc_entropy

#include <errno.h>
#include <stdint.h>

#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/entropy.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include <zephyr/dt-bindings/clock/mchp_pic32mx_clock.h>
#include <pic32mx_regs.h>

#define ADC_CHANNEL     DT_INST_PROP(0, microchip_adc_channel)
#define ADC_CLOCK_DEV   DEVICE_DT_GET(DT_NODELABEL(pic32mx_clock))

/* DS60001156K Register 23-3: ADCS = 63 -> TAD = 2 * TPB * 64 = 128 * TPB
 * (3.2 us at PBCLK 40 MHz), above the 65 ns AD50 minimum.
 */
#define AD1CON3_ADCS_63  (63U << AD1CON3_ADCS_SHIFT)

/* Acquisition and conversion timing (DS60001156K Table 32-37). */
#define ADC_ACQ_BASE_US  50U
#define ADC_ACQ_JITTER   0x1FU
#define ADC_DONE_TRIES   100000U

/* Condition 16 ADC samples (2 LSBs each = 32 raw bits) into one byte. */
#define RAW_SAMPLES_PER_BYTE 16U
#define RAW_BITS_PER_BYTE    (RAW_SAMPLES_PER_BYTE * 2U)

/* NIST SP 800-90B style health limits on the raw bit stream. */
#define RCT_CUTOFF       16U  /* max consecutive equal bits */
#define APT_WINDOW       64U  /* bits per adaptive proportion window */
#define APT_ONES_MIN     10U
#define APT_ONES_MAX     54U

BUILD_ASSERT(ADC_CHANNEL < 16U, "PIC32MX ADC channel must be AN0..AN15");

struct entropy_pic32mx_adc_data {
	uint32_t pbclk;
};

static int entropy_pic32mx_adc_sample(uint16_t *sample)
{
	uint32_t tries = ADC_DONE_TRIES;

	PIC32MX_REG(PIC32MX_AD1CON1) |= AD1CON1_SAMP;
	k_busy_wait(ADC_ACQ_BASE_US);
	PIC32MX_REG(PIC32MX_AD1CON1) &= ~AD1CON1_SAMP;

	while (--tries != 0U &&
	       (PIC32MX_REG(PIC32MX_AD1CON1) & AD1CON1_DONE) == 0U) {
	}
	if (tries == 0U) {
		return -ETIMEDOUT;
	}

	/* Reading ADC1BUF0 clears the conversion-done condition. */
	*sample = (uint16_t)PIC32MX_REG(PIC32MX_ADC1BUF0) & 0x3ffU;
	PIC32MX_REG(PIC32MX_AD1CON1) &= ~AD1CON1_DONE;
	return 0;
}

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
	struct entropy_pic32mx_adc_data *data = dev->data;
	uint32_t crc = 0x9e3779b9U;
	int run_bit = -1;
	uint32_t run_len = 0U;
	uint32_t apt_ones = 0U;
	uint32_t apt_bits = 0U;
	uint8_t acq_jitter = 0U;

	ARG_UNUSED(data);

	if (length == 0U) {
		return 0;
	}

	for (uint16_t i = 0U; i < length; i++) {
		for (uint32_t s = 0U; s < RAW_SAMPLES_PER_BYTE; s++) {
			uint16_t sample;
			int ret;

			/* Variable acquisition delay decorrelates periodic
			 * interference using the previous sample's noise.
			 */
			if (acq_jitter != 0U) {
				k_busy_wait(acq_jitter);
			}
			ret = entropy_pic32mx_adc_sample(&sample);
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

	(void)clock_control_get_rate(ADC_CLOCK_DEV,
				     (clock_control_subsys_t)PIC32MX_CLK_PBCLK,
				     &data->pbclk);

	/* Analog input on PORTB (AN0..AN15 = RB0..RB15 on MX795). */
	PIC32MX_REG(PIC32MX_TRISBSET) = BIT(ADC_CHANNEL);
	PIC32MX_REG(PIC32MX_AD1PCFG) &= ~BIT(ADC_CHANNEL);

	/* Manual conversion trigger (SSRC=000), 16-bit integer format,
	 * AVDD/AVSS reference, no input scan.
	 */
	PIC32MX_REG(PIC32MX_AD1CON1) = 0U;
	PIC32MX_REG(PIC32MX_AD1CON2) = 0U;
	PIC32MX_REG(PIC32MX_AD1CON3) = AD1CON3_ADCS_63;
	PIC32MX_REG(PIC32MX_AD1CHS) = ADC_CHANNEL << AD1CHS_CH0SA_SHIFT;
	PIC32MX_REG(PIC32MX_AD1CSSL) = 0U;
	PIC32MX_REG(PIC32MX_AD1CON1) = AD1CON1_ON;
	k_busy_wait(5U); /* AD63: 2 us to stabilize analog stage */

	return 0;
}

static const struct entropy_driver_api entropy_pic32mx_adc_api = {
	.get_entropy = entropy_pic32mx_adc_get_entropy,
};

static struct entropy_pic32mx_adc_data entropy_pic32mx_adc_data_0;

DEVICE_DT_INST_DEFINE(0, entropy_pic32mx_adc_init, NULL,
		      &entropy_pic32mx_adc_data_0, NULL,
		      PRE_KERNEL_1, CONFIG_ENTROPY_INIT_PRIORITY,
		      &entropy_pic32mx_adc_api);
