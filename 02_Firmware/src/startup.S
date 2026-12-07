/*
 * startup.S - CH32V003 (QingKe V2A, RV32EC) reset and vector table.
 *
 * The vector table lives at flash address 0x0 (section .init). Slot 0 holds
 * the reset jump (the core starts executing at 0x0); the remaining slots
 * hold absolute handler addresses, used with mtvec = base | 0b11
 * (vectored mode, absolute-address entries).
 *
 * Slot numbers (CH32V003 RM, interrupt vector table):
 *   0 reset  2 NMI  3 HardFault  12 SysTick  14 SW
 *   16 WWDG 17 PVD 18 FLASH 19 RCC 20 EXTI7_0 21 AWU
 *   22..28 DMA1_CH1..7  29 ADC1  30 I2C1_EV 31 I2C1_ER
 *   32 USART1 33 SPI1 34 TIM1_BRK 35 TIM1_UP 36 TIM1_TRG_COM 37 TIM1_CC
 *   38 TIM2
 */
    .section .init, "ax", @progbits
    .globl  _start
    .type   _start, @function
    .option push
    .option norvc           /* every slot exactly 4 bytes */
    .align  2
_start:
    j       reset_handler               /*  0: reset (instruction) */
    .word   0                           /*  1 */
    .word   Default_Handler             /*  2: NMI */
    .word   Default_Handler             /*  3: HardFault */
    .word   0                           /*  4 */
    .word   0                           /*  5 */
    .word   0                           /*  6 */
    .word   0                           /*  7 */
    .word   0                           /*  8 */
    .word   0                           /*  9 */
    .word   0                           /* 10 */
    .word   0                           /* 11 */
    .word   SysTick_Handler             /* 12: SysTick */
    .word   0                           /* 13 */
    .word   Default_Handler             /* 14: SW */
    .word   0                           /* 15 */
    .rept   23                          /* 16..38: peripherals (unused) */
    .word   Default_Handler
    .endr
    .option pop
    .size   _start, . - _start

    .section .text.reset_handler, "ax", @progbits
    .globl  reset_handler
    .type   reset_handler, @function
    .align  2
reset_handler:
    .option push
    .option norelax
    la      gp, __global_pointer$
    .option pop
    la      sp, _eusrstack

    /* copy .data from flash to RAM */
    la      a0, _sidata
    la      a1, _sdata
    la      a2, _edata
1:  bgeu    a1, a2, 2f
    lw      t0, 0(a0)
    sw      t0, 0(a1)
    addi    a0, a0, 4
    addi    a1, a1, 4
    j       1b
2:
    /* clear .bss */
    la      a1, _sbss
    la      a2, _ebss
3:  bgeu    a1, a2, 4f
    sw      zero, 0(a1)
    addi    a1, a1, 4
    j       3b
4:
    /* vector table base = _start (0x0), vectored + absolute addresses */
    la      t0, _start
    ori     t0, t0, 3
    csrw    mtvec, t0

    /* stay in machine mode, interrupts still globally off (MIE = 0);
     * main() enables them once SysTick is configured */
    call    main
5:  j       5b
    .size   reset_handler, . - reset_handler

    /* Unexpected interrupt/exception: spin. Once the IWDG is running this
     * ends in a watchdog reset. */
    .section .text.Default_Handler, "ax", @progbits
    .weak   Default_Handler
    .type   Default_Handler, @function
    .align  2
Default_Handler:
    j       Default_Handler
    .size   Default_Handler, . - Default_Handler
