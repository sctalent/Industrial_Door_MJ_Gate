/*
 * MJ gate controller - DS1 battery voltmeter firmware
 * MCU: WCH CH32V003A4M6 (SOP-16), HSI 24 MHz, bare metal.
 *
 * Pins (SOP16 pin number in brackets):
 *   Segments, active LOW (sink via 470R, common-anode display):
 *     A=PC0[16] B=PC1[1] C=PC2[2] D=PC3[3] E=PC4[4] F=PC6[5] G=PC7[6]
 *     DP=PA1[12]
 *   Digit enables, active LOW (gate of AO3401A high-side P-FET,
 *   10k pull-up to +5V):  DIG1=PD4[8] (left) DIG2=PD5[9] DIG3=PA2[13] (right)
 *   Voltage sense: PD6[10] = ADC channel 6; reference: internal VREFINT
 *   (1.20 V typ.) = ADC channel 8. The result is sense/VREFINT, so it does
 *   not depend on VDD (which sags when the 78L05 drops out).
 *   PD1[7] = SWIO (left untouched), PD7[11] = NC (input pull-up).
 *   PC5, PD0, PD2, PD3 are not bonded on SOP16 -> input pull-up.
 *
 * Timing: SysTick interrupt every 2 ms. Each interrupt:
 *   1. converts channel 6 then channel 8 (VREFINT), back to back (~42 us,
 *      while the current digit is still steadily lit, i.e. not during a
 *      switching transient; the two samples see the same VDD),
 *   2. blanks all digits and all segments,
 *   3. waits ~2 us dead time,
 *   4. loads the next digit's segments and switches that digit on.
 *   One digit per 2 ms -> 6 ms frame (~167 Hz). 16 sample pairs per reading ->
 *   one reading every 32 ms; the main loop filters (IIR 1/8) and refreshes
 *   the shown value every 8 readings (~256 ms, ~3.9 updates/s).
 */
#include <stdint.h>
#include "ch32v003_regs.h"
#include "voltmeter.h"

#define HCLK_HZ             24000000u
#define TICK_US             2000u
#define STK_RELOAD          (HCLK_HZ / 1000000u * TICK_US - 1u)   /* 47999 */

#define LAMP_TEST_TICKS     250u        /* 250 * 2 ms = 0.5 s */
#define READINGS_PER_UPDATE 8u          /* 8 * 32 ms = 256 ms */

/* pin bits */
#define PD_DIG1             (1u << 4)
#define PD_DIG2             (1u << 5)
#define PA_DIG3             (1u << 2)
#define PA_DP               VM_PORTA_DP_BIT     /* PA1 */
#define ADC_CH_VSENSE       6u
#define ADC_CH_VREFINT      8u
#define ADC_POLLS           400u    /* ~150 us worst case vs ~21 us needed */

/* ---- shared between ISR and main ---- */
static volatile uint32_t g_ticks;        /* 2 ms ticks                         */
static volatile uint32_t g_frame;        /* glyphs: [7:0]=DIG1 [15:8]=DIG2 [23:16]=DIG3 */
static volatile uint32_t g_adc_sum;      /* last complete 16-sample sum, ch6   */
static volatile uint32_t g_vref_sum;     /* same 16 instants, ch8 (VREFINT)    */
static volatile uint8_t  g_adc_ready;    /* set by ISR, cleared by main        */
static volatile uint8_t  g_adc_restart;  /* main asks ISR to drop partial sum  */
static volatile uint32_t g_adc_timeouts; /* diagnostic counter                 */

void SysTick_Handler(void) __attribute__((interrupt, aligned(4)));

static inline void irq_disable(void) { __asm__ volatile ("csrci mstatus, 8" ::: "memory"); }
static inline void irq_enable(void)  { __asm__ volatile ("csrsi mstatus, 8" ::: "memory"); }

static void short_delay(uint32_t loops)
{
    while (loops--)
        __asm__ volatile ("nop");
}

/* ------------------------------------------------------------------ */
static void clock_init(void)
{
    uint32_t v;

    /* HSI is running and selected after reset. Flash wait state first,
     * then raise HCLK from the reset prescaler to SYSCLK/1 = 24 MHz. */
    FLASH_ACTLR = (FLASH_ACTLR & ~FLASH_ACTLR_LATENCY_MASK) | FLASH_ACTLR_LATENCY_1;

    v = RCC_CFGR0;
    v &= ~(RCC_CFGR0_SW_MASK | RCC_CFGR0_HPRE_MASK | RCC_CFGR0_ADCPRE_MASK);
    /* SW=00 HSI, HPRE=0000 /1, ADCPRE=00000 HCLK/2 = 12 MHz */
    RCC_CFGR0 = v;

    RCC_APB2PCENR |= RCC_APB2_IOPAEN | RCC_APB2_IOPCEN | RCC_APB2_IOPDEN |
                     RCC_APB2_ADC1EN;
}

static void gpio_init(void)
{
    uint32_t v;

    /* Output latches first: segments off (high), digits off (high),
     * pull-ups selected (OUTDR=1) for the pull-up inputs. */
    GPIO_OUTDR(GPIOC_BASE) |= 0xFFu;                       /* PC0-7          */
    GPIO_OUTDR(GPIOD_BASE) |= 0xBDu;                       /* PD0,2,3,4,5,7  */
    GPIO_OUTDR(GPIOA_BASE) |= PA_DP | PA_DIG3;             /* PA1, PA2       */

    /* PORTC: PC0-4,6,7 push-pull 2 MHz; PC5 (not bonded) pull-up */
    GPIO_CFGLR(GPIOC_BASE) =
        (GPIO_CFG_OUT_PP_2M << 0)  | (GPIO_CFG_OUT_PP_2M << 4)  |
        (GPIO_CFG_OUT_PP_2M << 8)  | (GPIO_CFG_OUT_PP_2M << 12) |
        (GPIO_CFG_OUT_PP_2M << 16) | (GPIO_CFG_IN_PUPD   << 20) |
        (GPIO_CFG_OUT_PP_2M << 24) | (GPIO_CFG_OUT_PP_2M << 28);

    /* PORTD: PD0,2,3 (not bonded) + PD7 (NC) pull-up; PD1 SWIO kept;
     * PD4/PD5 push-pull 2 MHz; PD6 analog. */
    v = GPIO_CFGLR(GPIOD_BASE) & (0xFu << 4);              /* keep PD1 */
    v |= (GPIO_CFG_IN_PUPD   << 0)  | (GPIO_CFG_IN_PUPD   << 8)  |
         (GPIO_CFG_IN_PUPD   << 12) | (GPIO_CFG_OUT_PP_2M << 16) |
         (GPIO_CFG_OUT_PP_2M << 20) | (GPIO_CFG_IN_ANALOG << 24) |
         (GPIO_CFG_IN_PUPD   << 28);
    GPIO_CFGLR(GPIOD_BASE) = v;

    /* PORTA: only PA1/PA2 exist on the V003; both push-pull 2 MHz.
     * (PA1/PA2 are GPIO by default: AFIO PA1_2 remap bit left at reset 0.) */
    v = GPIO_CFGLR(GPIOA_BASE) & ~((0xFu << 4) | (0xFu << 8));
    v |= (GPIO_CFG_OUT_PP_2M << 4) | (GPIO_CFG_OUT_PP_2M << 8);
    GPIO_CFGLR(GPIOA_BASE) = v;
}

/* Wait until (reg & mask) == 0, with a bounded number of polls. */
static void wait_clear(volatile uint32_t *reg, uint32_t mask, uint32_t polls)
{
    while ((*reg & mask) && polls)
        polls--;
}

static void adc_init(void)
{
    /* Reset the ADC block. */
    RCC_APB2PRSTR |= RCC_APB2_ADC1RST;
    RCC_APB2PRSTR &= ~RCC_APB2_ADC1RST;

    ADC1_CTLR1 = 0;                                   /* independent, no scan */
    /* right-aligned, single conversion, software start, VREFINT enabled */
    ADC1_CTLR2 = ADC_CTLR2_EXTSEL_SWSTART | ADC_CTLR2_EXTTRIG | ADC_CTLR2_TSVREFE;
    ADC1_SAMPTR2 = (ADC_SMP_241CYC << (3u * ADC_CH_VSENSE)) |  /* ch6: 241 cycles */
                   (ADC_SMP_241CYC << (3u * ADC_CH_VREFINT));  /* ch8: 241 cycles */
    ADC1_RSQR1 = 0;                                   /* L = 0 -> 1 conversion */
    ADC1_RSQR2 = 0;
    ADC1_RSQR3 = ADC_CH_VSENSE;                       /* SQ1 = ch6 */

    ADC1_CTLR2 |= ADC_CTLR2_ADON;
    short_delay(6000);                                /* ~1 ms: > tSTAB (7 us), VREFINT settle */

    ADC1_CTLR2 |= ADC_CTLR2_RSTCAL;
    wait_clear(&ADC1_CTLR2, ADC_CTLR2_RSTCAL, 100000u);
    ADC1_CTLR2 |= ADC_CTLR2_CAL;
    wait_clear(&ADC1_CTLR2, ADC_CTLR2_CAL, 100000u);

    (void)ADC1_RDATAR;
    ADC1_STATR = 0;
}

static void systick_init(void)
{
    STK_CTLR = 0;
    STK_SR = 0;
    STK_CNT = 0;
    STK_CMP = STK_RELOAD;
    PFIC_IENR1 = 1u << IRQN_SYSTICK;
    STK_CTLR = STK_CTLR_STE | STK_CTLR_STIE | STK_CTLR_STCLK | STK_CTLR_STRE;
}

/* IWDG, ~1 s nominal timeout: LSI 128 kHz / 64 = 2 kHz, reload 2000.
 * Over the LSI range (100-150 kHz) the timeout is 0.85-1.28 s, against a
 * feed every couple of ms. */
static void iwdg_init(void)
{
    RCC_RSTSCKR |= RCC_RSTSCKR_LSION;
    {
        uint32_t polls = 100000u;
        while (!(RCC_RSTSCKR & RCC_RSTSCKR_LSIRDY) && polls)
            polls--;
    }
    IWDG_CTLR = IWDG_KEY_UNLOCK;
    IWDG_PSCR = 4u;                                   /* /64 */
    IWDG_RLDR = 2000u;
    wait_clear(&IWDG_STATR, IWDG_STATR_PVU | IWDG_STATR_RVU, 100000u);
    IWDG_CTLR = IWDG_KEY_FEED;
    IWDG_CTLR = IWDG_KEY_START;
}

static inline void iwdg_feed(void)
{
    IWDG_CTLR = IWDG_KEY_FEED;
}

/* One conversion of channel ch; returns 1 and the result on success. */
static inline __attribute__((always_inline))
uint32_t adc_convert(uint32_t ch, uint32_t *val)
{
    uint32_t polls = ADC_POLLS;

    ADC1_RSQR3 = ch;                    /* SQ1 = ch */
    ADC1_STATR = 0;
    ADC1_CTLR2 |= ADC_CTLR2_SWSTART;
    while (!(ADC1_STATR & ADC_STATR_EOC) && polls)
        polls--;
    if (!polls)
        return 0;
    *val = ADC1_RDATAR & 0x3FFu;
    return 1;
}

/* ------------------------------------------------------------------ */
void SysTick_Handler(void)
{
    static uint32_t digit;      /* 0..2, currently lit digit */
    static uint32_t acc, acc_ref;
    static uint32_t n;
    uint32_t seg, pc, vs, vr;

    STK_SR = 0;                 /* clear CNTIF */
    g_ticks++;

    /* 1. Sense (ch6) then VREFINT (ch8), ~21 us each at 12 MHz ADC clock
     *    and 241-cycle sample time, taken 2 ms after the last display
     *    switch. A pair only counts if both conversions complete. */
    if (g_adc_restart) {
        g_adc_restart = 0;
        acc = 0;
        acc_ref = 0;
        n = 0;
    }
    if (adc_convert(ADC_CH_VSENSE, &vs) && adc_convert(ADC_CH_VREFINT, &vr)) {
        acc += vs;
        acc_ref += vr;
        if (++n >= VM_SAMPLES) {
            g_adc_sum = acc;
            g_vref_sum = acc_ref;
            g_adc_ready = 1;
            acc = 0;
            acc_ref = 0;
            n = 0;
        }
    } else {
        g_adc_timeouts++;
    }

    /* 2. All digits off, all segments off (high = off for both). */
    GPIO_BSHR(GPIOD_BASE) = PD_DIG1 | PD_DIG2;
    GPIO_BSHR(GPIOA_BASE) = PA_DIG3 | PA_DP;
    GPIO_BSHR(GPIOC_BASE) = VM_PORTC_SEG_MASK;

    /* 3. Dead time so the P-FET gate is fully off before new segments. */
    short_delay(12);

    /* 4. Next digit: load segments (lit = driven low), then enable it. */
    digit = (digit >= 2u) ? 0u : digit + 1u;
    seg = (g_frame >> (8u * digit)) & 0xFFu;
    pc = vm_portc_bits(seg);
    GPIO_BSHR(GPIOC_BASE) = (pc << 16);                     /* lit -> low */
    if (seg & VM_SEG_DP)
        GPIO_BSHR(GPIOA_BASE) = (PA_DP << 16);
    if (digit == 0u)
        GPIO_BSHR(GPIOD_BASE) = (PD_DIG1 << 16);
    else if (digit == 1u)
        GPIO_BSHR(GPIOD_BASE) = (PD_DIG2 << 16);
    else
        GPIO_BSHR(GPIOA_BASE) = (PA_DIG3 << 16);
}

/* ------------------------------------------------------------------ */
static uint32_t pack_frame(const uint8_t g[3])
{
    return (uint32_t)g[0] | ((uint32_t)g[1] << 8) | ((uint32_t)g[2] << 16);
}

static void wait_ticks(uint32_t t)
{
    uint32_t start = g_ticks;
    while ((uint32_t)(g_ticks - start) < t)
        ;
}

int main(void)
{
    vm_state_t vm;
    uint8_t glyphs[3];
    /* First display update after 8 readings (256 ms), so the value that
     * seeds the hysteresis is already filtered, not a single reading. */
    uint32_t readings = 1;
    uint32_t last_tick, last_reading;

    clock_init();
    gpio_init();
    adc_init();

    g_frame = 0x00FFFFFFu;          /* lamp test: all segments + DP */
    systick_init();
    irq_enable();

    wait_ticks(LAMP_TEST_TICKS);

    g_frame = 0;                    /* blank until the first update (~0.26 s) */
    vm_init(&vm);
    g_adc_restart = 1;              /* discard samples taken during lamp test */
    g_adc_ready = 0;                /* (restart first, so no stale sum survives) */

    iwdg_init();
    last_tick = g_ticks;
    last_reading = last_tick;

    for (;;) {
        /* Feed the watchdog only while the tick interrupt is alive, this
         * loop is running and valid readings of BOTH channels keep arriving
         * (one per 16 ticks; allow 125 ticks = 250 ms). Valid = all 16
         * sense and 16 VREFINT conversions completed and the VREFINT sum is
         * plausible (>= 100 counts average). A stuck ADC or a dead VREFINT
         * channel therefore ends in a reset, visible as the lamp test
         * repeating every ~1.5 s. */
        uint32_t now = g_ticks;
        if (now != last_tick) {
            last_tick = now;
            if ((uint32_t)(now - last_reading) < 125u)
                iwdg_feed();
        }

        if (g_adc_ready) {
            uint32_t sum, ref;
            irq_disable();
            sum = g_adc_sum;
            ref = g_vref_sum;
            g_adc_ready = 0;
            irq_enable();
            if (ref >= VM_VREF_MIN_X16)
                last_reading = now;

            vm_push(&vm, sum, ref);
            if (readings == 0u) {
                vm_update(&vm, glyphs);
                g_frame = pack_frame(glyphs);
            }
            if (++readings >= READINGS_PER_UPDATE)
                readings = 0;
        }
    }
}
