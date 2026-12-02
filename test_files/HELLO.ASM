; KASM smoke example: write(1, msg, 16); exit(0).
; Build: kasm /HELLO.ASM -o /HELLO.ELF
; Run:   /HELLO.ELF

section .text
global _start
_start:
    mov eax, 23          ; KOS_SYS_WRITE
    mov ebx, 1           ; stdout
    mov ecx, msg
    mov edx, 16
    int 0x80

    mov eax, 0           ; KOS_SYS_EXIT
    mov ebx, 0
    int 0x80

section .data
msg: db 'Hello from KASM', 10
