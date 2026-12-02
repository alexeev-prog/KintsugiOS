; Kernel loader with two paths:
;   * hard disks (DL bit 7 set): BIOS LBA extensions, no geometry assumptions;
;   * floppies: fixed 1.44 MB geometry (18 sectors, 2 heads), which needs no
;     geometry query either.
; Both fit in the first 446 bytes of the boot sector, leaving the MBR
; partition table area intact for a real install.
[bits 16]

disk_load:
    mov dl, [BOOT_DRIVE]
    test dl, 0x80
    jz .floppy
    xor ax, ax
    mov es, ax
    mov word [dap_off], KERNEL_OFFSET
    mov word [dap_seg], ax
    mov dword [dap_lba], 1          ; kernel starts right after the MBR sector
    mov word [sectors_left], KERNEL_SECTORS
.sector:
    mov byte [retries], 3
.retry:
    mov si, dap
    mov ah, 0x42
    mov dl, [BOOT_DRIVE]
    int 0x13
    jnc .next
    dec byte [retries]
    jnz .retry
    jmp .halt
.next:
    add word [dap_off], 512
    jnc .no_carry
    mov ax, [dap_seg]
    add ax, 0x1000                  ; 64 KiB of paragraphs per carry
    mov [dap_seg], ax
.no_carry:
    inc dword [dap_lba]
    dec word [sectors_left]
    jnz .sector
    ret

.floppy:
    xor ax, ax
    mov es, ax
    mov bx, KERNEL_OFFSET
    mov word [fl_lba], 1
    mov word [sectors_left], KERNEL_SECTORS
.fsector:
    mov ax, [fl_lba]
    xor dx, dx
    mov cx, 18
    div cx
    inc dl
    mov [fl_sector], dl             ; sector = lba % 18 + 1
    xor dx, dx
    mov cx, 2
    div cx                          ; ax = cylinder, dx = head
    mov dh, dl
    mov ch, al
    mov cl, [fl_sector]
    mov dl, [BOOT_DRIVE]
    mov byte [retries], 3
.fretry:
    mov ax, 0x0201
    int 0x13
    jnc .fnext
    xor ax, ax
    mov dl, [BOOT_DRIVE]
    int 0x13                        ; reset the drive, then retry
    dec byte [retries]
    jnz .fretry
    jmp .halt
.fnext:
    add bx, 512
    jnc .fno_carry
    mov ax, es
    add ax, 0x1000
    mov es, ax
.fno_carry:
    inc word [fl_lba]
    dec word [sectors_left]
    jnz .fsector
    ret

.halt:
    cli
    hlt
    jmp .halt

align 4
dap:
    db 0x10, 0
dap_sectors: dw 1
dap_off: dw 0
dap_seg: dw 0
dap_lba: dd 0
    dd 0
retries: db 0
sectors_left: dw 0
fl_lba: dw 0
fl_sector: db 0
