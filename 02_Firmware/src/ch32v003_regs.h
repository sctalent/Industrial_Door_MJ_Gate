/*
 * ch32v003_regs.h - minimal register definitions for the WCH CH32V003
 * (QingKe V2A, RV32EC). Written from the CH32V003 reference manual
 * (CH32V003RM) as remembered; no WCH SDK code was used.
 *
 * Only the registers/bits this firmware touches are defined.
 *
 * ---------------------------------------------------------------------------
 * Details NOT verified against a primary source in this session
 * (the datasheet at hand has no register map). Each one is either written
 * explicitly so the reset value does not matter, or chosen so that being
 * wrong is harmless:
 *  - FLASH_ACTLR LATENCY at exactly 24 MHz: RM wording puts 24 MHz on the
 *    0/1 wait-state boundary. We use 1 WS (always safe, a bit slower).
 *  - RCC_CFGR0 HPRE reset value (believed /3 -> 8 MHz). We write 0 (/1).
 *  - RCC_CFGR0 ADCPRE[15:11] encoding. We write 0, which is HCLK/2 in every
 *    variant of the table we know -> 12 MHz ADC clock (datasheet table 3-23
 *    allows up to 24 MHz at VDD 4.5-5.5 V).
 *  - ADC_CTLR2: whether EXTTRIG must be set for SWSTART to work. We set
 *    EXTSEL=111 (SWSTART) and EXTTRIG=1 together, as the STM32F1-style ADC
 *    requires.
 *  - SysTick (STK) layout: CTLR 0x00, SR 0x04, CNT 0x08 (32 bit),
 *    CMP 0x10 (32 bit); CTLR bits STE0/STIE1/STCLK2/STRE3; SR bit0 CNTIF;
 *    counts up, STRE reloads to 0 on compare match. Possible +-1 count
 *    period error (1/48000) is irrelevant.
 *  - IWDG: whether writing 0xCCCC starts the LSI by itself. We switch LSI
 *    on explicitly in RCC_RSTSCKR first.
 *  - AFIO_PCFR1 bit 15 (PA1_2 remap): reset value 0 = PA1/PA2 are GPIO. Not
 *    touched.
 *  - mtvec: low bits 0b11 = vectored mode, table holds absolute addresses
 *    (as in WCH's own startup). Vector slot 12 = SysTick.
 *  - CSR 0x804 (INTSYSCR, hardware prologue/epilogue "HPE"): left at its
 *    reset value. The ISR uses the standard GCC interrupt attribute, which
 *    saves registers in software; that is correct whether or not HPE is on.
 *  - GPIO CFGLR MODE=10 means "output, 2 MHz" on the V003 (not 10 MHz).
 *  - VREFINT is ADC channel 8 on the V003 (channel 9 = Vcalint). Whether
 *    it needs an enable bit: we set ADC_CTLR2 bit 23 (TSVREFE, as on the
 *    STM32F1 / CH32V103, and as WCH's ADC_TempSensorVrefintCmd() does
 *    from memory). If the bit is reserved on the V003 the write should be
 *    harmless; if VREFINT then reads ~0 the display shows "---" and the
 *    watchdog resets the MCU (lamp test repeating).
 *  - VREFINT start-up/settling time after enabling is not in the
 *    datasheet; we wait ~1 ms before calibration and the first readings
 *    are taken >0.5 s later (after the lamp test) anyway.
 * ---------------------------------------------------------------------------
 */
#ifndef CH32V003_REGS_H
#define CH32V003_REGS_H

#include <stdint.h>

#define REG32(addr) (*(volatile uint32_t *)(uintptr_t)(addr))

/* ---------------- RCC (0x4002_1000) ---------------- */
#define RCC_BASE            0x40021000u
#define RCC_CTLR            REG32(RCC_BASE + 0x00)
#define RCC_CFGR0           REG32(RCC_BASE + 0x04)
#define RCC_APB2PRSTR       REG32(RCC_BASE + 0x0C)
#define RCC_AHBPCENR        REG32(RCC_BASE + 0x14)
#define RCC_APB2PCENR       REG32(RCC_BASE + 0x18)
#define RCC_APB1PCENR       REG32(RCC_BASE + 0x1C)
#define RCC_RSTSCKR         REG32(RCC_BASE + 0x24)

#define RCC_CTLR_HSION      (1u << 0)
#define RCC_CTLR_HSIRDY     (1u << 1)

#define RCC_CFGR0_SW_MASK   (3u << 0)      /* 00 = HSI */
#define RCC_CFGR0_SWS_MASK  (3u << 2)
#define RCC_CFGR0_HPRE_MASK (0xFu << 4)    /* 0000 = SYSCLK/1 */
#define RCC_CFGR0_ADCPRE_MASK (0x1Fu << 11)/* 00000 = HCLK/2 */

#define RCC_APB2_AFIOEN     (1u << 0)
#define RCC_APB2_IOPAEN     (1u << 2)
#define RCC_APB2_IOPCEN     (1u << 4)
#define RCC_APB2_IOPDEN     (1u << 5)
#define RCC_APB2_ADC1EN     (1u << 9)
#define RCC_APB2_ADC1RST    (1u << 9)      /* same bit in APB2PRSTR */

#define RCC_RSTSCKR_LSION   (1u << 0)
#define RCC_RSTSCKR_LSIRDY  (1u << 1)

/* ---------------- FLASH (0x4002_2000) ---------------- */
#define FLASH_BASE_R        0x40022000u
#define FLASH_ACTLR         REG32(FLASH_BASE_R + 0x00)
#define FLASH_ACTLR_LATENCY_MASK (3u << 0)
#define FLASH_ACTLR_LATENCY_1    (1u << 0)

/* ---------------- GPIO ---------------- */
#define GPIOA_BASE          0x40010800u
#define GPIOC_BASE          0x40011000u
#define GPIOD_BASE          0x40011400u

#define GPIO_CFGLR(b)       REG32((b) + 0x00)
#define GPIO_INDR(b)        REG32((b) + 0x08)
#define GPIO_OUTDR(b)       REG32((b) + 0x0C)
#define GPIO_BSHR(b)        REG32((b) + 0x10)  /* [15:0] set, [31:16] reset */
#define GPIO_BCR(b)         REG32((b) + 0x14)

/* 4-bit CFGLR field values: (CNF << 2) | MODE */
#define GPIO_CFG_IN_ANALOG  0x0u   /* CNF=00 MODE=00 */
#define GPIO_CFG_IN_FLOAT   0x4u   /* CNF=01 MODE=00 (reset value) */
#define GPIO_CFG_IN_PUPD    0x8u   /* CNF=10 MODE=00, OUTDR=1 -> pull-up */
#define GPIO_CFG_OUT_PP_2M  0x2u   /* CNF=00 MODE=10 push-pull, 2 MHz */

/* ---------------- ADC1 (0x4001_2400) ---------------- */
#define ADC1_BASE           0x40012400u
#define ADC1_STATR          REG32(ADC1_BASE + 0x00)
#define ADC1_CTLR1          REG32(ADC1_BASE + 0x04)
#define ADC1_CTLR2          REG32(ADC1_BASE + 0x08)
#define ADC1_SAMPTR1        REG32(ADC1_BASE + 0x0C)  /* ch 10..   */
#define ADC1_SAMPTR2        REG32(ADC1_BASE + 0x10)  /* ch 0..9   */
#define ADC1_RSQR1          REG32(ADC1_BASE + 0x2C)  /* L[23:20]  */
#define ADC1_RSQR2          REG32(ADC1_BASE + 0x30)
#define ADC1_RSQR3          REG32(ADC1_BASE + 0x34)  /* SQ1[4:0]  */
#define ADC1_RDATAR         REG32(ADC1_BASE + 0x4C)

#define ADC_STATR_EOC       (1u << 1)

#define ADC_CTLR2_ADON      (1u << 0)
#define ADC_CTLR2_CONT      (1u << 1)
#define ADC_CTLR2_CAL       (1u << 2)
#define ADC_CTLR2_RSTCAL    (1u << 3)
#define ADC_CTLR2_ALIGN     (1u << 11)
#define ADC_CTLR2_EXTSEL_SWSTART (7u << 17)
#define ADC_CTLR2_EXTTRIG   (1u << 20)
#define ADC_CTLR2_SWSTART   (1u << 22)
#define ADC_CTLR2_TSVREFE   (1u << 23)  /* VREFINT enable (STM32-style; see note) */

#define ADC_SMP_241CYC      7u   /* 3-bit SMPx code: 111 = 241 cycles */

/* ---------------- IWDG (0x4000_3000) ---------------- */
#define IWDG_BASE           0x40003000u
#define IWDG_CTLR           REG32(IWDG_BASE + 0x00)  /* key register */
#define IWDG_PSCR           REG32(IWDG_BASE + 0x04)
#define IWDG_RLDR           REG32(IWDG_BASE + 0x08)
#define IWDG_STATR          REG32(IWDG_BASE + 0x0C)
#define IWDG_KEY_UNLOCK     0x5555u
#define IWDG_KEY_FEED       0xAAAAu
#define IWDG_KEY_START      0xCCCCu
#define IWDG_STATR_PVU      (1u << 0)
#define IWDG_STATR_RVU      (1u << 1)

/* ---------------- SysTick (QingKe V2, 0xE000_F000) ---------------- */
#define STK_BASE            0xE000F000u
#define STK_CTLR            REG32(STK_BASE + 0x00)
#define STK_SR              REG32(STK_BASE + 0x04)
#define STK_CNT             REG32(STK_BASE + 0x08)
#define STK_CMP             REG32(STK_BASE + 0x10)
#define STK_CTLR_STE        (1u << 0)   /* counter enable          */
#define STK_CTLR_STIE       (1u << 1)   /* interrupt enable        */
#define STK_CTLR_STCLK      (1u << 2)   /* 1 = HCLK, 0 = HCLK/8    */
#define STK_CTLR_STRE       (1u << 3)   /* auto-reload on compare  */
#define STK_SR_CNTIF        (1u << 0)

/* ---------------- PFIC (0xE000_E000) ---------------- */
#define PFIC_BASE           0xE000E000u
#define PFIC_IENR1          REG32(PFIC_BASE + 0x100)  /* IRQ 0..31, write 1 enables */
#define PFIC_IRER1          REG32(PFIC_BASE + 0x180)  /* write 1 disables */

#define IRQN_SYSTICK        12u

#endif /* CH32V003_REGS_H */
