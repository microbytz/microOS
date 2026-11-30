; THRTEST — winebox CreateThread + sync-object stress test.
; Phase A x2: N threads x ITERS InterlockedIncrements on a shared counter,
; joined with real WaitForSingleObject(INFINITE). Phase-2 stacks come
; from winebox's freelist.
; Phase M: N threads x MITERS iterations of a deliberately RACY
; counter2++ (load/inc/store — loses updates without a real mutex),
; guarded by CreateMutex/WaitForSingleObject/ReleaseMutex.
; Prints "THR: PASS ..." or "THR: FAIL ...".
BITS 32
org 0x401000

%define IAT(i)  [0x41414100 + (i)*4]
; flattened import order (must match mk_thrtest.py):
%define I_printf                0       ; msvcrt
%define I_CreateThread          1       ; kernel32
%define I_ExitThread            2
%define I_Sleep                 3
%define I_InterlockedIncrement  4
%define I_ExitProcess           5
%define I_WaitForSingleObject   6
%define I_CreateMutexA          7
%define I_ReleaseMutex          8

%define N       96
%define ITERS   8000
%define MITERS  200
%define PHASES  2
%define MAGIC   0xFEEDFACE

entry:
        mov     dword [phase], 0
ph_loop:
        ; reset shared state for this phase
        mov     dword [counter], 0
        mov     dword [done], 0
        mov     ecx, N
.clr:
        mov     dword [slots + ecx*4 - 4], 0
        loop    .clr

        xor     ebx, ebx                ; i = 0
.spawn:
        push    dword 0                 ; lpThreadId = NULL
        push    dword 0                 ; dwCreationFlags
        push    ebx                     ; lpParameter = i
        push    dword worker            ; lpStartAddress
        push    dword 0                 ; dwStackSize (default)
        push    dword 0                 ; lpThreadAttributes
        call    IAT(I_CreateThread)     ; stdcall — callee cleans
        test    eax, eax
        jz      .spawn_fail
        mov     [handles + ebx*4], eax
        inc     ebx
        cmp     ebx, N
        jl      .spawn

        ; join every thread — real WaitForSingleObject, INFINITE
        xor     ebx, ebx
.join:
        push    dword 0xFFFFFFFF
        push    dword [handles + ebx*4]
        call    IAT(I_WaitForSingleObject)
        inc     ebx
        cmp     ebx, N
        jl      .join

.check:
        cmp     dword [counter], N * ITERS
        jne     .fail
        xor     ecx, ecx
.vslots:
        cmp     dword [slots + ecx*4], MAGIC
        jne     .fail
        inc     ecx
        cmp     ecx, N
        jl      .vslots

        push    dword N * ITERS
        push    dword [phase]
        push    dword fmt_pass
        call    IAT(I_printf)
        add     esp, 12

        inc     dword [phase]
        cmp     dword [phase], PHASES
        jl      ph_loop

        ; ---------------- mutex phase: racy counter2++ under a mutex --
        push    dword 0                 ; lpName = NULL
        push    dword 0                 ; bInitialOwner
        push    dword 0                 ; lpMutexAttributes
        call    IAT(I_CreateMutexA)
        test    eax, eax
        jz      .mtxfail
        mov     [hmtx], eax

        mov     dword [counter2], 0
        mov     dword [done], 0
        mov     ecx, N
.clr2:
        mov     dword [slots + ecx*4 - 4], 0
        loop    .clr2

        xor     ebx, ebx
.mspawn:
        push    dword 0
        push    dword 0
        push    ebx
        push    dword mworker
        push    dword 0
        push    dword 0
        call    IAT(I_CreateThread)
        test    eax, eax
        jz      .spawn_fail
        mov     [handles + ebx*4], eax
        inc     ebx
        cmp     ebx, N
        jl      .mspawn

        xor     ebx, ebx
.mjoin:
        push    dword 0xFFFFFFFF
        push    dword [handles + ebx*4]
        call    IAT(I_WaitForSingleObject)
        inc     ebx
        cmp     ebx, N
        jl      .mjoin

        cmp     dword [counter2], N * MITERS
        jne     .mtxfail
        xor     ecx, ecx
.mslots:
        cmp     dword [slots + ecx*4], MAGIC
        jne     .mtxfail
        inc     ecx
        cmp     ecx, N
        jl      .mslots

        push    dword N * MITERS
        push    dword fmt_mtxpass
        call    IAT(I_printf)
        add     esp, 8

        push    dword 0
        call    IAT(I_ExitProcess)

.spawn_fail:
        push    ebx
        push    dword fmt_nospawn
        call    IAT(I_printf)
        add     esp, 8
        push    dword 2
        call    IAT(I_ExitProcess)

.mtxfail:
        push    dword [counter2]
        push    dword fmt_mtxfail
        call    IAT(I_printf)
        add     esp, 8
        push    dword 1
        call    IAT(I_ExitProcess)

.fail:
        push    dword [counter]
        push    dword [done]
        push    dword fmt_fail
        call    IAT(I_printf)
        add     esp, 12
        push    dword 1
        call    IAT(I_ExitProcess)

; worker(arg) — lock-free Interlocked hammer.
worker:
        mov     ebp, ITERS
.loop:
        push    dword counter
        call    IAT(I_InterlockedIncrement)
        test    ebp, 0xFF
        jnz     .nosleep
        push    dword 0
        call    IAT(I_Sleep)
.nosleep:
        dec     ebp
        jnz     .loop

        mov     eax, [esp+4]            ; arg = index
        mov     dword [slots + eax*4], MAGIC
        push    dword done
        call    IAT(I_InterlockedIncrement)
        push    dword 0
        call    IAT(I_ExitThread)

; mworker(arg) — mutex-guarded RACY increment; the mutex is the only
; thing keeping counter2 exact.
mworker:
        mov     ebp, MITERS
.loop:
        push    dword 0xFFFFFFFF        ; INFINITE
        push    dword [hmtx]
        call    IAT(I_WaitForSingleObject)
        ; -- critical section: deliberately non-atomic RMW --------------
        mov     eax, [counter2]
        inc     eax
        mov     [counter2], eax
        ; ---------------------------------------------------------------
        push    dword [hmtx]
        call    IAT(I_ReleaseMutex)
        dec     ebp
        jnz     .loop

        mov     eax, [esp+4]
        mov     dword [slots + eax*4], MAGIC
        push    dword done
        call    IAT(I_InterlockedIncrement)
        push    dword 0
        call    IAT(I_ExitThread)

fmt_pass:    db "THR: PASS phase=%d counter=%d", 10, 0
fmt_mtxpass: db "THR: MTX-PASS counter2=%d", 10, 0
fmt_mtxfail: db "THR: MTX-FAIL counter2=%d", 10, 0
fmt_fail:    db "THR: FAIL done=%d counter=%d", 10, 0
fmt_nospawn: db "THR: CreateThread failed at %d", 10, 0

phase:   dd 0
counter: dd 0
counter2: dd 0
done:    dd 0
hmtx:    dd 0
slots:   times N dd 0
handles: times N dd 0
