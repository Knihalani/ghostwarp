// lazy_call.S - first call of a function in a library that is loaded on demand. Reached from the stubs that gen_lazy.py writes, with the function's index pushed on top
// of the return address:
//
//   rsp -> index, return address, stack arguments ...
//
// Every register that can carry an argument is saved around gw_lazy_resolve(index): six integer registers, rax (number of vector registers of a variadic call), r10
// (static chain), xmm0-7. Wider vectors cannot occur: the library's interface has none.
    .intel_syntax noprefix
    .text
    .balign 16
    .globl gw_lazy_first_call
    .hidden gw_lazy_first_call
    .type gw_lazy_first_call, @function
gw_lazy_first_call:
    .cfi_startproc
    .cfi_def_cfa_offset 16
    push rbp
    .cfi_def_cfa_offset 24
    .cfi_offset rbp, -24
    mov rbp, rsp
    .cfi_def_cfa_register rbp
    push rax
    push rdi
    push rsi
    push rdx
    push rcx
    push r8
    push r9
    push r10
    sub rsp, 128
    and rsp, -16
    movups [rsp], xmm0
    movups [rsp + 16], xmm1
    movups [rsp + 32], xmm2
    movups [rsp + 48], xmm3
    movups [rsp + 64], xmm4
    movups [rsp + 80], xmm5
    movups [rsp + 96], xmm6
    movups [rsp + 112], xmm7
    mov rdi, [rbp + 8]                  // the index
    call gw_lazy_resolve                // returns the address of the function, and has stored it in the slot
    mov r11, rax
    movups xmm0, [rsp]
    movups xmm1, [rsp + 16]
    movups xmm2, [rsp + 32]
    movups xmm3, [rsp + 48]
    movups xmm4, [rsp + 64]
    movups xmm5, [rsp + 80]
    movups xmm6, [rsp + 96]
    movups xmm7, [rsp + 112]
    lea rsp, [rbp - 64]
    pop r10
    pop r9
    pop r8
    pop rcx
    pop rdx
    pop rsi
    pop rdi
    pop rax
    pop rbp
    add rsp, 8                          // drop the index: the stack is as the caller left it
    jmp r11
    .cfi_endproc
    .size gw_lazy_first_call, . - gw_lazy_first_call
    .section .note.GNU-stack,"",@progbits
