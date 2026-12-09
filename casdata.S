/* The algebra system, written in Lisp, built into the kernel as text
   and run at startup like the prelude. */
        .section .rodata
        .globl  cas_src
cas_src:
        .incbin "build/cas.min"
        .byte   0
        .section .note.GNU-stack, "", @progbits
