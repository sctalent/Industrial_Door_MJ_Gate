#!/usr/bin/env python3
"""
rv32ec_sim.py - instruction-level smoke test of the built firmware image.

A small RV32EC (+Zicsr) interpreter runs MJ_DS1_voltmeter.bin from address 0
with *behavioural* models of the CH32V003 peripherals the firmware uses
(RCC, FLASH, GPIO, ADC1, SysTick, PFIC, IWDG). The peripheral models encode
this author's understanding of the reference manual - the same assumptions
the firmware was written with - so this test checks the *software* (startup,
vector dispatch, ISR save/restore + mret, multiplexing order, data path,
libgcc division, formatting), NOT the register-level hardware assumptions.

Time is scaled: one simulated SysTick period is STK_CMP+1 // SCALE
instructions (instruction count stands in for cycles).

Usage: python3 test/rv32ec_sim.py [path/to/MJ_DS1_voltmeter.bin]
"""
import sys

SCALE = 24            # 48000 HCLK cycles per tick -> 2000 instructions
VREF_5V = 246         # VREFINT counts at VDD = 5.0 V (1.20 / 5.0 * 1024 = 245.8)
RATIO = 22.5 / 122.5  # divider ratio at the RV2 midpoint


def battery(vbatt, vrefint=1.20):
    """ADC model when VDD collapses with the battery (78L05 dropout)."""
    vdd = min(5.0, vbatt - 0.4 - 1.7)
    vdd = max(vdd, 2.7)
    sense = min(1023, int(round(vbatt * RATIO / vdd * 1024)))
    vref = min(1023, int(round(vrefint / vdd * 1024)))
    return (sense, vref), vdd

FLASH_SIZE = 16 * 1024
RAM_BASE, RAM_SIZE = 0x20000000, 2048

GPIOA, GPIOC, GPIOD = 0x40010800, 0x40011000, 0x40011400
ADC1 = 0x40012400
RCC = 0x40021000
FLASHR = 0x40022000
IWDG = 0x40003000
STK = 0xE000F000
PFIC = 0xE000E000


class SimError(Exception):
    pass


def sext(v, bits):
    m = 1 << (bits - 1)
    return (v & ((1 << bits) - 1) ^ m) - m


class Periph:
    def __init__(self, adc_value, adc_stuck=False, scale=SCALE):
        self.scale = scale
        self.regs = {}
        # reset values (as understood)
        self.regs[GPIOA] = self.regs[GPIOC] = self.regs[GPIOD] = 0x44444444
        for b in (GPIOA, GPIOC, GPIOD):
            self.regs[b + 0x0C] = 0
        self.regs[RCC + 0x04] = 0x00000020   # HPRE /3 (believed reset value)
        self.adc_value = adc_value
        self.adc_stuck = adc_stuck
        self.adc_conv_pending = 0
        self.adc_eoc = False
        self.adc_conversions = 0
        self.adc_channel = None
        self.channel_seq = []
        self.channel_reads = {}
        self.stk_cnt = 0
        self.stk_cntif = False
        self.iwdg_started = False
        self.iwdg_feeds = []          # tick numbers of feeds
        self.iwdg_log = []
        self.ticks = 0
        self.events = []              # (tick, kind, data)
        self.violations = []
        self.frames = {}              # digit -> last segment mask shown
        self.digit_on_count = [0, 0, 0]
        self.history = []             # (tick, digit, mask)

    # ---- helpers -----------------------------------------------------
    def outdr(self, base):
        return self.regs.get(base + 0x0C, 0)

    def driven_low(self, base):
        """bit mask of pins configured as output (MODE != 00) and driven low"""
        cfg = self.regs.get(base, 0x44444444)
        out_mask = 0
        for i in range(8):
            if (cfg >> (4 * i)) & 3:
                out_mask |= 1 << i
        return out_mask & ~self.outdr(base) & 0xFF

    def digits_on(self):
        on = []
        if self.driven_low(GPIOD) & (1 << 4):
            on.append(0)
        if self.driven_low(GPIOD) & (1 << 5):
            on.append(1)
        if self.driven_low(GPIOA) & (1 << 2):
            on.append(2)
        return on

    def seg_mask(self):
        pc = self.driven_low(GPIOC)
        pa = self.driven_low(GPIOA)
        m = pc & 0x1F
        if pc & 0x40:
            m |= 0x20
        if pc & 0x80:
            m |= 0x40
        if pa & 0x02:
            m |= 0x80
        return m

    def set_outdr(self, base, new):
        self.gpio_update(base + 0x0C, new & 0xFFFF)

    def gpio_update(self, reg, new):
        before_on = self.digits_on()
        before_seg = self.seg_mask()
        self.regs[reg] = new
        after_on = self.digits_on()
        after_seg = self.seg_mask()
        if len(after_on) > 1:
            self.violations.append((self.ticks, "two digits on", after_on))
        if before_seg != after_seg and set(before_on) & set(after_on):
            self.violations.append((self.ticks, "segments changed while digit lit",
                                    before_on, hex(before_seg), hex(after_seg)))
        for d in after_on:
            if d not in before_on:
                self.frames[d] = after_seg
                self.digit_on_count[d] += 1
                self.history.append((self.ticks, d, after_seg))

    # ---- bus ---------------------------------------------------------
    def read(self, addr):
        a = addr & ~3
        if a == ADC1 + 0x00:
            st = 0
            if self.adc_conv_pending:
                self.adc_conv_pending -= 1
                if self.adc_conv_pending == 0 and not self.adc_stuck:
                    self.adc_eoc = True
            if self.adc_eoc:
                st |= 2
            return st
        if a == ADC1 + 0x4C:
            self.adc_eoc = False
            av = self.adc_value
            if self.adc_channel is None:
                return 0                      # read before any conversion
            if callable(av):
                v = av(self.ticks, self.adc_channel)
            else:
                if not isinstance(av, tuple):
                    av = (av, VREF_5V)
                v = {6: av[0], 8: av[1]}.get(self.adc_channel)
                if v is None:
                    raise SimError("conversion of unexpected channel %d" % self.adc_channel)
            self.channel_reads[self.adc_channel] = self.channel_reads.get(self.adc_channel, 0) + 1
            return v & 0x3FF
        if a == RCC + 0x24:
            return self.regs.get(a, 0) | (2 if self.regs.get(a, 0) & 1 else 0)
        if a == RCC + 0x00:
            return self.regs.get(a, 0x83) | 0x2
        if a == STK + 0x04:
            return 1 if self.stk_cntif else 0
        if a == STK + 0x08:
            return self.stk_cnt
        if a == IWDG + 0x0C:
            return 0
        return self.regs.get(a, 0)

    def write(self, addr, val):
        a = addr & ~3
        val &= 0xFFFFFFFF
        if a in (GPIOA + 0x10, GPIOC + 0x10, GPIOD + 0x10):
            base = a - 0x10
            o = self.outdr(base)
            o |= val & 0xFFFF
            o &= ~((val >> 16) & ~val & 0xFFFF)   # set has priority
            self.set_outdr(base, o)
            return
        if a in (GPIOA + 0x14, GPIOC + 0x14, GPIOD + 0x14):
            base = a - 0x14
            self.set_outdr(base, self.outdr(base) & ~(val & 0xFFFF))
            return
        if a in (GPIOA + 0x0C, GPIOC + 0x0C, GPIOD + 0x0C):
            self.set_outdr(a - 0x0C, val)
            return
        if a in (GPIOA, GPIOC, GPIOD):
            self.gpio_update(a, val)
            return
        if a == ADC1 + 0x08:
            if val & (1 << 22):
                if not (val & 1):
                    raise SimError("SWSTART with ADON=0")
                self.adc_conv_pending = 3
                self.adc_channel = self.regs.get(ADC1 + 0x34, 0) & 0x1F
                self.channel_seq.append(self.adc_channel)
                if len(self.channel_seq) > 64:
                    del self.channel_seq[:32]
                self.adc_eoc = False
                self.adc_conversions += 1
            if val & (1 << 2):
                self.events.append((self.ticks, "ADC CAL", val))
            if val & (1 << 3):
                self.events.append((self.ticks, "ADC RSTCAL", val))
            self.regs[a] = val & ~((1 << 22) | (1 << 2) | (1 << 3))
            return
        if a == ADC1 + 0x00:
            if not (val & 2):
                self.adc_eoc = False
            return
        if a == STK + 0x04:
            if not (val & 1):
                self.stk_cntif = False
            return
        if a == STK + 0x08:
            self.stk_cnt = val
            return
        if a == IWDG + 0x00:
            k = val & 0xFFFF
            self.iwdg_log.append(k)
            if k == 0xCCCC:
                self.iwdg_started = True
            if k == 0xAAAA and self.iwdg_started:
                self.iwdg_feeds.append(self.ticks)
            return
        if a == PFIC + 0x100:
            self.regs[a] = self.regs.get(a, 0) | val
            return
        self.regs[a] = val

    def step_timer(self):
        ctlr = self.regs.get(STK, 0)
        if not ctlr & 1:
            return
        cmp_ = self.regs.get(STK + 0x10, 0)
        period = (cmp_ + 1) // self.scale
        self.stk_cnt += 1
        if self.stk_cnt >= period:
            self.stk_cntif = True
            self.ticks += 1
            self.stk_cnt = 0 if ctlr & 8 else self.stk_cnt

    def irq_pending(self):
        return (self.regs.get(STK, 0) & 2) and self.stk_cntif and \
            (self.regs.get(PFIC + 0x100, 0) & (1 << 12))


class CPU:
    def __init__(self, image, periph):
        self.flash = bytearray(FLASH_SIZE)
        self.flash[:len(image)] = image
        self.ram = bytearray(RAM_SIZE)
        self.x = [0] * 16
        self.pc = 0
        self.csr = {0x300: 0, 0x305: 0, 0x341: 0, 0x342: 0}
        self.p = periph
        self.insns = 0
        self.in_isr = False
        self.isr_count = 0

    # memory
    def _region(self, addr):
        if addr < FLASH_SIZE:
            return self.flash, addr
        if 0x08000000 <= addr < 0x08000000 + FLASH_SIZE:
            return self.flash, addr - 0x08000000
        if RAM_BASE <= addr < RAM_BASE + RAM_SIZE:
            return self.ram, addr - RAM_BASE
        return None, None

    def load(self, addr, size, signed=False):
        addr &= 0xFFFFFFFF
        if addr % size:
            raise SimError("misaligned load %08x" % addr)
        mem, off = self._region(addr)
        if mem is not None:
            v = int.from_bytes(mem[off:off + size], "little")
        elif addr >= 0x40000000:
            v = self.p.read(addr) >> (8 * (addr & 3))
            v &= (1 << (8 * size)) - 1
        else:
            raise SimError("load from unmapped %08x at pc %08x" % (addr, self.pc))
        return sext(v, 8 * size) & 0xFFFFFFFF if signed else v

    def store(self, addr, size, val):
        addr &= 0xFFFFFFFF
        if addr % size:
            raise SimError("misaligned store %08x" % addr)
        val &= (1 << (8 * size)) - 1
        if RAM_BASE <= addr < RAM_BASE + RAM_SIZE:
            off = addr - RAM_BASE
            self.ram[off:off + size] = val.to_bytes(size, "little")
        elif addr >= 0x40000000:
            if size != 4:
                raise SimError("non-word MMIO store %08x" % addr)
            self.p.write(addr, val)
        else:
            raise SimError("store to %08x at pc %08x" % (addr, self.pc))

    def rr(self, i):
        if i > 15:
            raise SimError("RV32E register x%d used at pc %08x" % (i, self.pc))
        return self.x[i]

    def wr(self, i, v):
        if i > 15:
            raise SimError("RV32E register x%d used at pc %08x" % (i, self.pc))
        if i:
            self.x[i] = v & 0xFFFFFFFF

    def take_irq(self):
        ms = self.csr[0x300]
        if not (ms & 8):
            return False
        if not self.p.irq_pending():
            return False
        mtvec = self.csr[0x305]
        if mtvec & 3 != 3:
            raise SimError("mtvec mode %d unexpected" % (mtvec & 3))
        self.csr[0x341] = self.pc
        self.csr[0x342] = 0x8000000C
        ms = (ms & ~0x88) | 0x80 | (3 << 11)   # MPIE=MIE(1), MIE=0, MPP=M
        self.csr[0x300] = ms
        self.pc = self.load((mtvec & ~3) + 4 * 12, 4)
        self.isr_count += 1
        self.in_isr = True
        return True

    def csr_op(self, f3, rd, rs1, csrno, inst):
        old = self.csr.get(csrno)
        if old is None:
            raise SimError("unknown CSR %03x at %08x" % (csrno, self.pc))
        src = rs1 if f3 >= 5 else self.rr(rs1)
        op = f3 & 3
        if op == 1:
            new = src
        elif op == 2:
            new = old | src
        else:
            new = old & ~src
        if not (op != 1 and rs1 == 0):
            self.csr[csrno] = new & 0xFFFFFFFF
        self.wr(rd, old)

    def step(self):
        p = self.p
        self.take_irq()
        pc = self.pc
        lo = self.load(pc, 2)
        x = self.x
        if lo & 3 != 3:
            self.exec_c(lo)
        else:
            inst = lo | (self.load(pc + 2, 2) << 16)
            self.exec_32(inst)
        self.insns += 1
        p.step_timer()
        x[0] = 0

    # ---------------- 32-bit ----------------
    def exec_32(self, inst):
        op = inst & 0x7F
        rd = (inst >> 7) & 0x1F
        f3 = (inst >> 12) & 7
        rs1 = (inst >> 15) & 0x1F
        rs2 = (inst >> 20) & 0x1F
        f7 = inst >> 25
        pc = self.pc
        npc = pc + 4
        if op == 0x37:
            self.wr(rd, inst & 0xFFFFF000)
        elif op == 0x17:
            self.wr(rd, pc + (inst & 0xFFFFF000))
        elif op == 0x6F:
            imm = ((inst >> 31) << 20) | (((inst >> 12) & 0xFF) << 12) | \
                  (((inst >> 20) & 1) << 11) | (((inst >> 21) & 0x3FF) << 1)
            self.wr(rd, npc)
            npc = pc + sext(imm, 21)
        elif op == 0x67:
            t = (self.rr(rs1) + sext(inst >> 20, 12)) & ~1
            self.wr(rd, npc)
            npc = t
        elif op == 0x63:
            imm = ((inst >> 31) << 12) | (((inst >> 7) & 1) << 11) | \
                  (((inst >> 25) & 0x3F) << 5) | (((inst >> 8) & 0xF) << 1)
            a, b = self.rr(rs1), self.rr(rs2)
            sa, sb = sext(a, 32), sext(b, 32)
            take = {0: a == b, 1: a != b, 4: sa < sb, 5: sa >= sb,
                    6: a < b, 7: a >= b}.get(f3)
            if take is None:
                raise SimError("bad branch")
            if take:
                npc = pc + sext(imm, 13)
        elif op == 0x03:
            addr = self.rr(rs1) + sext(inst >> 20, 12)
            size, sg = {0: (1, True), 1: (2, True), 2: (4, False),
                        4: (1, False), 5: (2, False)}[f3]
            self.wr(rd, self.load(addr, size, sg))
        elif op == 0x23:
            imm = ((inst >> 25) << 5) | ((inst >> 7) & 0x1F)
            addr = self.rr(rs1) + sext(imm, 12)
            self.store(addr, {0: 1, 1: 2, 2: 4}[f3], self.rr(rs2))
        elif op == 0x13:
            a = self.rr(rs1)
            imm = sext(inst >> 20, 12) & 0xFFFFFFFF
            sh = rs2
            if f3 == 0:
                r = a + imm
            elif f3 == 2:
                r = int(sext(a, 32) < sext(imm, 32))
            elif f3 == 3:
                r = int(a < imm)
            elif f3 == 4:
                r = a ^ imm
            elif f3 == 6:
                r = a | imm
            elif f3 == 7:
                r = a & imm
            elif f3 == 1:
                r = a << sh
            else:
                r = (sext(a, 32) >> sh) if f7 & 0x20 else (a >> sh)
            self.wr(rd, r)
        elif op == 0x33:
            if f7 == 1:
                raise SimError("M-extension instruction at %08x" % pc)
            a, b = self.rr(rs1), self.rr(rs2)
            if f3 == 0:
                r = a - b if f7 & 0x20 else a + b
            elif f3 == 1:
                r = a << (b & 31)
            elif f3 == 2:
                r = int(sext(a, 32) < sext(b, 32))
            elif f3 == 3:
                r = int(a < b)
            elif f3 == 4:
                r = a ^ b
            elif f3 == 5:
                r = (sext(a, 32) >> (b & 31)) if f7 & 0x20 else (a >> (b & 31))
            elif f3 == 6:
                r = a | b
            else:
                r = a & b
            self.wr(rd, r)
        elif op == 0x0F:
            pass
        elif op == 0x73:
            if f3 == 0:
                if inst == 0x30200073:
                    ms = self.csr[0x300]
                    mie = (ms >> 7) & 1
                    self.csr[0x300] = (ms & ~0x8) | (mie << 3) | 0x80
                    npc = self.csr[0x341]
                    self.in_isr = False
                elif inst == 0x10500073:
                    pass
                else:
                    raise SimError("ecall/ebreak at %08x" % pc)
            else:
                self.csr_op(f3, rd, rs1, inst >> 20, inst)
        else:
            raise SimError("illegal instruction %08x at %08x" % (inst, pc))
        self.pc = npc & 0xFFFFFFFF

    # ---------------- compressed ----------------
    def exec_c(self, c):
        pc = self.pc
        npc = pc + 2
        q = c & 3
        f3 = c >> 13
        b = lambda hi, lo_: (c >> lo_) & ((1 << (hi - lo_ + 1)) - 1)
        rdp = b(4, 2) + 8
        rs1p = b(9, 7) + 8
        if c == 0:
            raise SimError("illegal zero instruction at %08x" % pc)
        if q == 0:
            if f3 == 0:
                imm = (b(12, 11) << 4) | (b(10, 7) << 6) | (b(6, 6) << 2) | (b(5, 5) << 3)
                self.wr(rdp, self.rr(2) + imm)
            elif f3 == 2:
                imm = (b(12, 10) << 3) | (b(6, 6) << 2) | (b(5, 5) << 6)
                self.wr(rdp, self.load(self.rr(rs1p) + imm, 4))
            elif f3 == 6:
                imm = (b(12, 10) << 3) | (b(6, 6) << 2) | (b(5, 5) << 6)
                self.store(self.rr(rs1p) + imm, 4, self.rr(rdp))
            else:
                raise SimError("bad C0 %04x" % c)
        elif q == 1:
            rd = b(11, 7)
            imm6 = sext((b(12, 12) << 5) | b(6, 2), 6)
            if f3 == 0:
                self.wr(rd, self.rr(rd) + imm6)
            elif f3 in (1, 5):
                imm = (b(12, 12) << 11) | (b(11, 11) << 4) | (b(10, 9) << 8) | \
                      (b(8, 8) << 10) | (b(7, 7) << 6) | (b(6, 6) << 7) | \
                      (b(5, 3) << 1) | (b(2, 2) << 5)
                if f3 == 1:
                    self.wr(1, npc)
                npc = pc + sext(imm, 12)
            elif f3 == 2:
                self.wr(rd, imm6)
            elif f3 == 3:
                if rd == 2:
                    imm = (b(12, 12) << 9) | (b(6, 6) << 4) | (b(5, 5) << 6) | \
                          (b(4, 3) << 7) | (b(2, 2) << 5)
                    self.wr(2, self.rr(2) + sext(imm, 10))
                else:
                    self.wr(rd, (imm6 << 12) & 0xFFFFFFFF)
            elif f3 == 4:
                f2 = b(11, 10)
                a = self.rr(rs1p)
                if f2 == 0:
                    self.wr(rs1p, a >> b(6, 2))
                elif f2 == 1:
                    self.wr(rs1p, sext(a, 32) >> b(6, 2))
                elif f2 == 2:
                    self.wr(rs1p, a & (imm6 & 0xFFFFFFFF))
                else:
                    if b(12, 12):
                        raise SimError("bad C1 %04x" % c)
                    bb = self.rr(rdp)
                    r = {0: a - bb, 1: a ^ bb, 2: a | bb, 3: a & bb}[b(6, 5)]
                    self.wr(rs1p, r)
            else:
                off = (b(12, 12) << 8) | (b(11, 10) << 3) | (b(6, 5) << 6) | \
                      (b(4, 3) << 1) | (b(2, 2) << 5)
                v = self.rr(rs1p)
                if (f3 == 6 and v == 0) or (f3 == 7 and v != 0):
                    npc = pc + sext(off, 9)
        else:
            rd = b(11, 7)
            rs2 = b(6, 2)
            if f3 == 0:
                self.wr(rd, self.rr(rd) << rs2)
            elif f3 == 2:
                imm = (b(12, 12) << 5) | (b(6, 4) << 2) | (b(3, 2) << 6)
                self.wr(rd, self.load(self.rr(2) + imm, 4))
            elif f3 == 4:
                if not b(12, 12):
                    if rs2 == 0:
                        npc = self.rr(rd) & ~1
                    else:
                        self.wr(rd, self.rr(rs2))
                else:
                    if rd == 0 and rs2 == 0:
                        raise SimError("ebreak at %08x" % pc)
                    elif rs2 == 0:
                        t = self.rr(rd) & ~1
                        self.wr(1, npc)
                        npc = t
                    else:
                        self.wr(rd, self.rr(rd) + self.rr(rs2))
            elif f3 == 6:
                imm = (b(12, 9) << 2) | (b(8, 7) << 6)
                self.store(self.rr(2) + imm, 4, self.rr(rs2))
            else:
                raise SimError("bad C2 %04x" % c)
        self.pc = npc & 0xFFFFFFFF


GLYPH = {0x3F: "0", 0x06: "1", 0x5B: "2", 0x4F: "3", 0x66: "4", 0x6D: "5",
         0x7D: "6", 0x07: "7", 0x7F: "8", 0x6F: "9", 0x00: " ", 0x38: "L",
         0x76: "H", 0x40: "-"}


def text_of(frames):
    s = ""
    for d in range(3):
        m = frames.get(d, 0)
        ch = GLYPH.get(m & 0x7F, "?")
        if d == 1 and s.startswith(("L", "H")):
            ch = {"0": "O", "1": "I"}.get(ch, ch)
        s += ch + ("." if m & 0x80 else "")
    return s


def run(image, adc_value, ticks, adc_stuck=False, snapshot_at=None, scale=SCALE):
    p = Periph(adc_value, adc_stuck, scale)
    cpu = CPU(image, p)
    snaps = {}
    snapshot_at = sorted(snapshot_at or [])
    max_insns = ticks * (48000 // scale) * 3
    while p.ticks < ticks:
        cpu.step()
        if snapshot_at and p.ticks >= snapshot_at[0] and not cpu.in_isr:
            snaps[snapshot_at.pop(0)] = text_of(p.frames)
        if cpu.insns > max_insns:
            raise SimError("too many instructions (stuck?)")
    return cpu, p, snaps


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "MJ_DS1_voltmeter.bin"
    image = open(path, "rb").read()
    fails = 0

    def check(cond, msg):
        nonlocal fails
        print(("  ok   " if cond else "  FAIL ") + msg)
        if not cond:
            fails += 1

    # First display update: lamp test 250 ticks + 8 readings x 16 ticks.
    FIRST = 250 + 8 * 16 + 4

    # --- scenario 1: 451 counts, check init, lamp test, steady display ---
    print("scenario: sense 451 / vref 246 counts (12.0 V, VDD 5.0 V)")
    cpu, p, snaps = run(image, 451, 600, snapshot_at=[100, 240, 300, FIRST + 5, 599])
    r = p.regs
    check(r.get(FLASHR, 0) & 3 == 1, "FLASH_ACTLR latency = 1")
    check((r.get(RCC + 4, 0) >> 4) & 0xF == 0, "HPRE = /1")
    check((r.get(RCC + 4, 0) >> 11) & 0x1F == 0, "ADCPRE = 0 (HCLK/2)")
    check(r.get(RCC + 4, 0) & 3 == 0, "SW = HSI")
    check(r.get(RCC + 0x18, 0) & 0x234 == 0x234, "APB2 clocks: IOPA/C/D + ADC1")
    check(r.get(GPIOC) == 0x22822222, "GPIOC CFGLR = %08x" % r.get(GPIOC))
    check(r.get(GPIOD) == 0x80228848, "GPIOD CFGLR = %08x (PD1 kept 0x4)" % r.get(GPIOD))
    check(r.get(GPIOA) == 0x44444224, "GPIOA CFGLR = %08x" % r.get(GPIOA))
    check(p.outdr(GPIOC) & 0x20, "PC5 pull-up selected")
    check(p.outdr(GPIOD) & 0x8D == 0x8D, "PD0/2/3/7 pull-up selected")
    check(r.get(ADC1 + 0x10) == (7 << 18) | (7 << 24),
          "SAMPTR2 = %08x: ch6 and ch8 = 241 cycles" % r.get(ADC1 + 0x10, 0))
    check(r.get(ADC1 + 0x2C) == 0, "RSQR1 L = 0 (1 conversion)")
    check(r.get(ADC1 + 0x08) & 0x9E0001 == 0x9E0001,
          "CTLR2 = %08x: ADON, EXTSEL=111, EXTTRIG, TSVREFE(bit 23)" % r.get(ADC1 + 0x08, 0))
    kinds = [e[1] for e in p.events]
    check(kinds[:2] == ["ADC RSTCAL", "ADC CAL"], "ADC calibration RSTCAL then CAL")
    seq = p.channel_seq[-20:]
    check(all(seq[i] == (6 if i % 2 == 0 else 8) for i in range(len(seq))) or
          all(seq[i] == (8 if i % 2 == 0 else 6) for i in range(len(seq))),
          "conversions alternate ch6/ch8: ...%s" % seq[-8:])
    check(p.channel_reads.get(6, 0) >= 599 and p.channel_reads.get(8, 0) >= 599,
          "one ch6 + one ch8 conversion per tick (%s)" % p.channel_reads)
    check(r.get(STK + 0x10) == 47999, "STK_CMP = 47999 (2 ms at 24 MHz)")
    check(r.get(STK) == 0xF, "STK_CTLR = STE|STIE|STCLK|STRE")
    check(r.get(PFIC + 0x100, 0) & (1 << 12), "PFIC IENR1 bit 12 (SysTick)")
    check(cpu.csr[0x305] == 3, "mtvec = 0x00000003")
    check(snaps[100] == "8.8.8.", "lamp test at 0.2 s shows '%s'" % snaps[100])
    check(snaps[240] == "8.8.8.", "lamp test at 0.48 s shows '%s'" % snaps[240])
    check(snaps[300].strip(" .") == "", "blank while first 8 readings are filtered: '%s'" % snaps[300])
    check(snaps[FIRST + 5] == "12.0", "first update (~0.77 s) shows '%s'" % snaps[FIRST + 5])
    check(snaps[599] == "12.0", "at 1.2 s shows '%s'" % snaps[599])
    check(not p.violations, "no ghosting/overlap violations (%d)" % len(p.violations))
    for v in p.violations[:5]:
        print("     ", v)
    counts = p.digit_on_count
    check(max(counts) - min(counts) <= 1 and sum(counts) >= 595,
          "each tick lights next digit in turn: %s" % counts)
    dseq = [d for _, d, _ in p.history[-30:]]
    check(all(dseq[i + 1] == (dseq[i] + 1) % 3 for i in range(len(dseq) - 1)),
          "digit order DIG1->DIG2->DIG3")
    check(0x5555 in p.iwdg_log, "IWDG unlocked")
    check(p.iwdg_started, "IWDG started")
    feeds = p.iwdg_feeds
    gaps = [b - a for a, b in zip(feeds, feeds[1:])]
    check(feeds and max(gaps) <= 2, "IWDG fed every tick (max gap %s ticks)" % (max(gaps) if gaps else None))
    check(cpu.isr_count >= 599, "SysTick ISR count %d" % cpu.isr_count)

    # --- scenario 2: fixed points at VDD 5.0 V ---
    for counts, exp in ((376, "10.0"), (564, "15.0"), (368, " 9.8"),
                        (100, "LO "), (1023, "HI ")):
        cpu, p, snaps = run(image, counts, FIRST + 10, snapshot_at=[FIRST + 9])
        got = snaps[FIRST + 9]
        check(got == exp and not p.violations,
              "%4d counts -> '%s' (expected '%s'), no ghosting" % (counts, got, exp))

    # --- scenario 3: battery low, VDD collapses (78L05 dropout) ---
    print("scenario: VDD = min(5, Vb - 2.1) >= 2.7 V, ratiometric to VREFINT")
    for vb, exp in ((12.0, "12.0"), (8.0, " 8.0"), (6.0, " 6.0"), (5.2, " 5.2"),
                    (4.9, "LO ")):
        val, vdd = battery(vb)
        cpu, p, snaps = run(image, val, FIRST + 10, snapshot_at=[FIRST + 9])
        got = snaps[FIRST + 9]
        old = val[0] * 5.0 * 122.5 / (22.5 * 1024)
        check(got == exp, "Vb %.1f V (VDD %.2f, sense %d, vref %d) -> '%s' (expected '%s'; "
              "old VDD-referenced firmware: %.1f V)" % (vb, vdd, val[0], val[1], got, exp, old))

    # --- scenario 4: VREFINT channel reads 0 -> '---', feeding stops ---
    print("scenario: VREFINT reads 0 (enable bit wrong / channel dead)")
    cpu, p, snaps = run(image, (451, 0), FIRST + 200, snapshot_at=[FIRST + 9])
    last_feed = p.iwdg_feeds[-1] if p.iwdg_feeds else None
    check(snaps[FIRST + 9] == "---", "display shows '%s'" % snaps[FIRST + 9])
    check(last_feed is not None and last_feed < 250 + 130,
          "IWDG feeding stops (last feed tick %s) -> reset" % last_feed)

    # --- scenario 5: step 451 -> 564 counts; IIR + 256 ms update rate ---
    STEP = 600
    print("scenario: step 451 -> 564 counts at tick %d" % STEP)
    def stepped(t, ch):
        if ch == 8:
            return VREF_5V
        return 451 if t < STEP else 564
    cpu, p, snaps = run(image, stepped, 1900,
                        snapshot_at=[STEP - 1, STEP + 20, STEP + 150, STEP + 400, STEP + 700, 1899])
    print("     display over time:", snaps)
    true_v = 564 / VREF_5V * 1.20 * 122.5 / 22.5
    check(snaps[STEP - 1] == "12.0" and snaps[1899] in ("14.9", "15.0"),
          "settles to '%s' for a true %.3f V (approached from below, hysteresis "
          "may hold up to 0.09 V low)" % (snaps[1899], true_v))
    changes = []
    last = [m for t, d, m in p.history if t <= STEP and d == 2][-1]
    for t, d, m in p.history:
        if t > STEP and d == 2 and m != last:
            changes.append(t)
            last = m
    upd_gaps = [b - a for a, b in zip(changes, changes[1:])]
    check(all(g >= 120 for g in upd_gaps),
          "DIG3 changes no faster than every 128 ticks (~4 Hz updates): gaps %s" % upd_gaps)

    # --- scenario 6: +-1 count noise on both channels -> no flicker ---
    print("scenario: 451 / 246 counts, independent +-1 count noise on both channels")
    import random
    rnd = random.Random(1)
    cpu, p, snaps = run(image, lambda t, ch: (451 if ch == 6 else VREF_5V) + rnd.choice((-1, 0, 1)),
                        1300, snapshot_at=[FIRST + 5])
    vals = set(text_of({0: a, 1: b, 2: c}) for a, b, c in
               zip([m for t, d, m in p.history if t > FIRST + 5 and d == 0],
                   [m for t, d, m in p.history if t > FIRST + 5 and d == 1],
                   [m for t, d, m in p.history if t > FIRST + 5 and d == 2]))
    check(vals == {"12.0"}, "only '12.0' shown under noise: %s" % sorted(vals))

    # --- scenario 7: ADC never completes -> watchdog feeding stops ---
    print("scenario: ADC stuck (EOC never set)")
    # scale 8: the ISR's EOC timeout loop (~2000 insns) must fit in a tick
    cpu, p, snaps = run(image, 451, 700, adc_stuck=True, scale=8)
    last_feed = p.iwdg_feeds[-1] if p.iwdg_feeds else None
    check(p.iwdg_started and last_feed is not None and last_feed < 400,
          "IWDG feeding stops (last feed at tick %s, started ~250)" % last_feed)
    check(cpu.isr_count >= 699, "ISR keeps running with ADC timeouts (display mux alive)")

    print("RESULT: %s (%d failures)" % ("PASS" if not fails else "FAIL", fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
