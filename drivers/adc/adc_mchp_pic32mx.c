/*
 * Copyright (c) 2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX 10-bit SAR ADC driver (DS60001156K §23, Table 32-37).
 * AN0..AN15 map to PORTB<15:0> on the MX795; conversions are triggered by
 * software (SSRC=000) with a busy-wait acquisition time.
 */

#define DT_DRV_COMPAT microchip_pic32mx_adc

#include <errno.h>
#include <stdint.h>

#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>

#include <zephyr/dt-bindings/clock/mchp_pic32mx_clock.h>
#include <pic32mx_regs.h>

#define ADC_NUM_CHANNELS  16U
#define ADC_CONV_TRIES    100000U
#define ADC_ACQ_DEFAULT_US 50U
#define ADC_TAD_TARGET_HZ 312500U /* TAD ~= 3.2 us */

struct adc_pic32mx_data {
	struct k_mutex lock;
	uint32_t pbclk;
	uint16_t acq_us[ADC_NUM_CHANNELS];
};

static int adc_pic32mx_acq_us(uint16_t acq_time, uint16_t *acq_us)
{
	if (acq_time == ADC_ACQ_TIME_DEFAULT) {
		*acq_us = ADC_ACQ_DEFAULT_US;
		return 0;
	}
	if (ADC_ACQ_TIME_UNIT(acq_time) == ADC_ACQ_TIME_MICROSECONDS) {
		*acq_us = ADC_ACQ_TIME_VALUE(acq_time);
		return (*acq_us != 0U) ? 0 : -EINVAL;
	}
	return -ENOTSUP;
}

static int adc_pic32mx_channel_setup(const struct device *dev,
				     const struct adc_channel_cfg *channel_cfg)
{
	struct adc_pic32mx_data *data = dev->data;
	uint16_t acq_us;
	int ret;

	if (channel_cfg->channel_id >= ADC_NUM_CHANNELS) {
		return -EINVAL;
	}
	if (channel_cfg->gain != ADC_GAIN_1 ||
	    channel_cfg->reference != ADC_REF_VDD_1 ||
	    channel_cfg->differential != 0U) {
		return -ENOTSUP;
	}
	ret = adc_pic32mx_acq_us(channel_cfg->acquisition_time, &acq_us);
	if (ret < 0) {
		return ret;
	}

	k_mutex_lock(&data->lock, K_FOREVER);
	/* Analog input requires TRIS=1 (DS60001156K §12.1.3). All ANx pins
	 * are on PORTB for the MX795.
	 */
	PIC32MX_REG(PIC32MX_TRISBSET) = BIT(channel_cfg->channel_id);
	PIC32MX_REG(PIC32MX_AD1PCFG) &= ~BIT(channel_cfg->channel_id);
	data->acq_us[channel_cfg->channel_id] = acq_us;
	k_mutex_unlock(&data->lock);
	return 0;
}

static int adc_pic32mx_convert(uint8_t channel, uint16_t acq_us,
			       uint16_t *sample)
{
	uint32_t tries = ADC_CONV_TRIES;

	PIC32MX_REG(PIC32MX_AD1CHS) = channel << AD1CHS_CH0SA_SHIFT;
	PIC32MX_REG(PIC32MX_AD1CON1) |= AD1CON1_SAMP;
	k_busy_wait(acq_us);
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

static int adc_pic32mx_read(const struct device *dev,
			    const struct adc_sequence *sequence)
{
	struct adc_pic32mx_data *data = dev->data;
	uint16_t *buffer = sequence->buffer;
	uint32_t channels = sequence->channels;
	int ret = 0;

	if (sequence->options != NULL || sequence->oversampling != 0U ||
	    (sequence->resolution != 0U && sequence->resolution != 10U) ||
	    (channels & ~((1U << ADC_NUM_CHANNELS) - 1U)) != 0U ||
	    buffer == NULL) {
		return -EINVAL;
	}
	if (sequence->buffer_size <
	    (size_t)POPCOUNT(channels) * sizeof(uint16_t)) {
		return -EINVAL;
	}

	k_mutex_lock(&data->lock, K_FOREVER);
	for (uint8_t ch = 0U; ch < ADC_NUM_CHANNELS; ch++) {
		uint16_t sample;

		if ((channels & BIT(ch)) == 0U) {
			continue;
		}
		ret = adc_pic32mx_convert(ch, data->acq_us[ch], &sample);
		if (ret < 0) {
			break;
		}
		*buffer++ = sample;
	}
	k_mutex_unlock(&data->lock);
	return ret;
}

static int adc_pic32mx_init(const struct device *dev)
{
	struct adc_pic32mx_data *data = dev->data;
	uint32_t adcs;

	k_mutex_init(&data->lock);
	(void)clock_control_get_rate(
		DEVICE_DT_GET(DT_INST_CLOCKS_CTLR(0)),
		(clock_control_subsys_t)PIC32MX_CLK_PBCLK, &data->pbclk);

	/* TAD = 2 * TPB * (ADCS + 1); target ~3.2 us (AD50 min 65 ns). */
	adcs = (data->pbclk / (2U * ADC_TAD_TARGET_HZ)) - 1U;
	if (adcs > 255U) {
		adcs = 255U;
	}

	/* Manual trigger (SSRC=000), 16-bit integer result, AVDD/AVSS
	 * reference (VCFG=0), no scan.
	 */
	PIC32MX_REG(PIC32MX_AD1CON1) = 0U;
	PIC32MX_REG(PIC32MX_AD1CON2) = 0U;
	PIC32MX_REG(PIC32MX_AD1CON3) = (adcs << AD1CON3_ADCS_SHIFT) & 0xffU;
	PIC32MX_REG(PIC32MX_AD1CHS) = 0U;
	PIC32MX_REG(PIC32MX_AD1CSSL) = 0U;
	PIC32MX_REG(PIC32MX_AD1CON1) = AD1CON1_ON;
	k_busy_wait(5U); /* AD63: 2 us to stabilize analog stage */

	for (size_t ch = 0U; ch < ADC_NUM_CHANNELS; ch++) {
		data->acq_us[ch] = ADC_ACQ_DEFAULT_US;
	}
	return 0;
}

static const struct adc_driver_api adc_pic32mx_api = {
	.channel_setup = adc_pic32mx_channel_setup,
	.read = adc_pic32mx_read,
	.ref_internal = 0U,
};

static struct adc_pic32mx_data adc_pic32mx_data_0;

DEVICE_DT_INST_DEFINE(0, adc_pic32mx_init, NULL,
		      &adc_pic32mx_data_0, NULL,
		      POST_KERNEL, CONFIG_ADC_INIT_PRIORITY,
		      &adc_pic32mx_api);
