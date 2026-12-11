/* Flat linker script for the tiny one-shot XO-safe mmap bootstrap stub. */
SECTIONS
{
    . = 0x0;
    .cave 0x0 : {
        KEEP(*(.cave.entry))
        *(.text*)
    }
    /DISCARD/ : {
        *(.rodata*)
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.bss*)
        *(.data*)
        *(.dynamic*)
        *(.dynsym*)
        *(.dynstr*)
        *(.hash*)
        *(.gnu.hash*)
        *(.rela*)
        *(.got*)
        *(.plt*)
    }
}
