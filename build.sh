#!/bin/sh
# Builds build/mothlisp.img (bootable) and build/mothlisp-host (Linux test).
set -e
cd "$(dirname "$0")"
mkdir -p build

KSECT=$(sed -n 's/^#define KSECT *//p' config.h)
IMAGE_SECTORS=$(printf '#include "config.h"\nIMAGE_SECTORS\n' | cpp -P | tail -1)
IMAGE_SECTORS=$((IMAGE_SECTORS))

CFLAGS="-m32 -march=i686 -Os -ffreestanding -fno-pic -fno-pie
  -fno-stack-protector -fno-asynchronous-unwind-tables -mno-sse -mno-mmx -mfpmath=387
  -fno-delete-null-pointer-checks --param=min-pagesize=0 -Wall"

gcc $CFLAGS -c lisp.c -o build/lisp.o
gcc $CFLAGS -c pc.c -o build/pc.o
gcc $CFLAGS -c gui.c -o build/gui.o
gcc $CFLAGS -c fs.c -o build/fs.o
gcc $CFLAGS -c hl.c -o build/hl.o
gcc $CFLAGS -c num.c -o build/num.o
# the algebra system goes in without comments and indentation, to save room
sed -e 's/^[[:space:]]*//' -e '/^;/d' -e 's/[[:space:]][[:space:]]*;.*$//' -e '/^$/d' cas.lisp > build/cas.min
gcc $CFLAGS -c casdata.S -o build/casdata.o
gcc $CFLAGS -c term.c -o build/term.o
gcc -m32 -c entry.S -o build/entry.o
gcc -m32 -c boot.S -o build/boot.o

ld -m elf_i386 -T link.ld -o build/kernel.elf build/entry.o build/pc.o build/gui.o build/fs.o build/hl.o build/term.o build/num.o build/casdata.o build/lisp.o
objcopy -O binary build/kernel.elf build/kernel.bin
ld -m elf_i386 -Ttext 0x7C00 -e _start -o build/boot.elf build/boot.o
objcopy -O binary -j .text build/boot.elf build/boot.bin

# entry.S's real-mode code and data must be below 64 KB, and the whole
# kernel (with .bss) below 0x80000, where the BIOS's own data may start.
sym() { nm build/kernel.elf | awk -v n="$1" '$3 == n { print "0x" $1 }'; }
[ $(($(sym idt) + 256)) -le 65536 ] || { echo "entry.S data above 64 KB"; exit 1; }
[ $(($(sym __bss_end))) -le $((0x80000)) ] || { echo "kernel + bss reach 0x80000"; exit 1; }

ksize=$(stat -c %s build/kernel.bin)
max=$((KSECT * 512))
[ "$(stat -c %s build/boot.bin)" -eq 512 ] || { echo "boot sector is not 512 bytes"; exit 1; }
[ "$ksize" -le "$max" ] || { echo "kernel is $ksize bytes, limit $max"; exit 1; }

dd if=/dev/zero of=build/mothlisp.img bs=512 count="$IMAGE_SECTORS" status=none
dd if=build/boot.bin of=build/mothlisp.img conv=notrunc status=none
dd if=build/kernel.bin of=build/mothlisp.img bs=512 seek=1 conv=notrunc status=none

gcc -O2 -g -Wall -o build/mothlisp-host lisp.c gui.c fs.c hl.c term.c num.c casdata.S host.c

# the example files come already on the stick (examples/src holds their
# sources; tools/make-examples.py turns those into the .txt files)
python3 tools/stick.py put build/mothlisp.img examples/*.txt examples/*.lisp > /dev/null

echo "build/mothlisp.img: kernel $ksize of $max bytes"
