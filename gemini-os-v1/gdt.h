#ifndef GDT_H
#define GDT_H

// GDT Segment Selectors
// These must match the values defined in gdt.asm
#define CODE_SEG       0x08  // Kernel Code Segment
#define DATA_SEG       0x10  // Kernel Data Segment
#define CODE_USER_SEG  0x18  // User Code Segment (Ring 3)
#define DATA_USER_SEG  0x20  // User Data Segment (Ring 3)

#endif
