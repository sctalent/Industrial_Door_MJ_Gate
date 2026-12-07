/*
 * voltmeter.h - hardware-independent voltmeter logic for the MJ gate
 * controller's 3-digit display (DS1). No register access here: this file
 * and voltmeter.c are compiled both into the firmware and into the host
 * unit test (test/host_test.c).
 *
 * Measurement is ratiometric against the internal VREFINT (1.20 V typ.),
 * so the result does not depend on VDD (the 78L05 may drop out when the
 * battery is low):
 *
 *   Vbatt = (sense / vref) * 1.20 * 122.5 / 22.5
 *   tenths = sense * 196 / (3 * vref)
 *
 * Signal chain (all integer), identical for both channels:
 *   raw ADC counts (10 bit)  -> sum of 16 samples ("x16", 0..16368)
 *   -> IIR low-pass k = 1/8 (state = 8 * x16 + fraction)
 * then:
 *   v = sense_x16 * 50176 / (3 * vref_x16)    value in 1/256 tenth
 *   -> hysteresis -> tenths -> 3 glyphs (segment bitmasks)
 */
#ifndef VOLTMETER_H
#define VOLTMETER_H

#include <stdint.h>

/* ---- segment bit layout (logical; 1 = segment lit) ---- */
#define VM_SEG_A   0x01u
#define VM_SEG_B   0x02u
#define VM_SEG_C   0x04u
#define VM_SEG_D   0x08u
#define VM_SEG_E   0x10u
#define VM_SEG_F   0x20u
#define VM_SEG_G   0x40u
#define VM_SEG_DP  0x80u

#define VM_GLYPH_BLANK 0x00u
#define VM_GLYPH_L  (VM_SEG_D | VM_SEG_E | VM_SEG_F)
#define VM_GLYPH_O  (VM_SEG_A | VM_SEG_B | VM_SEG_C | VM_SEG_D | VM_SEG_E | VM_SEG_F)
#define VM_GLYPH_H  (VM_SEG_B | VM_SEG_C | VM_SEG_E | VM_SEG_F | VM_SEG_G)
#define VM_GLYPH_I  (VM_SEG_B | VM_SEG_C)
#define VM_GLYPH_DASH (VM_SEG_G)

extern const uint8_t vm_digit_glyph[10];

/* ---- scaling / thresholds ---- */
#define VM_SAMPLES          16u
#define VM_MAX_X16          (1023u * VM_SAMPLES)
#define VM_IIR_SHIFT        3u                 /* IIR coefficient 1/8 */
#define VM_V_NUM            50176u             /* 196 * 256 */
#define VM_V_DEN            3u
#define VM_V_PER_TENTH      256u               /* v unit = 1/256 tenth */
#define VM_HYST_V           102u               /* 0.4 tenth = 40 mV extra band */
#define VM_LO_TENTHS        50u                /* below 5.0 V -> "LO" */
#define VM_HI_ON_X16        (1020u * VM_SAMPLES)  /* sense saturating */
#define VM_HI_OFF_X16       (1018u * VM_SAMPLES)
/* VREFINT reads ~218 counts at VDD 5.5 V and more at lower VDD. Anything
 * below 100 counts (incl. 0) means the reference channel is not working:
 * show "---" instead of dividing by it. */
#define VM_VREF_MIN_X16     (100u * VM_SAMPLES)

typedef struct {
    uint32_t filt_s;        /* IIR state, sense, units of x16 << VM_IIR_SHIFT */
    uint32_t filt_r;        /* IIR state, VREFINT */
    uint16_t shown_tenths;  /* value currently held by the hysteresis */
    uint8_t  primed;        /* filters have been seeded */
    uint8_t  shown_valid;   /* shown_tenths is meaningful */
    uint8_t  hi;            /* currently showing "HI" */
} vm_state_t;

void     vm_init(vm_state_t *st);
/* Feed one pair of 16-sample sums (0..16368). The first call seeds the
 * filters. */
void     vm_push(vm_state_t *st, uint32_t sense_sum16, uint32_t vref_sum16);
uint32_t vm_sense_x16(const vm_state_t *st);
uint32_t vm_vref_x16(const vm_state_t *st);
/* Stateless: value in 1/256 tenth (truncated); vref_x16 must be > 0. */
uint32_t vm_value_v(uint32_t sense_x16, uint32_t vref_x16);
/* Stateless: volts in tenths, rounded half up; vref_x16 must be > 0. */
uint32_t vm_tenths_round(uint32_t sense_x16, uint32_t vref_x16);
/* Apply hysteresis + LO/HI logic and produce the 3 glyphs (DIG1..DIG3). */
void     vm_update(vm_state_t *st, uint8_t out[3]);

void     vm_render_tenths(uint32_t tenths, uint8_t out[3]);
void     vm_render_lo(uint8_t out[3]);
void     vm_render_hi(uint8_t out[3]);
void     vm_render_fault(uint8_t out[3]);

/* ---- board pin mapping (pure bit shuffling, also unit-tested) ----
 * A..E -> PC0..PC4, F -> PC6, G -> PC7, DP -> PA1.            */
#define VM_PORTC_SEG_MASK 0xDFu   /* PC0-4, PC6, PC7 */
#define VM_PORTA_DP_BIT   (1u << 1)

static inline uint32_t vm_portc_bits(uint32_t seg)
{
    return (seg & 0x1Fu) | ((seg & 0x60u) << 1);
}

static inline uint32_t vm_porta_bits(uint32_t seg)
{
    return (seg & VM_SEG_DP) ? VM_PORTA_DP_BIT : 0u;
}

#endif /* VOLTMETER_H */
