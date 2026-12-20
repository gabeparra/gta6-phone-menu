/* Flat linker script for Execute-Only (XO-safe) GTA VI Phone Menu cave stub.
 * Offset 0x00..0x0F holds the 16-byte external-only CaveBlobHeader (magic, ver, shared_addr).
 * PadReadStateHook starts at 0x10 so GOT_scePadReadState points to cave_addr + 0x10.
 */
SECTIONS
{
    . = 0x0;
    .cave.hdr 0x0 : {
        KEEP(*(.cave.hdr))
    }
    . = 0x10;
    .cave 0x10 : {
        KEEP(*(.cave.entry))
        KEEP(*(.cave.ui))
        KEEP(*(.cave.script))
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
