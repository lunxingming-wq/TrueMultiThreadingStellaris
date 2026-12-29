; wave3_thunk.asm - Windows x64 ABI-safe timing hook thunks for diag_wave3
EXTERN w3_on_enter:PROC
EXTERN w3_on_exit:PROC

PUBLIC w3_enter_thunk
PUBLIC w3_exit_thunk

.code

ALIGN 16
w3_enter_thunk PROC
    sub     rsp, 0C0h

    mov     qword ptr [rsp + 20h], rax
    mov     qword ptr [rsp + 28h], rcx
    mov     qword ptr [rsp + 30h], rdx
    mov     qword ptr [rsp + 38h], r8
    mov     qword ptr [rsp + 40h], r9
    mov     qword ptr [rsp + 48h], r10
    mov     qword ptr [rsp + 50h], r11

    movdqu  xmmword ptr [rsp + 60h], xmm0
    movdqu  xmmword ptr [rsp + 70h], xmm1
    movdqu  xmmword ptr [rsp + 80h], xmm2
    movdqu  xmmword ptr [rsp + 90h], xmm3
    movdqu  xmmword ptr [rsp + 0A0h], xmm4
    movdqu  xmmword ptr [rsp + 0B0h], xmm5

    mov     ecx, dword ptr [rsp + 0C0h]
    mov     rdx, qword ptr [rsp + 0C8h]
    mov     r8,  qword ptr [rsp + 28h]
    lea     r9,  qword ptr [rsp + 0C8h]
    call    w3_on_enter

    mov     qword ptr [rsp + 0C0h], rax

    movdqu  xmm5, xmmword ptr [rsp + 0B0h]
    movdqu  xmm4, xmmword ptr [rsp + 0A0h]
    movdqu  xmm3, xmmword ptr [rsp + 90h]
    movdqu  xmm2, xmmword ptr [rsp + 80h]
    movdqu  xmm1, xmmword ptr [rsp + 70h]
    movdqu  xmm0, xmmword ptr [rsp + 60h]

    mov     r11, qword ptr [rsp + 50h]
    mov     r10, qword ptr [rsp + 48h]
    mov     r9,  qword ptr [rsp + 40h]
    mov     r8,  qword ptr [rsp + 38h]
    mov     rdx, qword ptr [rsp + 30h]
    mov     rcx, qword ptr [rsp + 28h]
    mov     rax, qword ptr [rsp + 20h]

    add     rsp, 0C0h
    ret
w3_enter_thunk ENDP

ALIGN 16
w3_exit_thunk PROC
    ; Entry RSP is entry_rsp + 8 (16n), after callee's ret popped w3_exit_thunk.
    ; sub rsp, 0D0h keeps RSP 16-byte aligned for call w3_on_exit (callee sees 16m + 8)
    ; and preserves ALL volatile GPRs (rcx/rdx/r8/r9/r10/r11) + XMM0..5 in case MSVC
    ; LTCG kept any live across a hooked tiny leaf function (e.g. AI_a688f0 / 0x00cbaf43).
    ; Stack slot [rsp + 0C8h] == entry_rsp (above XMM5 at [rsp + 0B0h..0BFh]).
    sub     rsp, 0D0h

    mov     qword ptr [rsp + 20h], rax
    mov     qword ptr [rsp + 28h], rcx
    mov     qword ptr [rsp + 30h], rdx
    mov     qword ptr [rsp + 38h], r8
    mov     qword ptr [rsp + 40h], r9
    mov     qword ptr [rsp + 48h], r10
    mov     qword ptr [rsp + 50h], r11
    movdqu  xmmword ptr [rsp + 60h], xmm0
    movdqu  xmmword ptr [rsp + 70h], xmm1
    movdqu  xmmword ptr [rsp + 80h], xmm2
    movdqu  xmmword ptr [rsp + 90h], xmm3
    movdqu  xmmword ptr [rsp + 0A0h], xmm4
    movdqu  xmmword ptr [rsp + 0B0h], xmm5

    lea     rcx, qword ptr [rsp + 0C8h]
    call    w3_on_exit

    mov     qword ptr [rsp + 0C8h], rax

    movdqu  xmm5, xmmword ptr [rsp + 0B0h]
    movdqu  xmm4, xmmword ptr [rsp + 0A0h]
    movdqu  xmm3, xmmword ptr [rsp + 90h]
    movdqu  xmm2, xmmword ptr [rsp + 80h]
    movdqu  xmm1, xmmword ptr [rsp + 70h]
    movdqu  xmm0, xmmword ptr [rsp + 60h]
    mov     r11, qword ptr [rsp + 50h]
    mov     r10, qword ptr [rsp + 48h]
    mov     r9,  qword ptr [rsp + 40h]
    mov     r8,  qword ptr [rsp + 38h]
    mov     rdx, qword ptr [rsp + 30h]
    mov     rcx, qword ptr [rsp + 28h]
    mov     rax, qword ptr [rsp + 20h]

    add     rsp, 0C8h
    ret
w3_exit_thunk ENDP

END
