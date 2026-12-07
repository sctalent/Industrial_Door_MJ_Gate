/*
 * host_test.c - host unit test for src/voltmeter.c (the exact code that is
 * linked into the firmware). Build and run with `make test`.
 *
 * Model used for the "board" cases:
 *   VDD   = min(5.0, Vbatt - 0.4 (D1) - 1.7 (78L05 dropout)), floor 2.7 V
 *   sense = Vbatt * ratio / VDD * 1024      (ratio 0.18367 at RV2 midpoint)
 *   vref  = VREFINT / VDD * 1024            (VREFINT 1.20 V typ.)
 *   each sample = round(true + noise), clamped 0..1023
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "voltmeter.h"

static int failures;
static int checks;

#define CHECK(cond, ...) do {                                  \
        checks++;                                              \
        if (!(cond)) {                                         \
            failures++;                                        \
            if (failures <= 30) {                              \
                printf("FAIL %s:%d: ", __FILE__, __LINE__);    \
                printf(__VA_ARGS__);                           \
                printf("\n");                                  \
            }                                                  \
        }                                                      \
    } while (0)

#define RATIO_MID   (22.5 / 122.5)
#define VREF_NOM_X16 3932u          /* 1.20 / 5.0 * 1024 * 16 = 3932.16 */

/* Independent segment description: letters "ABCDEFG" -> bitmask */
static unsigned mask_from_letters(const char *s)
{
    unsigned m = 0;
    for (; *s; s++)
        m |= 1u << (*s - 'A');
    return m;
}

static const char *digit_letters[10] = {
    "ABCDEF", "BC", "ABDEG", "ABCDG", "BCFG",
    "ACDFG", "ACDEFG", "ABC", "ABCDEFG", "ABCDFG"
};

/* Decode 3 glyphs back to text, e.g. "12.6", " 9.8", "LO ", "HI ", "---". */
static void decode(const uint8_t g[3], char *out)
{
    int k = 0;
    for (int d = 0; d < 3; d++) {
        unsigned s = g[d] & 0x7Fu;
        char c = '?';
        if (s == 0) c = ' ';
        for (int i = 0; i < 10; i++)
            if (s == mask_from_letters(digit_letters[i]))
                c = (char)('0' + i);
        if (s == mask_from_letters("DEF")) c = 'L';
        if (s == mask_from_letters("BCEFG")) c = 'H';
        if (s == mask_from_letters("G")) c = '-';
        out[k++] = c;
        if (g[d] & VM_SEG_DP) out[k++] = '.';
    }
    out[k] = 0;
    if (out[0] == 'L' && out[1] == '0') out[1] = 'O';
    if (out[0] == 'H' && out[1] == '1') out[1] = 'I';
}

/* Reference rounding, independent of the 1/256-tenth path in the code:
 * tenths = round_half_up(196 s / (3 r)) */
static long ref_tenths_int(unsigned long s16, unsigned long r16)
{
    return (long)((2ul * 196ul * s16 + 3ul * r16) / (6ul * r16));
}

static double true_tenths(double s16, double r16)
{
    return s16 * 1.20 * 122.5 / (22.5 * r16) * 10.0;
}

static void show_fresh(uint32_t s16, uint32_t r16, uint8_t g[3])
{
    vm_state_t st;
    vm_init(&st);
    vm_push(&st, s16, r16);
    vm_update(&st, g);
}

static long rank_of(const char *txt)
{
    if (!strcmp(txt, "LO ")) return -1;
    if (!strcmp(txt, "HI ")) return 100000;
    return lround(atof(txt) * 10.0);
}

/* ---- small deterministic PRNG (xorshift32) ---- */
static uint32_t rng = 12345u;
static double urand(void)   /* [0,1) */
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return (rng >> 8) * (1.0 / 16777216.0);
}

static uint32_t sample(double truth, double noise_amp)
{
    double v = truth + (2.0 * urand() - 1.0) * noise_amp;
    long q = lround(v);
    if (q < 0) q = 0;
    if (q > 1023) q = 1023;
    return (uint32_t)q;
}

/* one 16-sample reading of both channels */
static void reading(double s_true, double r_true, double noise,
                    uint32_t *s16, uint32_t *r16)
{
    uint32_t a = 0, b = 0;
    for (int i = 0; i < 16; i++) {
        a += sample(s_true, noise);
        b += sample(r_true, noise);
    }
    *s16 = a;
    *r16 = b;
}

static double vdd_of(double vbatt)
{
    double v = vbatt - 0.4 - 1.7;
    if (v > 5.0) v = 5.0;
    if (v < 2.7) v = 2.7;
    return v;
}

/* ------------------------------------------------------------------ */
static void test_glyphs(void)
{
    for (int i = 0; i < 10; i++)
        CHECK(vm_digit_glyph[i] == mask_from_letters(digit_letters[i]),
              "digit %d glyph 0x%02X", i, vm_digit_glyph[i]);
    CHECK(VM_GLYPH_L == mask_from_letters("DEF"), "L");
    CHECK(VM_GLYPH_O == mask_from_letters("ABCDEF"), "O");
    CHECK(VM_GLYPH_H == mask_from_letters("BCEFG"), "H");
    CHECK(VM_GLYPH_I == mask_from_letters("BC"), "I");
    CHECK(VM_GLYPH_DASH == mask_from_letters("G"), "dash");
    CHECK(VM_GLYPH_BLANK == 0, "blank");
    CHECK(VM_SEG_DP == 0x80, "DP bit");
    for (int i = 0; i < 10; i++)
        for (int j = i + 1; j < 10; j++)
            CHECK(vm_digit_glyph[i] != vm_digit_glyph[j], "dup %d %d", i, j);

    printf("glyph table:");
    for (int i = 0; i < 10; i++) printf(" %d=0x%02X", i, vm_digit_glyph[i]);
    printf("  L=0x%02X O=0x%02X H=0x%02X I=0x%02X -=0x%02X blank=0x%02X\n",
           VM_GLYPH_L, VM_GLYPH_O, VM_GLYPH_H, VM_GLYPH_I, VM_GLYPH_DASH,
           VM_GLYPH_BLANK);
}

static void test_pin_mapping(void)
{
    static const unsigned pc_bit[7] = { 0, 1, 2, 3, 4, 6, 7 };
    for (int s = 0; s < 7; s++) {
        CHECK(vm_portc_bits(1u << s) == (1u << pc_bit[s]), "seg %c", 'A' + s);
        CHECK(vm_porta_bits(1u << s) == 0, "seg %c on PA", 'A' + s);
    }
    CHECK(vm_portc_bits(VM_SEG_DP) == 0, "DP not on PC");
    CHECK(vm_porta_bits(VM_SEG_DP) == (1u << 1), "DP on PA1");
    CHECK(vm_portc_bits(0xFF) == VM_PORTC_SEG_MASK, "all segs mask");
    CHECK((VM_PORTC_SEG_MASK & (1u << 5)) == 0, "PC5 unused");
}

/* Stateless conversion vs. independent reference over a grid of sense and
 * vref sums (covers VDD 5.5 V .. below 2.7 V). */
static void test_conversion_grid(void)
{
    long n = 0;
    double max_dev = 0;
    for (uint32_t r = VM_VREF_MIN_X16; r <= VM_MAX_X16; r += 7) {
        for (uint32_t s = 0; s <= VM_MAX_X16; s += 13) {
            long a = (long)vm_tenths_round(s, r);
            long b = ref_tenths_int(s, r);
            double t = true_tenths(s, r);
            double dev = fabs(a - t);
            if (dev > max_dev) max_dev = dev;
            if (a != b) {
                CHECK(0, "s=%u r=%u: %ld vs %ld", s, r, a, b);
            }
            n++;
        }
    }
    CHECK(max_dev <= 0.5 + 1e-9, "rounding deviation %.4f", max_dev);
    printf("conversion grid: %ld (sense, vref) pairs match exact rounding, max |shown-true| %.4f tenth\n",
           n, max_dev);
}

static void test_all_counts(void)
{
    long prev_rank = -2;
    int first_num = -1, first_hi = -1, last_lo = -1;

    for (int c = 0; c <= 1023; c++) {
        uint8_t g[3];
        char txt[32], exp[32];
        long t = ref_tenths_int((unsigned long)c * 16u, VREF_NOM_X16);

        show_fresh((uint32_t)c * 16u, VREF_NOM_X16, g);
        decode(g, txt);

        if (c >= 1020)
            strcpy(exp, "HI ");
        else if (t < 50)
            strcpy(exp, "LO ");
        else
            snprintf(exp, sizeof exp, "%2ld.%ld", t / 10, t % 10);
        CHECK(!strcmp(txt, exp), "count %d: shows '%s' expected '%s'", c, txt, exp);

        long r = rank_of(txt);
        CHECK(r >= prev_rank, "count %d: not monotonic (%ld < %ld)", c, r, prev_rank);
        prev_rank = r;

        if (!strcmp(txt, "LO ")) last_lo = c;
        if (first_num < 0 && txt[0] != 'L' && txt[0] != 'H') first_num = c;
        if (first_hi < 0 && !strcmp(txt, "HI ")) first_hi = c;
    }
    CHECK(last_lo + 1 == first_num, "LO/number boundary");
    CHECK(first_hi == 1020, "HI starts at %d", first_hi);
    printf("all 1024 sense counts at VDD 5.0 V (vref 245.75 counts): last LO at %d, "
           "first number at %d, last number at 1019, HI from %d\n",
           last_lo, first_num, first_hi);
}

static void test_named_points(void)
{
    static const struct { int counts; const char *txt; } pts[] = {
        { 0, "LO " }, { 186, "LO " }, { 187, " 5.0" }, { 368, " 9.8" },
        { 376, "10.0" }, { 451, "12.0" }, { 474, "12.6" }, { 564, "15.0" },
        { 1019, "27.1" }, { 1020, "HI " }, { 1023, "HI " },
    };
    printf("named points (VDD 5.0 V, vref sum %u):\n", VREF_NOM_X16);
    for (unsigned i = 0; i < sizeof pts / sizeof pts[0]; i++) {
        uint8_t g[3];
        char txt[32];
        show_fresh((uint32_t)pts[i].counts * 16u, VREF_NOM_X16, g);
        decode(g, txt);
        CHECK(!strcmp(txt, pts[i].txt), "count %d shows '%s' expected '%s'",
              pts[i].counts, txt, pts[i].txt);
        printf("  %4d counts -> '%s'  (glyphs %02X %02X %02X)\n",
               pts[i].counts, txt, g[0], g[1], g[2]);
    }
}

static void test_fault(void)
{
    uint8_t g[3];
    char txt[32];
    show_fresh(451u * 16u, 0, g);
    decode(g, txt);
    CHECK(!strcmp(txt, "---"), "vref 0 -> '%s'", txt);
    show_fresh(451u * 16u, VM_VREF_MIN_X16 - 1u, g);
    decode(g, txt);
    CHECK(!strcmp(txt, "---"), "vref 99.9 counts -> '%s'", txt);
    show_fresh(0, 0, g);
    decode(g, txt);
    CHECK(!strcmp(txt, "---"), "all zero -> '%s'", txt);
    show_fresh(300u * 16u, VM_VREF_MIN_X16, g);
    decode(g, txt);
    CHECK(txt[0] != '-', "vref 100 counts accepted -> '%s'", txt);
    /* extremes do not overflow */
    CHECK(vm_tenths_round(VM_MAX_X16, VM_VREF_MIN_X16) ==
          (uint32_t)ref_tenths_int(VM_MAX_X16, VM_VREF_MIN_X16), "max ratio");
    printf("fault handling: vref < 100 counts (incl. 0) -> '---', no division\n");
}

static void test_formatting(void)
{
    uint8_t g[3];
    char txt[32];
    for (unsigned t = 50; t <= 999; t++) {
        char exp[32];
        vm_render_tenths(t, g);
        decode(g, txt);
        snprintf(exp, sizeof exp, "%2u.%u", t / 10, t % 10);
        CHECK(!strcmp(txt, exp), "render %u -> '%s'", t, txt);
        CHECK(g[0] == (t >= 100 ? vm_digit_glyph[t / 100] : 0), "DIG1 %u", t);
        CHECK(g[1] == (vm_digit_glyph[(t / 10) % 10] | VM_SEG_DP), "DIG2 %u", t);
        CHECK(g[2] == vm_digit_glyph[t % 10], "DIG3 %u", t);
        CHECK(!(g[0] & VM_SEG_DP) && !(g[2] & VM_SEG_DP), "DP only DIG2 %u", t);
    }
    vm_render_lo(g);
    CHECK(g[0] == VM_GLYPH_L && g[1] == VM_GLYPH_O && g[2] == 0, "LO glyphs");
    vm_render_hi(g);
    CHECK(g[0] == VM_GLYPH_H && g[1] == VM_GLYPH_I && g[2] == 0, "HI glyphs");
    vm_render_fault(g);
    CHECK(g[0] == VM_GLYPH_DASH && g[1] == VM_GLYPH_DASH && g[2] == VM_GLYPH_DASH, "fault glyphs");
}

static void test_hysteresis(void)
{
    vm_state_t st;
    uint8_t g[3];
    int changes_up = 0, changes_down = 0, bad_dir = 0;
    double max_err = 0.0;

    /* slow sweep of the sense sum up and down, vref fixed, no IIR */
    vm_init(&st);
    st.primed = 1;
    st.filt_r = VREF_NOM_X16 << VM_IIR_SHIFT;
    long prev = -1;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i <= 16368; i++) {
            uint32_t x16 = pass == 0 ? (uint32_t)i : (uint32_t)(16368 - i);
            st.filt_s = x16 << VM_IIR_SHIFT;
            vm_update(&st, g);
            long shown = st.shown_tenths;
            double err = fabs(shown - true_tenths(x16, VREF_NOM_X16));
            if (err > max_err) max_err = err;
            if (prev >= 0 && shown != prev) {
                if (pass == 0) { changes_up++; if (shown < prev) bad_dir++; }
                else { changes_down++; if (shown > prev) bad_dir++; }
            }
            prev = shown;
        }
    }
    CHECK(bad_dir == 0, "%d steps against sweep direction", bad_dir);
    CHECK(max_err <= 0.9 + 1.0 / 256 + 1e-9, "max hysteresis error %.3f tenth", max_err);
    printf("hysteresis sweep (sense, vref fixed): %d up-steps, %d down-steps, max |shown-true| = %.3f tenth\n",
           changes_up, changes_down, max_err);

    /* same with the vref sum swept (VDD 5.5 V -> 2.7 V) at fixed sense */
    vm_init(&st);
    st.primed = 1;
    st.filt_s = (451u * 16u) << VM_IIR_SHIFT;
    prev = -1;
    bad_dir = 0;
    max_err = 0;
    for (uint32_t r = 3574; r <= 7282; r++) {
        st.filt_r = r << VM_IIR_SHIFT;
        vm_update(&st, g);
        long shown = st.shown_tenths;
        double err = fabs(shown - true_tenths(451u * 16u, r));
        if (err > max_err) max_err = err;
        if (prev >= 0 && shown > prev) bad_dir++;   /* larger vref -> lower V */
        prev = shown;
    }
    CHECK(bad_dir == 0, "vref sweep: %d steps against direction", bad_dir);
    CHECK(max_err <= 0.9 + 1.0 / 256 + 1e-9, "vref sweep max err %.3f", max_err);

    /* deterministic +-1 raw count dither of the sense channel with no
     * filtering at all (worst case), vref at nominal */
    int flicker = 0;
    for (int c = 2; c <= 1015; c++) {
        vm_init(&st);
        vm_push(&st, (uint32_t)c * 16u, VREF_NOM_X16);
        vm_update(&st, g);
        unsigned first = st.shown_tenths;
        for (int k = 0; k < 64; k++) {
            uint32_t x = (uint32_t)(c * 16 + ((k & 1) ? 16 : -16));
            st.filt_s = x << VM_IIR_SHIFT;
            vm_update(&st, g);
            if (st.shown_tenths != first) { flicker++; break; }
        }
    }
    CHECK(flicker == 0, "%d counts flicker under +-1 count sense dither", flicker);
    printf("dither A: +-1 count square-wave on sense, unfiltered, every count 2..1015 -> %d flicker cases\n",
           flicker);

    /* HI hysteresis */
    vm_init(&st);
    vm_push(&st, 1020u * 16u, VREF_NOM_X16); vm_update(&st, g);
    CHECK(st.hi == 1, "HI on at 1020");
    st.filt_s = (1019u * 16u) << VM_IIR_SHIFT; vm_update(&st, g);
    CHECK(st.hi == 1, "HI held at 1019");
    st.filt_s = (1018u * 16u) << VM_IIR_SHIFT; vm_update(&st, g);
    CHECK(st.hi == 1, "HI held at 1018");
    st.filt_s = (1018u * 16u - 1u) << VM_IIR_SHIFT; vm_update(&st, g);
    CHECK(st.hi == 0, "HI off below 1018");
}

/* Run the real chain exactly as main.c does: per-sample noise -> 16-sample
 * sums -> IIR (seeded by the first reading) -> display update after every
 * 8th reading (the first one after 8 readings = 256 ms).
 * Counts, from the FIRST value displayed:
 *   *changes - any change of the shown text
 *   return   - flicker: a change BACK to a text shown earlier (A->B->A)
 * v_min/v_max: span of the filtered value in volts after `settle` readings. */
static int run_chain(double s_true, double r_true, double noise,
                     int settle, int readings, char *final_txt,
                     double *v_min, double *v_max, int *changes)
{
    vm_state_t st;
    uint8_t g[3];
    char txt[32], seen[64][32];
    int nseen = 0, flick = 0;
    vm_init(&st);
    *changes = 0;
    *v_min = 1e9; *v_max = -1e9;
    final_txt[0] = 0;
    for (int i = 0; i < settle + readings; i++) {
        uint32_t s16, r16;
        reading(s_true, r_true, noise, &s16, &r16);
        vm_push(&st, s16, r16);
        if (i >= settle && vm_vref_x16(&st) > 0) {
            double v = vm_value_v(vm_sense_x16(&st), vm_vref_x16(&st)) / 2560.0;
            if (v < *v_min) *v_min = v;
            if (v > *v_max) *v_max = v;
        }
        if (i % 8 == 7) {
            vm_update(&st, g);
            decode(g, txt);
            if (nseen && strcmp(txt, seen[nseen - 1])) {
                (*changes)++;
                for (int k = 0; k < nseen - 1; k++)
                    if (!strcmp(txt, seen[k]))
                        flick++;
            }
            if (!nseen || strcmp(txt, seen[nseen - 1])) {
                if (nseen < 64)
                    strcpy(seen[nseen++], txt);
            }
            strcpy(final_txt, txt);
        }
    }
    return flick;
}

static void test_noise_chain(void)
{
    const double r_true = 1.20 / 5.0 * 1024.0;   /* 245.76 */
    char txt[32];
    double vmin, vmax;
    int ch;
    for (int amp = 1; amp <= 2; amp++) {
        int flicker_levels = 0, corr_levels = 0, cases = 0;
        for (double c = 187.0; c <= 1019.0; c += 0.25) {
            int fl = run_chain(c, r_true, (double)amp, 0, 440, txt, &vmin, &vmax, &ch);
            cases++;
            if (fl) flicker_levels++;
            if (ch) corr_levels++;
        }
        CHECK(flicker_levels == 0, "noise +-%d: %d of %d levels flicker", amp, flicker_levels, cases);
        printf("dither B: uniform +-%d count noise on EVERY sample of BOTH channels, "
               "through 16-sum + IIR, %d sense levels 187..1019 step 0.25, 55 updates (14 s) each:\n"
               "          %d levels flicker (return to an earlier value); %d levels make one "
               "or more one-way corrections (first value off by a digit, then settles)\n",
               amp, cases, flicker_levels, corr_levels);
    }
    /* noise of the filtered value at 12 V */
    double s12 = 12.0 * RATIO_MID / 5.0 * 1024.0;
    run_chain(s12, r_true, 1.0, 40, 4000, txt, &vmin, &vmax, &ch);
    printf("  at 12.00 V (sense %.1f, vref %.2f counts), +-1 count noise: filtered value "
           "spans %.3f..%.3f V (p-p %.3f V) over 4000 readings, display '%s'\n",
           s12, r_true, vmin, vmax, vmax - vmin, txt);
    CHECK(!strcmp(txt, "12.0"), "12 V noisy -> '%s'", txt);
}

/* VDD collapses with the battery (78L05 dropout) */
static void test_low_battery(void)
{
    static const double vb[] = { 15.0, 14.0, 13.0, 12.0, 11.0, 10.0, 9.0, 8.0,
                                 7.5, 7.0, 6.5, 6.0, 5.5, 5.2, 5.05, 4.9, 4.5, 4.0 };
    static const double vrefs[] = { 1.20, 1.17, 1.23 };
    printf("low battery (VDD = min(5, Vb-2.1) >= 2.7 V), RV2 calibrated at 12.00 V:\n");
    for (unsigned k = 0; k < 3; k++) {
        double vrt = vrefs[k];
        /* calibration: RV2 sets the ratio so that 12.00 V reads 12.0 */
        double ratio = RATIO_MID * vrt / 1.20;
        double rv2 = (120000.0 * ratio - 20000.0) / (1.0 - ratio);
        CHECK(rv2 >= 0 && rv2 <= 5000, "VREFINT %.2f needs RV2 %.0f ohm", vrt, rv2);
        printf(" VREFINT %.2f V -> divider ratio %.5f (RV2 = %.0f ohm, range 0..5000)\n",
               vrt, ratio, rv2);
        double worst = 0;
        for (unsigned i = 0; i < sizeof vb / sizeof vb[0]; i++) {
            double vdd = vdd_of(vb[i]);
            double s = vb[i] * ratio / vdd * 1024.0;
            double r = vrt / vdd * 1024.0;
            double vmin, vmax;
            char exact[32], noisy[32];
            /* noise-free (pure quantisation) and noisy (+-1 count) */
            int nch;
            run_chain(s, r, 0.0, 70, 80, exact, &vmin, &vmax, &nch);
            run_chain(s, r, 1.0, 70, 80, noisy, &vmin, &vmax, &nch);
            /* old firmware (VDD reference, 5.0 V assumed) for comparison */
            double old = floor(s + 0.5) * 5.0 * 122.5 / (22.5 * 1024.0);
            if (k == 0)
                printf("   Vb %5.2f  VDD %4.2f  sense %6.1f  vref %5.1f  -> '%s' (noisy '%s')"
                       "   [old VDD-ref firmware: %.1f V]\n",
                       vb[i], vdd, s, r, exact, noisy, old);
            const char *both[2] = { exact, noisy };
            for (int j = 0; j < 2; j++) {
                if (vb[i] < 4.95) {
                    CHECK(!strcmp(both[j], "LO "), "Vb %.2f vref %.2f -> '%s' expected LO",
                          vb[i], vrt, both[j]);
                } else if (vb[i] >= 5.05) {
                    double shown = atof(both[j]);
                    double err = fabs(shown - vb[i]);
                    if (err > worst) worst = err;
                    CHECK(both[j][0] != 'L' && both[j][0] != 'H' && err <= 0.1 + 1e-9,
                          "Vb %.2f vref %.2f -> '%s' (err %.3f)", vb[i], vrt, both[j], err);
                }
            }
        }
        printf("   worst |display - Vb| for Vb >= 5.05 V: %.2f V\n", worst);
    }
}

static void test_iir(void)
{
    vm_state_t st;
    vm_init(&st);
    vm_push(&st, 451u * 16u, VREF_NOM_X16);
    CHECK(vm_sense_x16(&st) == 451u * 16u && vm_vref_x16(&st) == VREF_NOM_X16, "prime");
    int n;
    for (n = 1; n < 500; n++) {
        vm_push(&st, 564u * 16u, 4000u);
        if (vm_sense_x16(&st) == 564u * 16u && vm_vref_x16(&st) == 4000u) break;
    }
    CHECK(n < 200, "IIR settles");
    printf("IIR 1/8: step settles exactly after %d readings (%.2f s at 32 ms)\n", n, n * 0.032);
    for (int k = 0; k < 100; k++) {
        vm_push(&st, 564u * 16u, 4000u);
        CHECK(vm_sense_x16(&st) == 564u * 16u && vm_vref_x16(&st) == 4000u, "IIR stays put");
    }
    vm_init(&st);
    for (int k = 0; k < 1000; k++) vm_push(&st, VM_MAX_X16, VM_MAX_X16);
    CHECK(vm_sense_x16(&st) == VM_MAX_X16 && vm_vref_x16(&st) == VM_MAX_X16, "full scale");
    vm_push(&st, 0xFFFFFFu, 0xFFFFFFu);
    CHECK(vm_sense_x16(&st) <= VM_MAX_X16 && vm_vref_x16(&st) <= VM_MAX_X16, "clamp");
}

int main(void)
{
    test_glyphs();
    test_pin_mapping();
    test_named_points();
    test_conversion_grid();
    test_all_counts();
    test_fault();
    test_formatting();
    test_hysteresis();
    test_noise_chain();
    test_low_battery();
    test_iir();
    printf("%d checks, %d failures -> %s\n", checks, failures,
           failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
