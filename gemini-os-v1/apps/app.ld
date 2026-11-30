/* Gemini OS app linker script — flat image at USER_BASE_ADDR (0x08000000).
   Sections are laid out contiguously; objcopy -O binary produces the flat
   image that the kernel loads. */
OUTPUT_FORMAT(pe-i386)
ENTRY(_start)
SECTIONS {
  . = 0x08000000;
  .text   : { *(.text) *(.text.*) }
  .rodata : { *(.rodata) *(.rodata.*) *(.rdata) *(.rdata.*) }
  .data   : { *(.data) *(.data.*) }
  .bss    : { *(.bss) *(.bss.*) *(COMMON) }
  /DISCARD/ : { *(.eh_frame*) *(.edata*) *(.idata*) *(.reloc*) *(.debug*) }
}
