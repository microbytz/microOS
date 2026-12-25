ENTRY(kernel_main)
SECTIONS
{
    . = 0x200000;
    
    .text : AT(0x200000) {
        *(.text.kernel_main)
        *(.text*)
        /* Large embedded snapshots go last in the loadable section. */
        *(.rdata*)
        *(.data*)
        *(.rodata*)
    }

    .bss : { 
        _bss_start = .;
        __bss_start = .;
        *(.bss*) 
        *(COMMON)
        _bss_end = .;
        __bss_end = .;
    }
    
    /DISCARD/ : {
        *(.eh_frame)
        *(.note*)
        *(.comment)
    }

    . = ALIGN(4096);
    _kernel_end = .;
    kernel_end = .;
}