/*
 * Copyright (c) 2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * CP0 Count timestamps captured on USB Start-of-Frame interrupts (M-Stack).
 * Enabled by CONFIG_PIC32MX_USB_SOF_JITTER.
 */

#ifndef ZEPHYR_SOC_MICROCHIP_PIC32MX_USB_SOF_JITTER_H_
#define ZEPHYR_SOC_MICROCHIP_PIC32MX_USB_SOF_JITTER_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Pop the next CP0 Count SOF timestamp; returns -EAGAIN if none queued. */
int pic32mx_usb_sof_next_count(uint32_t *count);

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_SOC_MICROCHIP_PIC32MX_USB_SOF_JITTER_H_ */
