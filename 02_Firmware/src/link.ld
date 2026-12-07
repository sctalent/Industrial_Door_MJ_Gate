/* link.ld - CH32V003F/A/J: 16 KB flash at 0x0 (alias of 0x08000000),
 * 2 KB SRAM at 0x20000000. */
OUTPUT_ARCH("riscv")
ENTRY(_start)

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x00000000, LENGTH = 16K
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 2K
}

__stack_size = 512;

SECTIONS
{
    .init :
    {
        KEEP(*(.init))
    } > FLASH

    .text : ALIGN(4)
    {
        *(.text.reset_handler)
        *(.text .text.*)
        *(.rodata .rodata.*)
        *(.srodata .srodata.*)
        . = ALIGN(4);
    } > FLASH

    .data : ALIGN(4)
    {
        _sdata = .;
        *(.data .data.*)
        *(.sdata .sdata.*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH
    _sidata = LOADADDR(.data);

    .bss (NOLOAD) : ALIGN(4)
    {
        _sbss = .;
        *(.sbss .sbss.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    /* gp covers 0x20000000..0x20000FFF, i.e. all of SRAM */
    __global_pointer$ = ORIGIN(RAM) + 0x800;
    _eusrstack = ORIGIN(RAM) + LENGTH(RAM);

    ASSERT(_ebss + __stack_size <= _eusrstack, "RAM overflow: .data+.bss+stack > 2K")
    ASSERT(LOADADDR(.data) + SIZEOF(.data) <= ORIGIN(FLASH) + LENGTH(FLASH), "flash overflow")

    /DISCARD/ :
    {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame .eh_frame_hdr)
    }
}
