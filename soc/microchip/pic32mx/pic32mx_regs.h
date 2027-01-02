/*
 * Copyright (c) 2026-2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX795F512L central SFR map and bit definitions. All addresses are
 * KSEG1 virtual (0xBF80_0000 / 0xBF88_0000) and are used as full absolute
 * values with PIC32MX_REG(): MIPS GCC folds BASE + large offset into a
 * truncated 16-bit immediate in volatile store instructions.
 *
 * Bit-manipulation aliases on PIC32MX SFRs are at +0x4 (CLR), +0x8 (SET)
 * and +0xC (INV) from the base address (DS60001156K §12.1.1).
 *
 * Sources: DS60001156K (§7, §11-14, §23, §29), DS61108E (§8),
 * DS61112F (§6), DS61155A (§35) and NuttX pic32mx_int.h.
 *
 * Contents:
 *   1. Core, oscillator and configuration words
 *   2. Interrupt controller (EIC)
 *   3. I/O ports and Change Notice
 *   4. 10-bit SAR ADC
 *   5. Timers
 *   6. USB OTG device controller
 *   7. Ethernet MAC and DMA
 */

#ifndef ZEPHYR_SOC_MICROCHIP_PIC32MX_REGS_H_
#define ZEPHYR_SOC_MICROCHIP_PIC32MX_REGS_H_

#include <zephyr/sys/util.h>

#define PIC32MX_REG(addr)     (*(volatile uint32_t *)(addr))

/* 1. Core, oscillator and configuration words ---------------------------- */

#define PIC32MX_EBASE          0x9D000000U
#define PIC32MX_CAUSE_IV       0x00800000U
#define INTCTL_VS_32B          0x00000020U

/* Oscillator control (DS61112F Register 6-1). */
#define PIC32MX_OSCCON         0xBF80F000U
#define OSCCON_PBDIV_SHIFT     19
#define OSCCON_PBDIV_MASK      (0x3U << OSCCON_PBDIV_SHIFT)

#ifdef CONFIG_PIC32MX_HAS_USB_OTG
/* DEVCFG2 (DS60001156K Register 29-3): UPLLEN is active low. */
#define PIC32MX_DEVCFG2        0xBFC02FF4U
#define PIC32MX_DEVCFG2_UPLLEN BIT(15) /* 0 = USB PLL enabled */
#endif

/* 2. Interrupt controller (EIC, DS60001156K §7, DS61108E §8) ------------- */

#define PIC32MX_INTCON         0xBF881000U
#define PIC32MX_INTCONSET      0xBF881008U
#define PIC32MX_INTSTAT        0xBF881010U
#define PIC32MX_CHECON         0xBF884000U
#define INTCON_MVEC            BIT(12)

#define PIC32MX_IFS0           0xBF881030U
#define PIC32MX_IFS0CLR        0xBF881034U
#define PIC32MX_IFS0SET        0xBF881038U
#define PIC32MX_IFS1           0xBF881040U
#define PIC32MX_IFS1CLR        0xBF881044U
#define PIC32MX_IFS1SET        0xBF881048U
#define PIC32MX_IFS2           0xBF881050U
#define PIC32MX_IFS2CLR        0xBF881054U
#define PIC32MX_IFS2SET        0xBF881058U

#define PIC32MX_IEC0           0xBF881060U
#define PIC32MX_IEC0CLR        0xBF881064U
#define PIC32MX_IEC0SET        0xBF881068U
#define PIC32MX_IEC1           0xBF881070U
#define PIC32MX_IEC1CLR        0xBF881074U
#define PIC32MX_IEC1SET        0xBF881078U
#define PIC32MX_IEC2           0xBF881080U
#define PIC32MX_IEC2CLR        0xBF881084U
#define PIC32MX_IEC2SET        0xBF881088U

#define PIC32MX_IPC0           0xBF881090U
#define PIC32MX_IPC0CLR        0xBF881094U
#define PIC32MX_IPC0SET        0xBF881098U
#define PIC32MX_IPC1           0xBF8810A0U
#define PIC32MX_IPC1CLR        0xBF8810A4U
#define PIC32MX_IPC1SET        0xBF8810A8U
#define PIC32MX_IPC2           0xBF8810B0U
#define PIC32MX_IPC2CLR        0xBF8810B4U
#define PIC32MX_IPC2SET        0xBF8810B8U
#define PIC32MX_IPC3           0xBF8810C0U
#define PIC32MX_IPC3CLR        0xBF8810C4U
#define PIC32MX_IPC3SET        0xBF8810C8U
#define PIC32MX_IPC4           0xBF8810D0U
#define PIC32MX_IPC4CLR        0xBF8810D4U
#define PIC32MX_IPC4SET        0xBF8810D8U
#define PIC32MX_IPC5           0xBF8810E0U
#define PIC32MX_IPC5CLR        0xBF8810E4U
#define PIC32MX_IPC5SET        0xBF8810E8U
#define PIC32MX_IPC6           0xBF8810F0U
#define PIC32MX_IPC6CLR        0xBF8810F4U
#define PIC32MX_IPC6SET        0xBF8810F8U
#define PIC32MX_IPC7           0xBF881100U
#define PIC32MX_IPC7CLR        0xBF881104U
#define PIC32MX_IPC7SET        0xBF881108U
#define PIC32MX_IPC8           0xBF881110U
#define PIC32MX_IPC8CLR        0xBF881114U
#define PIC32MX_IPC8SET        0xBF881118U
#define PIC32MX_IPC9           0xBF881120U
#define PIC32MX_IPC9CLR        0xBF881124U
#define PIC32MX_IPC9SET        0xBF881128U
#define PIC32MX_IPC10          0xBF881130U
#define PIC32MX_IPC10CLR       0xBF881134U
#define PIC32MX_IPC10SET       0xBF881138U
#define PIC32MX_IPC11          0xBF881140U
#define PIC32MX_IPC11CLR       0xBF881144U
#define PIC32MX_IPC11SET       0xBF881148U
#define PIC32MX_IPC12          0xBF881150U
#define PIC32MX_IPC12CLR       0xBF881154U
#define PIC32MX_IPC12SET       0xBF881158U

/* Each IPCn holds four 8-bit priority/subpriority fields; priority is
 * bits <4:2> of the field for vector (n - 1) * 4 .. n * 4 - 1.
 */
#define PIC32MX_IPC_FIELD_SHIFT 8
#define PIC32MX_IPC_PRIO_SHIFT 2
#define PIC32MX_IPC_PRIO_MASK  (0x7U << PIC32MX_IPC_PRIO_SHIFT)
#define PIC32MX_IPC_PRIO_SHIFT_FOR(vec) \
	(((vec) % 4U) * PIC32MX_IPC_FIELD_SHIFT + PIC32MX_IPC_PRIO_SHIFT)

#define T1IF                   BIT(4)  /* IFS0<4> / IEC0<4>, EIC vector 4 */
#define CNIF                   BIT(0)  /* IFS1<0> / IEC1<0>, EIC vector 26 */

#ifdef CONFIG_PIC32MX_HAS_USB_OTG
#define PIC32MX_USB_IF         BIT(25) /* IFS1<25> / IEC1<25>, EIC vector 45 */
#endif

#ifdef CONFIG_PIC32MX_HAS_ETH
#define PIC32MX_ETH_IF         BIT(28) /* IFS1<28> / IEC1<28>, EIC vector 48 */
#endif

/* 3. I/O ports and Change Notice (DS60001156K §12, Table 12-14) ---------- */

#define PIC32MX_CNCON          0xBF8861C0U
#define PIC32MX_CNCONSET       0xBF8861C8U
#define PIC32MX_CNEN           0xBF8861D0U
#define PIC32MX_CNENSET        0xBF8861D8U
#define PIC32MX_CNENCLR        0xBF8861D4U
#define PIC32MX_CNPUE          0xBF8861E0U
#define PIC32MX_CNPUESET       0xBF8861E8U
#define PIC32MX_CNPUECLR       0xBF8861E4U
#define CNCON_ON               BIT(15)

/* AN0..AN15 are PORTB<15:0> on MX795. */
#define PIC32MX_TRISB          0xBF886040U
#define PIC32MX_TRISBCLR       0xBF886044U
#define PIC32MX_TRISBSET       0xBF886048U
#define PIC32MX_LATB           0xBF886060U
#define PIC32MX_LATBCLR        0xBF886064U
#define PIC32MX_LATBSET        0xBF886068U

/* LED1..LED3 = RD0..RD2 on DM320004. */
#define PIC32MX_TRISDCLR       0xBF8860C4U
#define PIC32MX_LATDCLR        0xBF8860E4U
#define PIC32MX_LATDSET        0xBF8860E8U
#define PIC32MX_LATDINV        0xBF8860ECU

/* 4. 10-bit SAR ADC (DS60001156K §23) ------------------------------------ */

#define PIC32MX_AD1CON1        0xBF809000U
#define PIC32MX_AD1CON2        0xBF809010U
#define PIC32MX_AD1CON3        0xBF809020U
#define PIC32MX_AD1CHS         0xBF809040U
#define PIC32MX_AD1CSSL        0xBF809050U
#define PIC32MX_AD1PCFG        0xBF809060U
#define PIC32MX_ADC1BUF0       0xBF809070U
#define AD1CON1_ON             BIT(15)
#define AD1CON1_SAMP           BIT(1)
#define AD1CON1_DONE           BIT(0)
#define AD1CON3_ADCS_SHIFT     0
#define AD1CHS_CH0SA_SHIFT     16

/* 5. Timers (DS60001156K §13/14) ----------------------------------------- */

/* Timer1, Type A. */
#define PIC32MX_T1CON          0xBF800600U
#define PIC32MX_TMR1           0xBF800610U
#define PIC32MX_PR1            0xBF800620U
#define T1CON_ON               BIT(15)
#define T1CON_TCKPS_SHIFT      4
#define T1CON_TCKPS_MASK       (0x3U << T1CON_TCKPS_SHIFT)

/* Timers 2..5, Type B: TMRx at +0x10, PRx at +0x20 from TxCON. */
#define PIC32MX_T2CON          0xBF800800U
#define PIC32MX_T3CON          0xBF800A00U
#define PIC32MX_T4CON          0xBF800C00U
#define PIC32MX_T5CON          0xBF800E00U
#define TXCON_ON               BIT(15)
#define TXCON_TCKPS_SHIFT      4
#define TXCON_TCKPS_MASK       (0x7U << TXCON_TCKPS_SHIFT)
#define TXCON_T32              BIT(3)  /* even timers only */
#define TXCON_TCS              BIT(1)

/* 6. USB OTG device controller (DS60001156K §11, Table 11-1) ------------- */

#ifdef CONFIG_PIC32MX_HAS_USB_OTG
/* BF88_5040..52E0; CLR/SET/INV aliases at +0x4/+0x8/+0xC.
 * U1IR, U1EIR, U1STAT and U1FRML/H have CLR only (or none) per Table 11-1.
 */
#define PIC32MX_U1OTGIR        0xBF885040U
#define PIC32MX_U1OTGIE        0xBF885050U
#define PIC32MX_U1OTGSTAT      0xBF885060U
#define PIC32MX_U1OTGCON       0xBF885070U
#define PIC32MX_U1PWRC         0xBF885080U
#define PIC32MX_U1IR           0xBF885200U
#define PIC32MX_U1IRCLR        0xBF885204U
#define PIC32MX_U1IE           0xBF885210U
#define PIC32MX_U1IECLR        0xBF885214U
#define PIC32MX_U1IESET        0xBF885218U
#define PIC32MX_U1EIR          0xBF885220U
#define PIC32MX_U1EIRCLR       0xBF885224U
#define PIC32MX_U1EIE          0xBF885230U
#define PIC32MX_U1STAT         0xBF885240U
#define PIC32MX_U1CON          0xBF885250U
#define PIC32MX_U1ADDR         0xBF885260U
#define PIC32MX_U1BDTP1        0xBF885270U
#define PIC32MX_U1FRML         0xBF885280U
#define PIC32MX_U1FRMH         0xBF885290U
#define PIC32MX_U1TOK          0xBF8852A0U
#define PIC32MX_U1SOF          0xBF8852B0U
#define PIC32MX_U1BDTP2        0xBF8852C0U
#define PIC32MX_U1BDTP3        0xBF8852D0U
#define PIC32MX_U1CNFG1        0xBF8852E0U
#define PIC32MX_U1EP0          0xBF885300U
#define PIC32MX_U1EP_STRIDE    0x10U

/* U1IR/U1IE (DS60001156K Registers 11-6/11-7). */
#define U1_URSTIF              BIT(0)
#define U1_UERRIF              BIT(1)
#define U1_SOFIF               BIT(2)
#define U1_TRNIF               BIT(3)
#define U1_IDLEIF              BIT(4)
#define U1_RESUMEIF            BIT(5)
#define U1_ATTACHIF            BIT(6)
#define U1_STALLIF             BIT(7)

/* U1CON (DS60001156K Register 11-11, device mode bits). */
#define U1_USBEN               BIT(0)
#define U1_PPBRST              BIT(1)
#define U1_RESUME              BIT(2)
#define U1_PKTDIS              BIT(5)

/* U1EPn (DS60001156K Register 11-19). */
#define U1_EPHSHK              BIT(0)
#define U1_EPSTALL             BIT(1)
#define U1_EPTXEN              BIT(2)
#define U1_EPRXEN              BIT(3)
#define U1_EPCONDIS            BIT(4)
#endif /* CONFIG_PIC32MX_HAS_USB_OTG */

/* 7. Ethernet MAC and DMA (DS61155A Table 35-1) -------------------------- */

#ifdef CONFIG_PIC32MX_HAS_ETH
#define PIC32MX_ETH_BASE       0xBF889000U

#define ETHCON1_OFF            0x000U
#define ETHCON1_CLR            0x004U
#define ETHCON1_SET            0x008U
#define ETHCON1_ON             BIT(15)
#define ETHCON1_TXRTS          BIT(9)
#define ETHCON1_RXEN           BIT(8)
#define ETHCON1_BUFCDEC        BIT(0)

#define ETHCON2_OFF            0x010U
#define ETHCON2_RXBUFSZ_1536   (0x60U << 4) /* 1536 B: RXBUFSZ<10:4> = 96 * 16 */

#define ETHTXST_OFF            0x020U
#define ETHRXST_OFF            0x030U
#define ETHHT0_OFF             0x040U
#define ETHHT1_OFF             0x050U
#define ETHRXFC_OFF            0x0A0U
#define ETHRXFC_HTEN           BIT(15)
#define ETHRXFC_CRCOKEN        BIT(6)
#define ETHRXFC_RUNTEN         BIT(4)
#define ETHRXFC_UCEN           BIT(3)
#define ETHRXFC_BCEN           BIT(0)
#define ETHRXWM_OFF            0x0B0U
#define ETHRXWM_RXFWM_SHIFT    16
#define ETHRXWM_RXEWM_SHIFT    0

#define ETHIEN_OFF             0x0C0U
#define ETHIEN_CLR             0x0C4U
#define ETHIEN_SET             0x0C8U
#define ETHIEN_RXDONEIE        BIT(7)
#define ETHIEN_PKTPENDIE       BIT(6)
#define ETHIEN_TXDONEIE        BIT(3)
#define ETHIEN_TXABORTIE       BIT(2)

#define ETHIRQ_OFF             0x0D0U
#define ETHIRQ_CLR             0x0D4U
#define ETHIRQ_RXDONE          BIT(7)
#define ETHIRQ_PKTPEND         BIT(6)
#define ETHIRQ_RXACT           BIT(5)
#define ETHIRQ_TXDONE          BIT(3)
#define ETHIRQ_TXABORT         BIT(2)
#define ETHIRQ_RXBUFNA         BIT(1)
#define ETHIRQ_RXOVFLW         BIT(0)
#define ETHIRQ_FWMARK          BIT(8)

#define ETHSTAT_OFF            0x0E0U
#define ETHSTAT_BUFCNT_SHIFT   16
#define ETHSTAT_ETHBUSY        BIT(7)
#define ETHSTAT_TXBUSY         BIT(6)
#define ETHSTAT_RXBUSY         BIT(5)

/* MAC configuration registers */
#define EMAC1CFG1_OFF          0x200U
#define EMAC1CFG1_CLR          0x204U
#define EMAC1CFG1_SET          0x208U
#define EMAC1CFG1_SOFTRESET    BIT(15)
#define EMAC1CFG1_LOOPBACK     BIT(4)
#define EMAC1CFG1_RXENABLE     BIT(0)

#define EMAC1CFG2_OFF          0x210U
#define EMAC1CFG2_CLR          0x214U
#define EMAC1CFG2_SET          0x218U
#define EMAC1CFG2_PADENABLE    BIT(5)
#define EMAC1CFG2_CRCENABLE    BIT(4)
#define EMAC1CFG2_FULLDPLX     BIT(0)

#define EMAC1IPGT_OFF          0x220U
#define EMAC1IPGT_FULLDPLX     0x15U
#define EMAC1IPGT_HALFDPLX     0x12U
#define EMAC1IPGR_OFF          0x230U
#define EMAC1CLRT_OFF          0x240U
#define EMAC1MAXF_OFF          0x250U
#define EMAC1SUPP_OFF          0x260U
#define EMAC1SUPP_CLR          0x264U
#define EMAC1SUPP_SET          0x268U
#define EMAC1SUPP_RESETRMII    BIT(11)
#define EMAC1SUPP_SPEEDRMII    BIT(8)

#define EMAC1MCFG_OFF          0x280U
#define EMAC1MCFG_CLR          0x284U
#define EMAC1MCFG_SET          0x288U
#define EMAC1MCFG_RESETMGMT    BIT(15)
#define EMAC1MCFG_CLKSEL_DIV40 (8U << 2) /* 80 MHz / 40 = 2 MHz */

#define EMAC1MCMD_OFF          0x290U
#define EMAC1MCMD_READ         BIT(0)
#define EMAC1MADR_OFF          0x2A0U
#define EMAC1MWTD_OFF          0x2B0U
#define EMAC1MRDD_OFF          0x2C0U
#define EMAC1MIND_OFF          0x2D0U
#define EMAC1MIND_NOTVALID     BIT(2)
#define EMAC1MIND_MIIMBUSY     BIT(0)

#define EMAC1SA0_OFF           0x300U
#define EMAC1SA1_OFF           0x310U
#define EMAC1SA2_OFF           0x320U

/* Ethernet DMA descriptor control word (DS61155A Tables 35-7/35-8) */
#define ED_SOP                 BIT(31)
#define ED_EOP                 BIT(30)
#define ED_BYTE_COUNT          (0x7ffU << 16)
#define ED_NPV                 BIT(8)
#define ED_EOWN                BIT(7)

/* Absolute KSEG1 addresses for direct PIC32MX_REG access. */
#define PIC32MX_ETHCON1_CLR    0xBF889004U
#define PIC32MX_ETHCON1_SET    0xBF889008U
#define PIC32MX_ETHSTAT_A      0xBF8890E0U
#define PIC32MX_EMAC1CFG1_SET  0xBF889208U
#define PIC32MX_EMAC1CFG1_CLR  0xBF889204U
#define PIC32MX_EMAC1SUPP_SET  0xBF889268U
#define PIC32MX_EMAC1SUPP_CLR  0xBF889264U
#define PIC32MX_EMAC1MCFG      0xBF889280U
#define PIC32MX_EMAC1MCFG_CLR  0xBF889284U
#define PIC32MX_EMAC1MCFG_SET  0xBF889288U
#define PIC32MX_EMAC1MCMD      0xBF889290U
#define PIC32MX_EMAC1MADR      0xBF8892A0U
#define PIC32MX_EMAC1MWTD      0xBF8892B0U
#define PIC32MX_EMAC1MRDD      0xBF8892C0U
#define PIC32MX_EMAC1MIND      0xBF8892D0U
#endif /* CONFIG_PIC32MX_HAS_ETH */

#endif /* ZEPHYR_SOC_MICROCHIP_PIC32MX_REGS_H_ */
