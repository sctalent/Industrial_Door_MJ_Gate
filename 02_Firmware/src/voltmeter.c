/*
 * voltmeter.c - hardware-independent conversion, filtering, hysteresis and
 * formatting for the DS1 battery voltmeter. See voltmeter.h.
 */
#include "voltmeter.h"

const uint8_t vm_digit_glyph[10] = {
    VM_SEG_A | VM_SEG_B | VM_SEG_C | VM_SEG_D | VM_SEG_E | VM_SEG_F,            /* 0 */
    VM_SEG_B | VM_SEG_C,                                                        /* 1 */
    VM_SEG_A | VM_SEG_B | VM_SEG_D | VM_SEG_E | VM_SEG_G,                       /* 2 */
    VM_SEG_A | VM_SEG_B | VM_SEG_C | VM_SEG_D | VM_SEG_G,                       /* 3 */
    VM_SEG_B | VM_SEG_C | VM_SEG_F | VM_SEG_G,                                  /* 4 */
    VM_SEG_A | VM_SEG_C | VM_SEG_D | VM_SEG_F | VM_SEG_G,                       /* 5 */
    VM_SEG_A | VM_SEG_C | VM_SEG_D | VM_SEG_E | VM_SEG_F | VM_SEG_G,            /* 6 */
    VM_SEG_A | VM_SEG_B | VM_SEG_C,                                             /* 7 */
    VM_SEG_A | VM_SEG_B | VM_SEG_C | VM_SEG_D | VM_SEG_E | VM_SEG_F | VM_SEG_G, /* 8 */
    VM_SEG_A | VM_SEG_B | VM_SEG_C | VM_SEG_D | VM_SEG_F | VM_SEG_G,            /* 9 */
};

void vm_init(vm_state_t *st)
{
    st->filt_s = 0;
    st->filt_r = 0;
    st->shown_tenths = 0;
    st->primed = 0;
    st->shown_valid = 0;
    st->hi = 0;
}

static uint32_t iir_step(uint32_t filt, uint32_t in)
{
    /* filt += in - filt/8 ; settles exactly to filt>>3 == in */
    return filt - (filt >> VM_IIR_SHIFT) + in;
}

void vm_push(vm_state_t *st, uint32_t sense_sum16, uint32_t vref_sum16)
{
    if (sense_sum16 > VM_MAX_X16)
        sense_sum16 = VM_MAX_X16;
    if (vref_sum16 > VM_MAX_X16)
        vref_sum16 = VM_MAX_X16;
    if (!st->primed) {
        st->filt_s = sense_sum16 << VM_IIR_SHIFT;
        st->filt_r = vref_sum16 << VM_IIR_SHIFT;
        st->primed = 1;
    } else {
        st->filt_s = iir_step(st->filt_s, sense_sum16);
        st->filt_r = iir_step(st->filt_r, vref_sum16);
    }
}

uint32_t vm_sense_x16(const vm_state_t *st)
{
    return st->filt_s >> VM_IIR_SHIFT;
}

uint32_t vm_vref_x16(const vm_state_t *st)
{
    return st->filt_r >> VM_IIR_SHIFT;
}

uint32_t vm_value_v(uint32_t sense_x16, uint32_t vref_x16)
{
    /* max numerator 16368 * 50176 = 821 280 768 < 2^32 */
    if (sense_x16 > VM_MAX_X16)
        sense_x16 = VM_MAX_X16;
    if (vref_x16 == 0u)
        return 0xFFFFFFFFu;     /* callers never get here (fault check) */
    return (sense_x16 * VM_V_NUM) / (VM_V_DEN * vref_x16);
}

uint32_t vm_tenths_round(uint32_t sense_x16, uint32_t vref_x16)
{
    /* floor((floor(256 X) + 128) / 256) == floor(X + 0.5): exact rounding */
    uint32_t v = vm_value_v(sense_x16, vref_x16);
    if (v > 0xFFFFFF00u)
        return 0xFFFFFFu;
    return (v + VM_V_PER_TENTH / 2u) / VM_V_PER_TENTH;
}

void vm_render_tenths(uint32_t tenths, uint8_t out[3])
{
    uint32_t tens, units;

    if (tenths > 999u)
        tenths = 999u;
    tens   = tenths / 100u;
    units  = (tenths / 10u) % 10u;
    out[0] = tens ? vm_digit_glyph[tens] : VM_GLYPH_BLANK;
    out[1] = (uint8_t)(vm_digit_glyph[units] | VM_SEG_DP);
    out[2] = vm_digit_glyph[tenths % 10u];
}

void vm_render_lo(uint8_t out[3])
{
    out[0] = VM_GLYPH_L;
    out[1] = VM_GLYPH_O;
    out[2] = VM_GLYPH_BLANK;
}

void vm_render_hi(uint8_t out[3])
{
    out[0] = VM_GLYPH_H;
    out[1] = VM_GLYPH_I;
    out[2] = VM_GLYPH_BLANK;
}

void vm_render_fault(uint8_t out[3])
{
    out[0] = VM_GLYPH_DASH;
    out[1] = VM_GLYPH_DASH;
    out[2] = VM_GLYPH_DASH;
}

void vm_update(vm_state_t *st, uint8_t out[3])
{
    uint32_t sx = vm_sense_x16(st);
    uint32_t rx = vm_vref_x16(st);
    uint32_t v;

    /* Over-range flag (sense input saturating) with 2-count hysteresis. */
    if (st->hi) {
        if (sx < VM_HI_OFF_X16)
            st->hi = 0;
    } else if (sx >= VM_HI_ON_X16) {
        st->hi = 1;
    }

    /* Reference channel not working: never divide by it. */
    if (rx < VM_VREF_MIN_X16) {
        st->shown_valid = 0;
        vm_render_fault(out);
        return;
    }

    v = vm_value_v(sx, rx);

    /* Hold the shown tenth until the reading leaves a band of
     * +-(0.5 + 0.4) tenth around it, then jump to the rounded value. */
    if (!st->shown_valid) {
        st->shown_tenths = (uint16_t)vm_tenths_round(sx, rx);
        st->shown_valid = 1;
    } else {
        uint32_t centre = (uint32_t)st->shown_tenths * VM_V_PER_TENTH;
        uint32_t diff = (v > centre) ? (v - centre) : (centre - v);
        if (diff > VM_V_PER_TENTH / 2u + VM_HYST_V)
            st->shown_tenths = (uint16_t)vm_tenths_round(sx, rx);
    }

    if (st->hi)
        vm_render_hi(out);
    else if (st->shown_tenths < VM_LO_TENTHS)
        vm_render_lo(out);
    else
        vm_render_tenths(st->shown_tenths, out);
}
