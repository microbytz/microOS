[bits 32]
section .text

extern _isr_handler
extern _irq_handler
extern _syscall_dispatcher

; Unified interrupt frame for both ring-0 and ring-3 entries:
;   [edi][esi][ebp][esp][ebx][edx][ecx][eax][int][err][eip][cs][eflags]([useresp][ss])
; For ring-3 entries the CPU pushes ss/esp above eflags, which land exactly on
; registers_t's useresp/ss fields. For ring-0 entries those fields are absent.
;
; Handlers return in EAX the stack pointer to resume on (normally the frame
; pointer they were passed). process_switch returns a different process's
; saved frame pointer, so `mov esp, eax` performs the real stack switch before
; popa/iret. A frame ending in cs|3 makes iret pop useresp/ss as well.

%macro ISR_NOERRCODE 1
global _isr%1
_isr%1:
    push 0
    push %1
    pusha
    push esp
    call _isr_handler
    mov esp, eax
    popa
    add esp, 8
    iret
%endmacro

%macro ISR_ERRCODE 1
global _isr%1
_isr%1:
    push %1
    pusha
    push esp
    call _isr_handler
    mov esp, eax
    popa
    add esp, 8    ; skip int_no AND the CPU-pushed error code
    iret
%endmacro

%macro IRQ 2
global _irq%1
_irq%1:
    push 0
    push %2
    pusha
    push esp
    call _irq_handler
    mov esp, eax
    popa
    add esp, 8
    iret
%endmacro

ISR_NOERRCODE 0
ISR_NOERRCODE 1
ISR_NOERRCODE 2
ISR_NOERRCODE 3
ISR_NOERRCODE 4
ISR_NOERRCODE 5
ISR_NOERRCODE 6
ISR_NOERRCODE 7
ISR_ERRCODE   8
ISR_NOERRCODE 9
ISR_ERRCODE   10
ISR_ERRCODE   11
ISR_ERRCODE   12
ISR_ERRCODE   13
ISR_ERRCODE   14
ISR_NOERRCODE 15
ISR_NOERRCODE 16
ISR_ERRCODE   17
ISR_NOERRCODE 18
ISR_NOERRCODE 19
ISR_NOERRCODE 20
ISR_NOERRCODE 21
ISR_NOERRCODE 22
ISR_NOERRCODE 23
ISR_NOERRCODE 24
ISR_NOERRCODE 25
ISR_NOERRCODE 26
ISR_NOERRCODE 27
ISR_NOERRCODE 28
ISR_NOERRCODE 29
ISR_ERRCODE   30
ISR_NOERRCODE 31

IRQ 0, 32
IRQ 1, 33
IRQ 2, 34
IRQ 3, 35
IRQ 4, 36
IRQ 5, 37
IRQ 6, 38
IRQ 7, 39
IRQ 8, 40
IRQ 9, 41
IRQ 10, 42
IRQ 11, 43
IRQ 12, 44
IRQ 13, 45
IRQ 14, 46
IRQ 15, 47

global _isr128
_isr128:
    push 0
    push 128
    pusha
    push esp
    call _syscall_dispatcher
    mov esp, eax
    popa
    add esp, 8
    iret

global _isr_default
_isr_default:
    ; Unexpected vector (no dedicated stub): mark it on COM1, acknowledge both
    ; PICs so a stray IRQ line doesn't stay blocked, and return on the bare CPU
    ; frame (eip/cs/eflags [+ useresp/ss for ring-3 sources]). The previous
    ; cli;hlt froze the machine silently on any unexpected vector.
    push ax
    push dx
    mov dx, 0x3F8
    mov al, '!'
    out dx, al
    mov al, 'V'
    out dx, al
    mov al, 0x20
    out 0xA0, al
    out 0x20, al
    pop dx
    pop ax
    iret
