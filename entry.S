/* entry.S: first kernel code, at 0x7E00, entered in real mode.

   It turns on the A20 line, switches the CPU to 32-bit protected mode
   with flat 4 GB segments, and calls kmain() in pc.c.

   The BIOS only runs in real mode, so bios_call() below switches back
   for the duration of one BIOS interrupt and returns to protected mode.

   Interrupts stay off in protected mode. A hardware interrupt that
   arrives then (timer, key) waits in the interrupt controller, which
   holds it, and the BIOS handles it the next time any BIOS call turns
   interrupts on. Calls happen constantly (the ESC check runs every 1024
   evaluation steps), so nothing is lost. The controller is never
   reprogrammed: doing that drops pending interrupts, and a dropped
   keyboard interrupt leaves the keyboard dead.

   Memory used here, all below 64 KB so real-mode code can reach it:
     0x0500  register block for BIOS calls (struct bregs in pc.c)
     0x7C00  real-mode stack top while inside the BIOS */

#define BLOCK   0x500
#define RMSTACK 0x7C00
#define STACK   0x200000        /* protected-mode stack top (1 MB stack) */
#define CODE32  0x08
#define DATA32  0x10
#define CODE16  0x18
#define DATA16  0x20

        .code16
        .section .entry, "ax"
        .globl _start
_start:
        cli
        xorw    %ax, %ax
        movw    %ax, %ds
        movw    %ax, %es
        movw    %ax, %ss
        movw    $RMSTACK, %sp
        movb    %dl, boot_drive
        sti

        /* A20: ask the BIOS, then use the "fast A20" port too */
        movw    $0x2401, %ax
        int     $0x15
        inb     $0x92, %al
        testb   $2, %al
        jnz     1f
        orb     $2, %al
        andb    $0xFE, %al
        outb    %al, $0x92
1:
        cli
        lgdtl   gdt_ptr
        movl    %cr0, %eax
        orb     $1, %al
        movl    %eax, %cr0
        ljmpl   $CODE32, $pm_start

        .code32
pm_start:
        movw    $DATA32, %ax
        movw    %ax, %ds
        movw    %ax, %es
        movw    %ax, %fs
        movw    %ax, %gs
        movw    %ax, %ss
        movl    $STACK, %esp
        cld

        movl    $__bss_start, %edi
        movl    $__bss_end, %ecx
        subl    %edi, %ecx
        xorl    %eax, %eax
        rep stosb

        call    idt_init                /* pc.c fills the table */
        lidt    idt_ptr
        call    kmain
2:
        hlt
        jmp     2b

/* ---------- int bios_call(int n, struct bregs *r) ----------
   Runs BIOS interrupt n with the registers in *r and stores the
   registers it returns back into *r. Layout of struct bregs:
     0 eax  4 ebx  8 ecx  12 edx  16 esi  20 edi  24 ebp
     28 ds  30 es  32 eflags                                     */
        .globl  bios_call
bios_call:
        pushl   %ebp
        pushl   %ebx
        pushl   %esi
        pushl   %edi
        pushfl
        cli
        movl    24(%esp), %eax          /* n */
        movb    %al, int_number
        movl    28(%esp), %esi          /* r -> block */
        movl    $BLOCK, %edi
        movl    $36, %ecx
        rep movsb
        movl    %esp, saved_esp
        ljmp    $CODE16, $1f

        .code16
1:      movw    $DATA16, %ax            /* real-mode style segment limits */
        movw    %ax, %ds
        movw    %ax, %es
        movw    %ax, %fs
        movw    %ax, %gs
        movw    %ax, %ss
        movl    %cr0, %eax
        andb    $0xFE, %al
        movl    %eax, %cr0
        ljmp    $0, $2f
2:      xorw    %ax, %ax
        movw    %ax, %ds
        movw    %ax, %ss
        movw    %ax, %fs
        movw    %ax, %gs
        movl    $RMSTACK, %esp
        lidtw   rm_idt_ptr

        movw    BLOCK + 30, %ax
        movw    %ax, %es
        pushw   BLOCK + 28              /* ds, loaded last */
        movl    BLOCK + 4, %ebx
        movl    BLOCK + 8, %ecx
        movl    BLOCK + 12, %edx
        movl    BLOCK + 16, %esi
        movl    BLOCK + 20, %edi
        movl    BLOCK + 24, %ebp
        movl    BLOCK + 0, %eax
        popw    %ds
        sti
        .byte   0xCD                    /* int ... */
int_number:
        .byte   0
        cli
        pushfl                          /* flags first: xor below changes them */
        pushl   %eax
        pushw   %ds
        xorw    %ax, %ax
        movw    %ax, %ds
        popw    BLOCK + 28
        popl    BLOCK + 0
        popl    BLOCK + 32
        movl    %ebx, BLOCK + 4
        movl    %ecx, BLOCK + 8
        movl    %edx, BLOCK + 12
        movl    %esi, BLOCK + 16
        movl    %edi, BLOCK + 20
        movl    %ebp, BLOCK + 24
        movw    %es, BLOCK + 30

        lgdtl   gdt_ptr
        movl    %cr0, %eax
        orb     $1, %al
        movl    %eax, %cr0
        ljmpl   $CODE32, $3f

        .code32
3:      movw    $DATA32, %ax
        movw    %ax, %ds
        movw    %ax, %es
        movw    %ax, %fs
        movw    %ax, %gs
        movw    %ax, %ss
        movl    saved_esp, %esp
        lidt    idt_ptr
        movl    28(%esp), %edi          /* block -> r */
        movl    $BLOCK, %esi
        movl    $36, %ecx
        rep movsb
        popfl
        popl    %edi
        popl    %esi
        popl    %ebx
        popl    %ebp
        ret

/* ---------- CPU exceptions ----------
   Vectors 0-31, handed to cpu_exception() in pc.c. */

        .macro  EXC n
exc\n:
        .if (\n == 8) || (\n >= 10 && \n <= 14) || (\n == 17)
        .else
        pushl   $0                      /* no error code: push a dummy */
        .endif
        pushl   $\n
        jmp     exc_common
        .endm


        .irp    n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        EXC     \n
        .endr
exc_common:
        pushal
        pushl   %esp                    /* registers, vector, error, eip */
        call    cpu_exception           /* doesn't return */
1:      hlt
        jmp     1b


        .section .rodata
        .globl  isr_table
isr_table:
        .irp    n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        .long   exc\n
        .endr

/* ---------- tables ---------- */
        .section .entry, "ax"
        .p2align 3
gdt:    .quad   0
        .quad   0x00CF9A000000FFFF      /* 08 code, 32-bit, 4 GB */
        .quad   0x00CF92000000FFFF      /* 10 data, 32-bit, 4 GB */
        .quad   0x00009A000000FFFF      /* 18 code, 16-bit, 64 KB */
        .quad   0x000092000000FFFF      /* 20 data, 16-bit, 64 KB */
gdt_ptr:
        .word   5 * 8 - 1
        .long   gdt
rm_idt_ptr:
        .word   0x3FF
        .long   0

        .globl  idt_ptr
idt_ptr:
        .word   32 * 8 - 1
        .long   idt

/* data the real-mode code touches must be below 64 KB too */
        .globl  boot_drive
boot_drive:     .byte 0

/* The keyboard hook. The BIOS calls INT 15h AH=4Fh with every raw
   scancode it receives (in real mode, while we're inside a BIOS call).
   Some BIOSes ignore the right Alt (AltGr) completely, so we watch for
   it ourselves: E0 38 is right Alt down, E0 B8 is right Alt up. We also
   keep the last 16 scancodes for (KEYTEST). Then on to the old handler,
   with the registers and flags as they were. */
        .code16
        .globl  int15_hook
int15_hook:
        pushfw
        cmpb    $0x4F, %ah
        jne     9f
        pushw   %bx
        movzbw  %cs:kbd_pos, %bx        /* remember the scancode */
        movb    %al, %cs:kbd_raw(%bx)
        incb    %bl
        andb    $15, %bl
        movb    %bl, %cs:kbd_pos
        popw    %bx
        cmpb    $0xE0, %al
        jne     1f
        movb    $1, %cs:kbd_e0
        jmp     9f
1:      cmpb    $0, %cs:kbd_e0
        je      9f
        movb    $0, %cs:kbd_e0
        cmpb    $0x38, %al
        jne     2f
        movb    $1, %cs:kbd_altgr
        jmp     9f
2:      cmpb    $0xB8, %al
        jne     9f
        movb    $0, %cs:kbd_altgr
9:      popfw
        ljmpw   *%cs:old_int15
        .code32

        .globl  old_int15, kbd_altgr, kbd_raw, kbd_pos
old_int15:      .word 0, 0
kbd_e0:         .byte 0
kbd_altgr:      .byte 0
kbd_pos:        .byte 0
kbd_raw:        .fill 16, 1, 0
        .p2align 2
saved_esp:      .long 0
        .p2align 3
        .globl  idt
idt:    .fill   32 * 8, 1, 0
