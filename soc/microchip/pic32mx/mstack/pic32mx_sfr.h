/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal PIC32MX795F512L USB OTG SFR declarations needed by M-Stack.
 * Register addresses and bit positions from Microchip DS61111E (PIC32MX
 * Family Reference Manual, Section 17 USB OTG) and DS61143H (data sheet).
 * Symbols are defined in pic32mx_sfr.S; this keeps the Zephyr fork free of
 * external header dependencies.
 */

#ifndef ZEPHYR_PIC32MX_MSTACK_SFR_H_
#define ZEPHYR_PIC32MX_MSTACK_SFR_H_

#include <stdint.h>

extern volatile uint32_t U1IR;
extern volatile uint32_t U1EIR;
extern volatile uint32_t U1IE;
extern volatile uint32_t U1EIE;
extern volatile uint32_t U1STAT;
extern volatile uint32_t U1CON;
extern volatile uint32_t U1ADDR;
extern volatile uint32_t U1BDTP1;
extern volatile uint32_t U1BDTP2;
extern volatile uint32_t U1BDTP3;
extern volatile uint32_t U1CNFG1;
extern volatile uint32_t U1CNFG2;
extern volatile uint32_t U1OTGCON;
extern volatile uint32_t U1PWRC;
/* U1EP0..U1EP15 are 16 contiguous 32-bit SFRs, stride 4 bytes. */
extern volatile uint32_t pic32mx_u1ep[16] __asm__("U1EP0");
#define U1EP0 pic32mx_u1ep[0]
extern volatile uint32_t IFS1;
extern volatile uint32_t IEC1;

typedef struct {
	unsigned URSTIF:1;
	unsigned UERRIF:1;
	unsigned SOFIF:1;
	unsigned TRNIF:1;
	unsigned IDLEIF:1;
	unsigned RESUMEIF:1;
	unsigned ATTACHIF:1;
	unsigned STALLIF:1;
} __U1IRbits_t;

typedef struct {
	unsigned URSTIE:1;
	unsigned UERRIE:1;
	unsigned SOFIE:1;
	unsigned TRNIE:1;
	unsigned IDLEIE:1;
	unsigned RESUMEIE:1;
	unsigned ATTACHIE:1;
	unsigned STALLIE:1;
} __U1IEbits_t;

typedef struct {
	unsigned USBEN:1;
	unsigned PPBRST:1;
	unsigned RESUME:1;
	unsigned HOSTEN:1;
	unsigned USBRST:1;
	unsigned PKTDIS:1;
	unsigned SE0:1;
	unsigned JSTATE:1;
} __U1CONbits_t;

typedef struct {
	unsigned :2;
	unsigned PPBI:1;
	unsigned DIR:1;
	unsigned ENDPT:4;
} __U1STATbits_t;

typedef struct {
	unsigned EPHSHK:1;
	unsigned EPSTALL:1;
	unsigned EPTXEN:1;
	unsigned EPRXEN:1;
	unsigned EPCONDIS:1;
} __U1EP1bits_t;

typedef struct {
	unsigned USBPWR:1;
	unsigned USUSPEND:1;
	unsigned :1;
	unsigned USBBUSY:1;
	unsigned USLPGRD:1;
} __U1PWRCbits_t;

typedef struct {
	unsigned :25;
	unsigned USBIF:1;
} __IFS1bits_t;

typedef struct {
	unsigned :25;
	unsigned USBIE:1;
} __IEC1bits_t;

extern volatile __U1IRbits_t U1IRbits __asm__("U1IR");
extern volatile __U1IEbits_t U1IEbits __asm__("U1IE");
extern volatile __U1CONbits_t U1CONbits __asm__("U1CON");
extern volatile __U1STATbits_t U1STATbits __asm__("U1STAT");
extern volatile __U1EP1bits_t U1EP1bits __asm__("U1EP0");
extern volatile __U1PWRCbits_t U1PWRCbits __asm__("U1PWRC");
extern volatile __IFS1bits_t IFS1bits __asm__("IFS1");
extern volatile __IEC1bits_t IEC1bits __asm__("IEC1");

#endif /* ZEPHYR_PIC32MX_MSTACK_SFR_H_ */
