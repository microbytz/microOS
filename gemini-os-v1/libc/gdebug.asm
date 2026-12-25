; ELF32 cdecl bridge for TCC programs.
bits 32
section .text
global gemini_debug_point
gemini_debug_point:
    push ebx
    push esi
    push edi
    mov eax, 86
    xor ebx, ebx
    mov ecx, [esp+16]
    mov edx, [esp+20]
    mov esi, [esp+24]
    mov edi, [esp+28]
    int 0x80
    pop edi
    pop esi
    pop ebx
    ret
