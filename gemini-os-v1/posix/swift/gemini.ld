ENTRY(_start)
PHDRS {
  code PT_LOAD FLAGS(5);
  data PT_LOAD FLAGS(6);
}
SECTIONS {
  . = 0x08040000;
  .text : { *(.text .text.*) } :code
  .rodata : { *(.rodata .rodata.*) *(.swift*) } :code
  . = ALIGN(4096);
  .data : { *(.data .data.*) *(.got .got.*) } :data
  .bss : { *(.bss .bss.*) *(COMMON) } :data
  /DISCARD/ : { *(.eh_frame*) *(.note*) *(.comment) *(.llvm*) *(.linker-options) }
}
