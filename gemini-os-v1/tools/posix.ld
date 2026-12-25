/* Linker script for Gemini OS POSIX apps (PE layout, objcopy→ELF32).
   Collects C++ global constructors into a bounded range that crt0 runs
   before main(), and merges all .eh_frame$<func> fragments between the
   eh_frame_start/end markers the unwinder scans. */
OUTPUT_FORMAT(pe-i386)
ENTRY(_start)

SECTIONS
{
  . = 0x08040000;

  .text : {
    *(.text*)
  /* libc.c walks __CTOR_LIST__ from index 1 until a NULL — index 0 is the
     count sentinel. GCC may emit .init_array instead of .ctors; both are
     function-pointer arrays, so merge them into the same list. */
    . = ALIGN(4);
    ___CTOR_LIST__ = .;
    LONG(-1)
    KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
    KEEP(*(.init_array))
    KEEP(*(SORT_BY_INIT_PRIORITY(.ctors.*)))
    KEEP(*(.ctors))
    LONG(0)
  }
  .rdata : { *(.rdata*) *(.rodata*) }
  /* ehbegin.o/ehend.o are first/last in the link line so their labels
     bracket everything collected here. */
  .eh_frame : { *(.eh_frame*) }
  .data  : { *(.data*) }
  .bss   : { *(.bss*) *(COMMON) }
  /DISCARD/ : { *(.rdata$zzz) *(.pdata*) *(.xdata*) }
}
