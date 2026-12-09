/* The kernel is loaded at 0x7E00 by the boot sector. .entry (entry.S)
   comes first: its real-mode code and data must stay below 64 KB.
   Everything, .bss included, must end below 0x80000; build.sh checks. */
OUTPUT_FORMAT(elf32-i386)
ENTRY(_start)
SECTIONS
{
    . = 0x7E00;
    .text   : { *(.entry) *(.text*) }
    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }
    __image_end = .;
    .bss    : { __bss_start = .; *(.bss*) *(COMMON) __bss_end = .; }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
