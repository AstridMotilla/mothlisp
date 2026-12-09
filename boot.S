/* boot.S: the 512-byte boot sector. The BIOS loads it at 0x7C00; it
   loads the kernel (LBA 1..KSECT) to 0x7E00 and jumps there with the
   boot drive in DL. Uses plain CHS reads with the geometry the BIOS
   reports, which works whether a USB stick is emulated as a floppy or
   a hard disk. */
#include "config.h"

        .code16
        .text
        .globl _start
_start:
        ljmp    $0, $go
go:
        cli
        xorw    %ax, %ax
        movw    %ax, %ds
        movw    %ax, %es
        movw    %ax, %ss
        movw    $0x7C00, %sp
        sti
        cld
        movb    %dl, drive

        /* ask the BIOS for the disk geometry */
        movb    $0x08, %ah
        xorw    %di, %di
        int     $0x13
        jc      1f
        andw    $0x3F, %cx
        jz      1f
        movw    %cx, spt
        movzbw  %dh, %ax
        incw    %ax
        movw    %ax, heads
1:
        movw    $1, lba
load:
        movw    lba, %ax        /* LBA -> cylinder, head, sector */
        xorw    %dx, %dx
        divw    spt
        movb    %dl, %cl
        incb    %cl             /* sector, 1-based */
        xorw    %dx, %dx
        divw    heads           /* ax = cylinder, dx = head */
        movb    %dl, %dh
        movb    %al, %ch
        shlb    $6, %ah
        orb     %ah, %cl        /* cylinder bits 8-9 */
        movb    drive, %dl
        movw    seg, %es
        xorw    %bx, %bx
        movw    $3, tries
retry:
        pushw   %cx
        pushw   %dx
        movw    $0x0201, %ax
        int     $0x13
        popw    %dx
        popw    %cx
        jnc     ok
        xorw    %ax, %ax        /* reset and try again */
        int     $0x13
        decw    tries
        jnz     retry
        movw    $msg, %si
        jmp     fatal
ok:
        addw    $0x20, seg      /* next 512 bytes */
        incw    lba
        cmpw    $KSECT, lba
        jbe     load

        xorw    %ax, %ax
        movw    %ax, %es
        movb    drive, %dl
        ljmp    $0, $0x7E00

fatal:
        lodsb
        testb   %al, %al
        jz      hang
        movb    $0x0E, %ah
        movw    $7, %bx
        int     $0x10
        jmp     fatal
hang:
        hlt
        jmp     hang

drive:  .byte 0
spt:    .word 18
heads:  .word 2
lba:    .word 0
seg:    .word 0x07E0
tries:  .word 0
msg:    .asciz "MOTHLISP: disk error"

        /* one partition entry, so BIOSes treat a USB stick as a hard disk */
        .org    446
        .byte   0x80, 0x00, 0x02, 0x00  /* active, CHS start */
        .byte   0x7F                    /* type: experimental */
        .byte   0xFE, 0xFF, 0xFF        /* CHS end */
        .long   1
        .long   IMAGE_SECTORS - 1
        .org    510
        .word   0xAA55
