// cpuid_blob.S - CPUID answered from memory. gwinstant copies this code into executables; it never runs inside ghostwarp itself.
//
// Why: under a hypervisor every CPUID instruction leaves the virtual machine (about 5.5 us on the reference VM; 30 to 70 ns on bare metal), and glibc's start-up
// code executes 68 of them before main(). The answers are the same for every process on the machine, so gwinstant stores them in the executable, and this routine
// hands them out after it has checked, once per process, that the CPU is the one they were taken from.
//
//   in    eax = leaf, ecx = subleaf
//   out   eax, ebx, ecx, edx as CPUID returns them; every other register and the flags are unchanged
//   stack 48 bytes below rsp; the caller has stepped over the red zone
//
// State word: 0 = not checked yet, 1 = the table describes this CPU, 2 = it does not: execute the instruction. Two threads may race for it at worst.
//
// Layout in the executable:   [this code] [entry count, 8 bytes] [entries, 24 bytes each: leaf, subleaf or -1, eax, ebx, ecx, edx]
// The first two entries are the fingerprint: leaf 1 (family, model, stepping, features) and leaf 7 (the features that decide which code runs).
    .intel_syntax noprefix
    .section .rodata
    .balign 16
    .globl gw_cpuid_blob, gw_cpuid_blob_end, gw_cpuid_blob_state
gw_cpuid_blob:
    pushfq
    push r8                             // r8  = &entry
    push r9                             // r9  = entries left
    push r10                            // r10 = address of the state word
    push r11                            // r11 = leaf | subleaf << 32, kept across the check
    mov r11d, ecx
    shl r11, 32
    mov r8d, eax
    or r11, r8
gw_cpuid_blob_state:                    // the displacement of the next instruction is filled in by gwinstant
    lea r10, [rip + 0x11111111]
    mov r8d, dword ptr [r10]
    cmp r8d, 1
    ja .Lexecute
    jne .Lcheck
.Llookup:
    lea r8, [rip + .Lentries]
    mov r9d, dword ptr [rip + .Lcount]
.Lnext:                                 // linear: the table has about 40 entries, sorted by how often start-up code asks
    cmp eax, dword ptr [r8]
    jne .Lskip
    cmp dword ptr [r8 + 4], -1          // subleaf ignored by the CPU
    je .Lfound
    cmp ecx, dword ptr [r8 + 4]
    je .Lfound
.Lskip:
    add r8, 24
    dec r9d
    jnz .Lnext
.Lexecute:
    cpuid
    jmp .Lreturn
.Lfound:
    mov eax, dword ptr [r8 + 8]
    mov ebx, dword ptr [r8 + 12]
    mov ecx, dword ptr [r8 + 16]
    mov edx, dword ptr [r8 + 20]
.Lreturn:
    pop r11
    pop r10
    pop r9
    pop r8
    popfq
    ret

.Lcheck:                                // first call in this process: two real CPUIDs instead of 68
    mov eax, 1
    cpuid
    lea r8, [rip + .Lentries]
    cmp eax, dword ptr [r8 + 8]
    jne .Lmismatch
    xor ebx, dword ptr [r8 + 12]
    and ebx, 0x0000ff00                 // CLFLUSH size only: the rest names the logical CPU this happens to run on
    jnz .Lmismatch
    cmp ecx, dword ptr [r8 + 16]
    jne .Lmismatch
    cmp edx, dword ptr [r8 + 20]
    jne .Lmismatch
    mov eax, 7
    xor ecx, ecx
    cpuid
    cmp eax, dword ptr [r8 + 32]
    jne .Lmismatch
    cmp ebx, dword ptr [r8 + 36]
    jne .Lmismatch
    cmp ecx, dword ptr [r8 + 40]
    jne .Lmismatch
    cmp edx, dword ptr [r8 + 44]
    jne .Lmismatch
    mov dword ptr [r10], 1
    mov eax, r11d
    shr r11, 32
    mov ecx, r11d
    jmp .Llookup
.Lmismatch:
    mov dword ptr [r10], 2
    mov eax, r11d
    shr r11, 32
    mov ecx, r11d
    jmp .Lexecute

    .balign 8, 0xCC
.Lcount:                                // everything from here on is written by gwinstant
gw_cpuid_blob_end:
    .set .Lentries, .Lcount + 8
    .section .note.GNU-stack,"",@progbits
