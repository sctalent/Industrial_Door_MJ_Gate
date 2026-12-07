# MJ gate controller – DS1 battery voltmeter firmware (CH32V003A4M6)

Bare-metal firmware for the WCH CH32V003A4M6 (SOP-16) on the MJ hydraulic gate
controller (Rev 1.3). It measures the battery voltage through the R30/R31/RV2
divider and shows it on the 3-digit common-anode 7-segment display DS1.
The measurement is ratiometric against the MCU's internal 1.20 V reference
(VREFINT), so it stays correct when the battery is low and the 78L05 drops
out (see *Low battery behaviour*).

> **Test status: NOT tested on hardware.** It builds cleanly with `-Werror`. It
> passes a host unit test of the conversion, formatting and hysteresis code,
> and an instruction-level simulation of the final binary with modelled
> peripherals (see *Testing*). The register-level assumptions about the
> CH32V003 (listed at the top of `src/ch32v003_regs.h`) have not been checked
> on silicon. Bring up one board before releasing the image to JLCPCB.

## Files

| Path | Contents |
|---|---|
| `MJ_DS1_voltmeter.hex` | Intel HEX, addresses from 0x00000000 (flash boot alias, same as MounRiver output) |
| `MJ_DS1_voltmeter.bin` | Raw image, byte 0 = flash start (0x08000000, aliased at 0x00000000), 2156 bytes |
| `src/main.c` | Clock, GPIO, ADC, SysTick multiplex ISR, IWDG, main loop |
| `src/voltmeter.c/.h` | Hardware-free logic: scaling, IIR filter, hysteresis, LO/HI, glyphs, pin bit mapping |
| `src/ch32v003_regs.h` | Own register definitions, with the list of unverified details |
| `src/startup.S` | Vector table at 0x0 (QingKe V2A PFIC layout), reset, .data copy, .bss clear |
| `src/link.ld` | 16 KB flash at 0x0, 2 KB SRAM at 0x20000000 |
| `test/host_test.c` | Host unit test (all ADC codes, sense/VREFINT grid, glyphs, hysteresis, noise, low battery, IIR) |
| `test/rv32ec_sim.py` | RV32EC instruction-set simulator that runs the `.bin` with modelled peripherals |

SHA-256 of the released images:
```
7d381095ee1552d3a6e94c71d9c0cd4e88136bfe757950e92c5a219f53d20a65  MJ_DS1_voltmeter.bin
c00494d1cfc875a6da7aa86a25e0105954bac32519c8865c88bd94da178971ff  MJ_DS1_voltmeter.hex
```

## What it does

* **Clock**: HSI 24 MHz, HCLK = SYSCLK/1, flash 1 wait state, no PLL. ADC clock is HCLK/2 = 12 MHz.
* **Start-up**: all segments and decimal points light for 0.5 s as a lamp test. The display then stays blank for about 0.26 s while the first 8 readings are filtered, so the first value shown is already averaged.
* **Multiplexing**: the SysTick interrupt fires every 2 ms and drives one digit per tick (6 ms frame, about 167 Hz, 1/3 duty). Each tick it:
  1. converts the sense input (channel 6) and then VREFINT (channel 8), back to back (~42 µs), while the current digit is still steadily lit,
  2. switches all three digits off and blanks all segments and the DP,
  3. waits about 2 µs so the P-FET gate is fully off,
  4. loads the next digit's segments, then switches that digit on.
* **Measurement**: ADC channel 6 (PD6, sense) and channel 8 (internal VREFINT, 1.20 V typ.), both with the longest sample time (241 cycles). Reset calibration and calibration run at power-up.
  * Each reading is a pair of 16-sample sums, one pair of conversions per tick (32 ms).
  * Each tick's two samples are taken ~21 µs apart, so they see the same VDD. VDD ripple from the multiplexed LED load cancels in the ratio.
  * Both sums go through the same IIR low-pass with k = 1/8 (τ ≈ 0.26 s).
* **Update rate**: the shown value is refreshed every 8 readings (256 ms, about 3.9 updates/s).
* **Hysteresis**: the shown tenth is held until the filtered reading moves more than 0.09 V (0.5 + 0.4 of a digit) away from it. It then jumps to the correctly rounded value. In the tests, ±1 or ±2 counts of noise on every sample of both channels never made the last digit flicker. The cost is that after a slow change the display can sit up to 0.09 V from the true value (e.g. a true 14.98 V approached from below can stay at `14.9`).
* **Format**: `XX.X` with the DP on DIG2 (e.g. `12.6`). Values below 10 V get a leading blank (` 9.8`).
  * `LO` (on DIG1–DIG2, DIG3 blank) is shown when the value rounds below 5.0 V.
  * `HI` is shown when the filtered sense input is ≥ 1020 counts, i.e. saturating (it clears below 1018).
  * The `I` of `HI` is drawn with segments B+C.
  * `---` (segment G on all three digits) means the VREFINT reading is implausible (under 100 counts, including 0). The firmware never divides by it.
* **Watchdog**: the IWDG is started after the lamp test, with a timeout of about 1 s (LSI/64, reload 2000; 0.85–1.28 s over the LSI tolerance). The main loop feeds it only if the 2 ms tick is advancing *and* a valid reading of **both** channels arrived in the last 250 ms. Valid means all 16 sense and 16 VREFINT conversions completed and the VREFINT sum is plausible. A hang, a stuck ADC or a dead VREFINT channel therefore ends in a reset, which shows as the lamp test repeating every ~1.5 s. The IWDG is not running during the lamp test or calibration.

## Pin map (SOP-16)

| Pin | Port | Function | Config |
|---|---|---|---|
| 16 | PC0 | seg A | push-pull, active low |
| 1 | PC1 | seg B | push-pull, active low |
| 2 | PC2 | seg C | push-pull, active low |
| 3 | PC3 | seg D | push-pull, active low |
| 4 | PC4 | seg E | push-pull, active low |
| 5 | PC6 | seg F | push-pull, active low |
| 6 | PC7 | seg G | push-pull, active low |
| 12 | PA1 | DP | push-pull, active low |
| 8 | PD4 | DIG1 (left) P-FET gate | push-pull, low = on |
| 9 | PD5 | DIG2 P-FET gate | push-pull, low = on |
| 13 | PA2 | DIG3 (right) P-FET gate | push-pull, low = on |
| 10 | PD6 | V sense, ADC A6 | analog input |
| – | – | VREFINT, ADC channel 8 (internal) | enabled via ADC_CTLR2 bit 23 (assumption) |
| 7 | PD1 | SWIO | untouched |
| 11 | PD7 | NC | input pull-up |
| – | PC5, PD0, PD2, PD3 | not bonded on SOP-16 | input pull-up |

All outputs are set to "off" (high) in the output latch before they are switched to output mode. This means no segment or digit glitches on at reset; the 10k gate pull-ups keep the digits off before that.

## Scaling

Divider: V_batt → R30 100k → node → (R31 20k + RV2 0–5k) → GND. The ratio is (20k+RV2)/(120k+RV2): 0.1667 at RV2 = 0, 0.18367 at the 2.5k midpoint and 0.2000 at 5k.

The ADC converts both the divider node and VREFINT against VDD. Their ratio removes VDD:

```
V_batt = (sense / vref) × 1.20 × 122.5 / 22.5
tenths = round(196 × sense_x16 / (3 × vref_x16))     x16 = filtered sum of 16 samples
```

Only integer arithmetic is used. The firmware computes `sense_x16 × 50176 / (3 × vref_x16)` in 1/256-tenth units; the rounding from that is exact. The division comes from libgcc's rv32e `__udivsi3`.

At VDD = 5.0 V, VREFINT reads 1.20/5.0 × 1024 ≈ 246 counts:

| Sense counts (VDD 5.0 V) | Display |
|---|---|
| 0 … 186 | `LO` |
| 187 | ` 5.0` |
| 368 | ` 9.8` |
| 376 | `10.0` |
| 451 | `12.0` |
| 474 | `12.6` |
| 564 | `15.0` |
| 1019 | `27.1` (highest number shown) |
| 1020 … 1023 | `HI` |

**Resolution and noise at 12 V** (VDD 5.0 V):

* One sense count is 26.6 mV.
* One VREFINT count is 1/246 = 0.41 %, i.e. 49 mV at 12 V. VREFINT therefore sets the raw single-sample resolution (about 0.05 V).
* After the 16-sample sums and the IIR filter, the resolution is about 3 mV. With simulated ±1-count noise on every sample of both channels, the filtered value stayed within 11.992–12.009 V (17 mV peak-to-peak) over 4000 readings, well inside the ±0.09 V hysteresis band.
* In a perfectly noise-free ADC, the rounding of VREFINT to whole counts would leave a fixed offset of up to ±0.2 % (±24 mV at 12 V). Calibration at 12 V removes it at VDD = 5 V.

The full-scale ceiling, where the sense input saturates and `HI` appears, is still set by VDD. With VDD at 5.0 V it is about 25 V at RV2 = 5k, 27.2 V at the midpoint and 30 V at RV2 = 0.

RV2 covers about ±9 % around nominal. That absorbs VREFINT's ±2.5 % (1.17–1.23 V, datasheet table 3-5) plus the resistor tolerances. The test checks that VREFINT = 1.17 V needs RV2 ≈ 1.8k and 1.23 V needs RV2 ≈ 3.2k. The 78L05's own tolerance no longer matters.

## Low battery behaviour

+12V reaches the 78L05 through Schottky D1 (~0.4 V), and the 78L05 needs ~1.7 V of headroom. Below about 7.1 V of battery, VDD therefore follows the battery down (VDD ≈ V_batt − 2.1 V).

The previous firmware used VDD as its ADC reference. In dropout its reading went falsely **high**: a 6 V battery showed 7.7 V and 5.2 V showed 8.4 V. This firmware divides by VREFINT, so the reading stays correct:

| Battery | VDD | Old firmware (VDD reference) | This firmware |
|---|---|---|---|
| 12.0 V | 5.00 V | 12.0 | 12.0 |
| 9.0 V | 5.00 V | 9.0 | 9.0 |
| 8.0 V | 5.00 V | 8.0 | 8.0 |
| 7.0 V | 4.90 V | 7.2 | 7.0 |
| 6.0 V | 3.90 V | 7.7 | 6.0 |
| 5.2 V | 3.10 V | 8.4 | 5.2 |
| 4.9 V | 2.80 V | 8.7 | `LO` |

The figures come from the model above, with the ADC ideal apart from quantisation.

* **Correct readings down to about 4.8–5.0 V of battery.** At that point VDD reaches the MCU's 2.7 V minimum.
* **`LO` below 5.0 V.** Values that round below 5.0 show `LO`.
* **A dead battery at 8–9 V shows 8.x–9.x.** The 78L05 is not yet in dropout there, so the old firmware already read these correctly. The new firmware also stays correct further down.
* **Display brightness:** the display dims as VDD falls, because the segment current through 470 Ω falls. It goes dark once the MCU stops, below its minimum supply.
* **Not modelled:** the MCU's behaviour between 2.7 V and its reset threshold is not modelled.

## Calibration

1. Power the controller and let it run for at least 10 s.
2. Apply exactly **12.00 V** DC to the battery input. Use a lab supply checked with a good meter.
3. Turn RV2 until the display reads **12.0**.
4. The display reacts with a lag (about 2 s for the filter to settle fully, updated 4 times/s) and has ±0.09 V hysteresis, so turn RV2 slowly. To centre the setting, find the point where it just changes to 12.1 and the point where it just changes to 11.9, then set RV2 halfway between them.

The reading is ratiometric to VREFINT, so the calibration corrects VREFINT's part-to-part error (±2.5 %) together with the divider tolerances. The 78L05's voltage and drift no longer affect the reading. VREFINT's own temperature drift does: the datasheet gives 1.17–1.23 V over −40…85 °C, but not a separate drift figure.

## Building

The toolchain is Ubuntu noble's `gcc-riscv64-unknown-elf` 13.2 and `binutils-riscv64-unknown-elf` 2.42. No libc is used. libgcc comes from the toolchain's `rv32e/ilp32e` multilib.

No root is needed. Download and extract the packages into a local folder:
```
apt download gcc-riscv64-unknown-elf binutils-riscv64-unknown-elf
for d in *.deb; do dpkg -x "$d" rvtc; done
export PATH=$PWD/rvtc/usr/bin:$PATH        # no extra shared libraries were needed
```

Then build and test:
```
cd firmware
make            # -> build/MJ_DS1_voltmeter.elf/.map/.lst, MJ_DS1_voltmeter.hex/.bin
make test       # host unit test (needs host gcc)
python3 test/rv32ec_sim.py MJ_DS1_voltmeter.bin   # instruction-level sim, ~3 min
```

Compiler flags: `-march=rv32ec_zicsr -mabi=ilp32e -Os -ffreestanding -nostdlib -Wall -Wextra -Werror`. The link uses `-nostartfiles -T src/link.ld -lgcc`.

Size: text 2156 B (13.2 % of 16 KB), data 0 B, bss 40 B. The linker script also reserves 512 B for the stack; measured worst-case stack use is under 100 B.

## Flashing with WCH-LinkE

The board's programming pads are **TP19 = +5V**, **TP20 = SWIO**, **TP21 = GND**.

Wiring:

| WCH-LinkE | Board |
|---|---|
| SWDIO | TP20 |
| GND | TP21 |
| 3V3 or 5V (optional) | TP19 |

Powering the board:

* **Preferred:** power the board from its normal supply and connect only SWDIO and GND.
* **Alternative:** with the board's own supply disconnected, feed TP19 from the WCH-LinkE. This back-feeds the 78L05 output and powers everything on the +5V rail, so check that the LinkE can supply it.
* **Not verified:** whether the WCH-LinkE's SWIO level talks reliably to a CH32V003 running at 5 V. If it does not connect, run the board at 3.3 V from the LinkE for programming.

**wlink** (open-source CLI, `cargo install wlink`). Option names can differ between versions; check `wlink --help`.
```
wlink status                                  # should identify a CH32V003
wlink flash MJ_DS1_voltmeter.hex              # or:
wlink flash --address 0x08000000 MJ_DS1_voltmeter.bin
```

**WCH-LinkUtility** (Windows):
1. Set the MCU core to RISC-V and the series to CH32V00X.
2. Connect.
3. Load `MJ_DS1_voltmeter.hex`, or load `MJ_DS1_voltmeter.bin` at start address 0x08000000.
4. Tick Program + Verify (+ Reset and Run), then Execute.
5. Leave the option bytes and read protection alone.

**JLCPCB pre-programming**: supply `MJ_DS1_voltmeter.hex`, or the `.bin` with load address 0x08000000 (flash start; 0x00000000 is its boot alias). Do not change the option bytes or user word. PD7 can stay as NRST or GPIO, since it is NC on this board.

Watchdog note: the IWDG is only started by the firmware about 0.5 s after reset. A programmer that resets and halts the core before erasing is therefore not affected by it. That is the usual flow, but it has not been checked for wlink or WCH-LinkUtility. If programming a chip that is already running this firmware fails, power-cycle the board and retry immediately, or use the tool's erase or unprotect command first.

## Testing

### Host unit test (`make test`, passes)

`test/host_test.c` compiles the same `src/voltmeter.c` that goes into the firmware. It checks:

* **Conversion:** 2.66 million (sense, VREFINT) sum pairs, covering VDD from 5.5 V down to below 2.7 V. Each must match an independent exact-rounding formula.
* **All 1024 sense codes at VDD 5 V:** the expected display text for each, a monotonic display, and the LO boundary (186/187) and HI boundary (1019/1020).
* **Named points:** 376/451/564 → 10.0/12.0/15.0, 368 → ` 9.8` and 474 → `12.6`.
* **VREFINT fault:** a reading of 0 or under 100 counts shows `---`.
* **Formatting:** every value from 5.0 to 99.9. The bitmasks for 0–9, L, O, H, I, dash and blank. The port bit mapping.
* **Hysteresis:**
  * Slow sweeps of sense, and of VREFINT, never step against the direction of the sweep.
  * The shown value is always within 0.9 of a digit of the true value.
  * A ±1-count square wave on sense with no filtering never flickers.
* **Noise through the real chain** (16-sample sums, IIR, update every 8 readings):
  * Uniform ±1 and ±2 counts on every sample of both channels, at 3329 sense levels, for 14 s each.
  * Result: **0 flicker**. ±1 count gives no change at all. ±2 counts gives 5 levels with a single one-way correction of the first value, and no flicker.
* **Low battery:** VDD = min(5, V_batt − 2.1) ≥ 2.7 V, for VREFINT = 1.17, 1.20 and 1.23 V with RV2 calibrated at 12.00 V.
  * 15 … 5.05 V must read within 0.1 V of the truth. Measured worst case: 0.05 V, both noise-free and with noise.
  * 4.9, 4.5 and 4.0 V must show `LO`.
* **IIR and HI:** HI hysteresis, exact IIR settling, and no overflow at full scale.

Result: `7127 checks, 0 failures -> PASS`.

### Instruction-level simulation (`test/rv32ec_sim.py`, passes)

The script is a small RV32EC+Zicsr interpreter, including the compressed instructions. It traps on any use of x16–x31, M-extension instructions or misaligned accesses. It runs the actual `.bin` from address 0 through the vector table, startup, ISR entry and `mret`, with behavioural models of RCC, FLASH, GPIO, ADC (with channel selection), SysTick, PFIC and IWDG. Time is scaled 24:1.

It checks:

* **Init:** the register values written. These include CTLR2 with TSVREFE (bit 23), and SAMPTR2 = 241 cycles on channels 6 and 8.
* **ADC sequencing:** conversions alternate ch6/ch8, one pair per tick.
* **Start-up:** the lamp test shows `8.8.8.`, then the display stays blank until the first filtered value.
* **Fixed values:** 376, 564, 368, 100 and 1023 counts.
* **Collapsing VDD:** battery 12, 8, 6 and 5.2 V read 12.0, 8.0, 6.0 and 5.2, and 4.9 V shows `LO`.
* **VREFINT stuck at 0:** shows `---` and watchdog feeding stops.
* **Multiplexing:** no segment changes while a digit is lit, two digits are never on together, and the digit order is DIG1 → DIG2 → DIG3.
* **Step response:** 451 → 564 counts, with an update rate of at most about 4 Hz.
* **Noise:** no flicker with random ±1-count noise on both channels.
* **Stuck ADC:** the ISR keeps running but watchdog feeding stops.

The peripheral models encode the same understanding of the reference manual that the firmware was written from. The simulation therefore tests the software, **not** the hardware assumptions.

### Not done

Any test on real hardware. Before the JLCPCB order, check on one board:

* Lamp test, then a plausible reading.
* No ghosting.
* Calibration at 12.00 V.
* Linearity at 10 V and 15 V.
* That VREFINT actually converts: a plausible reading rather than `---` or a repeating lamp test. This depends on the unverified enable bit.
* A low-battery sweep from 12 V down to 4.5 V on a lab supply: the reading should track, and `LO` should appear below 5.0 V.
* That the watchdog does not reset the board in normal operation (no repeating lamp test).
