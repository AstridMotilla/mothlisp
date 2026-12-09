# MOTHLISP OS

*my lisp machine*

A tiny operating system that boots straight from a USB stick on an old
PC and turns it into a Lisp machine: files and a vim-style editor for
notes and programs, a Lisp workbench for poking at the hardware, and a
small Maxima-like algebra system for doing real maths. No Linux
underneath, just the BIOS and about 4 MB on a stick. It looks like
wooden toys on paper.

![The home screen](docs/screenshots/home.png)

| | |
|---|---|
| ![Math mode](docs/screenshots/math.png) | ![A plot](docs/screenshots/plot.png) |
| **Math**: exact algebra, calculus, solving | **plot2d** in graphics mode |
| ![The editor](docs/screenshots/editor.png) | ![The Workbench](docs/screenshots/workbench.png) |
| **The editor**: vim keys, colours, Ctrl+E runs a line | **The Workbench**: a Lisp prompt with history and completion |

## What's in it

- **Math:** a small Maxima. `diff`, `integrate` (with partial fractions,
  substitution and parts), `solve` (polynomials and linear systems),
  `factor`, `expand`, `ratsimp`, `limit`, `taylor`, `sum`, exact roots
  and fractions, big numbers, decimals, and `plot2d`.
- **Lisp:** a small, friendly Lisp with big integers, exact fractions,
  decimals, closures, tail calls, a garbage collector, and direct
  access to the PC: memory, I/O ports, the speaker, VGA graphics.
- **Files and an editor:** a crash-safe file system of its own on the
  stick, and an editor with vim keys, syntax colours, bracket matching,
  and Ctrl+E / F5 to run code straight from the file.
- **Guides on the stick:** step-by-step lessons for the Lisp and the
  Math, with every answer really produced by MOTHLISP.
- **The manual:** [docs/manual.pdf](docs/manual.pdf).

It started from [SectorLISP](https://justine.lol/sectorlisp2/), a Lisp
in a 512-byte boot sector, and the wish to make that idea practical on
a 16-year-old Toshiba Satellite. It runs on PCs that can boot from USB
in BIOS (legacy) mode: roughly anything from 2005 to 2015, and most
later machines with "CSM" or "legacy boot" turned on.

## Try it

**In QEMU** (no stick needed): download `mothlisp.img` from the
[latest release](../../releases/latest), then

    qemu-system-i386 -m 64 -drive file=mothlisp.img,format=raw

Click into the window to type; Ctrl+Alt+G lets go of the mouse.
For the PC speaker add `-audiodev pa,id=snd -machine pcspk-audiodev=snd`.

**On a real PC:**

1. Find the USB stick's device name with `lsblk` (e.g. `/dev/sdb`).
   **Everything on that device is erased.** Check the size column twice:
   the wrong name erases your own disk.
2. `sudo dd if=mothlisp.img of=/dev/sdX bs=1M conv=fsync status=progress`
3. Plug it into the old PC, power on, and open the boot menu (F12 on
   most laptops). Pick the USB drive.

The stick boots to the home menu. Open **Files** and read
`1-start-here.txt`.

**Updating later without losing your files:** the full image has a
fresh file system in it, so writing it again wipes your files. To
install a new version, write only the boot sector and kernel (the first
256 sectors):

    sudo dd if=mothlisp.img of=/dev/sdX bs=512 count=256 conv=fsync

## Build it

    ./build.sh

Needs only gcc, binutils and python3. This produces:

- `build/mothlisp.img`: the bootable disk image, with the example files
  already on it
- `build/mothlisp-host`: the same system as a Linux program, for trying
  the Lisp out (its "disk" is `host-disk.img` in the current folder)

`tools/test.py` runs the tests (the Lisp, the Math, the editor, the file
system under simulated power cuts, `stick.py`). The manual is
`docs/manual.tex`; `cd docs && xelatex manual.tex` (twice) rebuilds it.

## Files

At boot you get the home menu: **Files**, **Workbench** or **Math**
(`j`/`k` and Enter, or `F` / `W` / `M`). From the Workbench, `(HOME)` and `(FILES)` bring
them back.

The stick holds up to 128 files, 4 MB in all. Names have up to 31
letters, digits and `. _ - +`; case doesn't matter. The editor opens
files up to 128 KB.

Saving is crash-safe: new contents are written to free space first, and
only then does the directory (kept in two copies with checksums) switch
over. If the power fails in the middle, the file still has its old
contents.

The keys follow vim, so everything works with plain letters (arrows,
Home/End and PgUp/PgDn work too).

**In the list:** `j`/`k` choose, `gg`/`G` jump to top or bottom, Enter
(or `l`) opens, `n` makes a new file (asks for its name), `r` renames,
`dd` deletes (asks first), `q` goes back.

**In a file** the editor starts in normal mode, shown bottom left.

| Normal mode | |
|---|---|
| `h j k l` | move (`j`/`k` follow the wrapped screen rows) |
| `w b e` | next word, previous word, end of word |
| `0 ^ $` | start of line, first letter, end of line |
| `gg G`, `12G` | first line, last line, line 12 |
| `Ctrl-D Ctrl-U`, `Ctrl-F Ctrl-B` | half page, whole page down/up |
| `i a I A o O` | start writing (before, after, line start, line end, new line below, above) |
| `x X` | delete the character under / before the cursor |
| `dd`, `dw`, `D`, `d$`, `db` | delete line, word, rest of line, ... |
| `dG`, `dgg`, `yG` | delete / copy to the end or the start of the file |
| `cc`, `cw`, `C` | change line, word, rest of line (deletes, then writing) |
| `r` + key | replace one character |
| `J` | join with the next line |
| `yy`, `p`, `P` | copy line, paste after / before |
| `u` | undo (one step; `u` again redoes) |
| `/word` Enter, `n`, `N` | search (ignores case), next, previous |
| a number first | repeat: `3dd`, `5j`, `2w` |

**Code:** `.lisp` files get line numbers, syntax colours (brackets
painted by depth, special forms red, numbers purple, comments dim) and
the matching bracket lit up under the cursor. `%` jumps to the matching
bracket, Enter indents to two past the open bracket, **Ctrl+E**
evaluates the expression the cursor is in and shows the value in the
bottom bar, and **F5** saves the file and runs it in the Workbench. F5
in the file list runs a program without opening it.

Esc goes from writing back to normal mode. Commands start with `:`:
`:w` saves, `:q` closes (refuses if there are unsaved changes), `:wq` or
`:x` or `ZZ` save and close, `:q!` closes without saving, `:w name`
saves under another name (and keeps editing that one), `:12` jumps to
line 12. Ctrl+S saves in any mode.

**Keyboard:** two layouts, Latin American Spanish and US. **F2** switches
between them anywhere. The title bar shows `LA` or `US`, and the choice
is saved on the stick, so it's still there after a reboot. In Latin
American mode every symbol prints what its key says, including
AltGr+Q `@`, AltGr+' `\`, AltGr++ `~`, AltGr+{ `^` and AltGr+} `` ` ``.
The screen only shows plain ASCII, so `ñ`, `¿`, `¡` and the accent keys
(´ ¨) type nothing: ´ then a gives a. A freshly written stick starts in
the layout set by `KEYMAP_LATAM` in `config.h` (1 = Latin American).

**Moving files to and from your main computer:** plug the stick in and
use `tools/stick.py` (`/dev/sdX` is the stick; it refuses any device
that isn't a MOTHLISP stick):

    tools/stick.py check examples/piano.lisp       # try a program here first
    sudo tools/stick.py ls  /dev/sdX               # list the files
    sudo tools/stick.py put /dev/sdX examples/piano.lisp notes.txt
    sudo tools/stick.py get /dev/sdX               # copy everything into mothlisp-files/
    sudo tools/stick.py get /dev/sdX ideas.txt -o somewhere
    sudo tools/stick.py rm  /dev/sdX old.txt

`put` replaces a file with the same name, and checks `.lisp` files
first: it runs them through the Linux build and refuses unbalanced
parentheses or errors.

**Programs:** every `.lisp` file on the stick is loaded when the
Workbench starts, `saved.lisp` first, so files you wrote yourself win
over older saved definitions. Errors name the file they came from.

## The Workbench

The Lisp prompt, with the same colours as the editor. Results come out
blue, errors red.

- Left/Right, Home/End (or Ctrl+A/Ctrl+E), Backspace and Del edit the
  line; Up/Down bring back earlier input.
- Enter with brackets still open starts a new, indented line.
- Tab completes a name; with several choices it lists them.
- PgUp/PgDn scroll back through the last 1000 lines.
- Esc clears the line, Ctrl+L the screen, F1 opens the home menu.
- `(EDIT 'file.lisp)` opens a file in the editor.

## Examples

A fresh stick already has guides in the Files app: `1-start-here.txt`
(every key), `2-lisp.txt` and `3-math.txt` (lessons: type each line and
compare), `4-projects.txt` (small maths projects), plus `hello.lisp`
and `piano.lisp`. The guides are made from `examples/src/` by
`tools/make-examples.py`, which runs every example line through the
Linux build and writes down the real answer, so they're never wrong.
Rerun it after changing the algebra code, then `./build.sh` puts the
files on the image.

## Math

A small Maxima. Press `M` on the home menu, or F3 in the Workbench
(F3 again goes back to Lisp). Type ordinary maths and end it with `;`
to see the answer, or `$` to hide it:

```
(%i1) integrate(x*sin(x), x);
(%o1) sin(x) - x*cos(x)
(%i2) factor(x^4 - 1);
(%o2) (x - 1)*(x + 1)*(x^2 + 1)
(%i3) solve(x^2 + x - 1 = 0, x);
(%o3) [x = (-sqrt(5) - 1)/2, x = (sqrt(5) - 1)/2]
```

- **Answers are exact** unless you ask for decimals: `sqrt(8)` is
  `2*sqrt(2)`, `sin(%pi/6)` is `1/2`. `float(e)` or `e, numer` gives the
  decimal. Constants are `%pi`, `%e` and `%i`.
- **Names:** `a : 5` sets a variable, `f(x) := x^2 + 1` defines a
  function, `kill(a)` forgets one (`kill(all)` forgets everything).
  `%` is the last answer and `%o3` an earlier one. `e, x = 2`
  substitutes.
- **Commands:**

| | |
|---|---|
| `expand(e)`, `ratsimp(e)`, `factor(e)`, `trigsimp(e)` | multiply out; one fraction; factors; sin^2 + cos^2 = 1 |
| `partfrac(e, x)` | partial fractions |
| `diff(e, x)`, `diff(e, x, n)` | derivative, n-th derivative |
| `integrate(e, x)`, `integrate(e, x, a, b)` | integral; definite (`inf` and `minf` allowed) |
| `solve(eq, x)`, `solve([eqs], [vars])` | equations; linear systems |
| `limit(e, x, a)`, `taylor(e, x, a, n)`, `sum(e, k, a, b)` | limits, series, sums |
| `find_root(eq, x, a, b)`, `quad(e, x, a, b)` | a root between a and b; a numeric integral |
| `subst(new, old, e)`, `float(e)`, `coeff(p, x, n)`, `divide(p, q, x)`, `gcd(p, q)`, `primep(n)`, `num(e)`, `denom(e)`, `lhs(eq)`, `rhs(eq)` | the small ones |
| `plot2d(e, [x, a, b])`, `plot2d([e1, e2], [x, a, b], [y, lo, hi])` | a graph; any key returns |

What it can't do it leaves alone: `integrate(sin(x^2), x)` comes back
unchanged, as in Maxima. Polynomials of degree 3 and up are solved
exactly when they factor over the rationals, otherwise their real roots
come out as decimals. Factoring works for one variable and for
two-variable polynomials of a single degree (`x^2 - y^2`).

The parser is in `infix.c`; the algebra itself is in `cas.lisp`, written
in MOTHLISP (simplification after Joel Cohen's *Computer Algebra and
Symbolic Computation*), so you can read it and change it.

## The language

Type expressions at the prompt; input continues across lines until
the parentheses balance. Backspace edits, ESC throws away the input, and
ESC during a long computation interrupts it.

    (DEFINE SQUARE (LAMBDA (X) (* X X)))
    (SQUARE 12)                    ; 144
    (MAP SQUARE '(1 2 3))          ; (1 4 9)
    (LET ((A 1) (B 2)) (+ A B))    ; 3

Input is case-insensitive. Scope is lexical with closures, and calls in
tail position don't grow the stack, so loops can be written as recursion.

**Special forms:** `QUOTE` (or `'x`), `IF`, `COND`, `LAMBDA`, `DEFINE`,
`LET`, `PROGN`, `AND`, `OR`. `(LAMBDA ARGS ...)` takes any number of
arguments as a list.

**Lists:** `CAR CDR CONS LIST ATOM EQ NOT NUMBERP`, plus `NULL CADR
LENGTH APPEND REVERSE MAP NTH` (defined in Lisp at boot).

**Numbers:** three kinds, and arithmetic mixes them sensibly:

- whole numbers of any size: `(EXPT 2 200)`, a 100-digit factorial;
- exact fractions: `(/ 1 3)` is `1/3`, `(+ 1/3 1/6)` is `1/2`. Division
  is exact; `QUOTIENT`, `REM` and `MOD` divide whole numbers;
- decimals (64-bit floating point): `3.14`, `1.5e-7`, shown with 15
  significant digits.

Exact numbers stay exact; anything mixed with a decimal becomes a
decimal (`FLOAT` converts, `RATIONAL` goes back exactly).

`+ - * /`, `< > = <= >=` (any number of arguments), `QUOTIENT REM MOD
GCD ABS MIN MAX`, `FLOOR CEILING ROUND TRUNCATE` (to a whole number;
with two arguments they divide first), `NUMERATOR DENOMINATOR`, `SQRT`
(exact for perfect squares: `(SQRT 9/4)` is `3/2`), `ISQRT`, `EXPT`,
`EXP LOG SIN COS TAN ATAN` (`(LOG X B)` in base B, `(ATAN Y X)`), `PI`,
`RANDOM`, `INTEGERP RATIONALP FLOATP ZEROP`, and `EQUAL` to compare
lists. Bitwise `LOGAND LOGIOR LOGXOR` and `ASH` (shift left; a negative
count shifts right) work on whole numbers up to about a billion. Write
hex as `#xB8000`.

**Input/output:** `PRINT` (with newline), `PRINC` (without), `EMIT`
(character code), `KEY` (wait for a key and return its code; arrows and
other special keys return 256 + scancode), `KEYP` (is a key waiting?).
`(KEYTEST)` prints what the BIOS reports for each key until Esc, for
when a key misbehaves.

**Machine:** `PEEK addr` / `POKE addr byte` read and write any memory
byte, `IN port` / `OUT port byte` talk to I/O ports, `MODE n` sets the
BIOS video mode, `TICKS` is the BIOS clock (18.2 per second).

**System:** `SAVE` writes every definition into the file `saved.lisp`.
`(LOAD 'name.lisp)` runs a file (`(LOAD)` alone: `saved.lisp`), and a
loaded file may load others. `(DIR)` lists the files, `(FILES)` opens the
file browser. `DEFINED` lists your definitions, `ROOM` returns the
number of free cells, `EVAL` and `APPLY`.

## Hardware toys (already defined)

    (BEEP 440) (WAIT 18) (HUSH)    ; one second of A4 on the PC speaker
    (GRAPHICS)                     ; 320x200, 256 colours
    (PIXEL 160 100 15)             ; white dot in the middle
    (TEXT)                         ; back to text mode
    (LINE 0 0 319 199 4) (RECT 10 10 50 30 2) (GPRINT 20 50 (QUOTE HI) 15)

Things to try:

    ; write straight into text-mode video memory: a red-on-white A
    (POKE #xB8000 65) (POKE #xB8001 #x4F)

    ; fill the screen with a colour pattern
    (DEFINE ROW (LAMBDA (X Y) (IF (< X 320) (PROGN (PIXEL X Y (LOGXOR X Y)) (ROW (+ X 1) Y)))))
    (DEFINE ROWS (LAMBDA (Y) (IF (< Y 200) (PROGN (ROW 0 Y) (ROWS (+ Y 1))))))
    (GRAPHICS) (ROWS 0)

    ; a siren
    (DEFINE SIREN (LAMBDA (F) (IF (< F 1500) (PROGN (BEEP F) (WAIT 1) (SIREN (+ F 50))) (HUSH))))
    (SIREN 300)

`POKE` and `OUT` can write anywhere, including over MOTHLISP itself
(in the first 640 KB) or the heap (from 2 MB up). Crashing the machine is
part of the fun; a reboot fixes it, and saved definitions come back.

## How it works

- `boot.S`: the boot sector. Loads the kernel from the next 255 sectors.
- `entry.S`: enables memory above 1 MB (A20) and switches the CPU to
  32-bit protected mode. The BIOS only works in real mode, so
  `bios_call` drops back to real mode for each BIOS call (keyboard,
  video modes, disk, clock) and returns. Interrupts stay off in 32-bit
  mode: timer ticks and keys wait in the interrupt controller until the
  next BIOS call, which happens at least every 1024 evaluation steps.
- `pc.c`: the BIOS calls, keyboard layouts, colour palette, and a red
  crash screen if the CPU ever hits an exception.
- `gui.c`: the home menu, the file browser and the editor, drawn
  straight into VGA text memory with the CP437 box characters.
- `fs.c`: MothFS, the file system. A directory and a block map in two
  copies with sequence numbers and checksums, and 4 KB data blocks.
  `tools/fs_test.c` runs it through thousands of random operations
  with simulated power cuts.
- `num.c`: big whole numbers (arrays of 16-bit pieces, schoolbook long
  division) and the decimal maths, done by the x87 floating-point unit.
- `lisp.c`: the interpreter, written in plain C. The same file runs on
  Linux through `host.c`.
- `infix.c` reads and prints Math notation; `cas.lisp` is the algebra
  system, built in (without its comments) at startup.
- `term.c`: the Workbench console: a scrollback the screen is redrawn
  from, and the line editor. `hl.c`: syntax colours for Lisp, shared by
  the console and the editor.
- Memory: a 512K-cell heap with a mark-and-sweep garbage collector. The
  collector finds live objects by scanning the C stack conservatively.
- Disk layout (`config.h`): sector 0 boot, 1-255 kernel, 256 settings,
  264-311 file system metadata (two copies), 312-8503 file data.

## Limits

- A 1 MB C stack: non-tail recursion works to about 12,000 levels,
  deeper stops with "too deep". Tail calls are free.
- The BIOS keyboard buffer holds 15 keys, so typing far ahead of a
  long computation loses keys.
- `(SAVE)` writes at most 256 KB of definitions.
- No strings.
- Math: no complex-number arithmetic beyond `%i` powers, no
  matrices, and no integration of things like `%e^x*sin(x)` yet.

## Credits

- [SectorLISP](https://github.com/jart/sectorlisp) by Justine Tunney and
  contributors, the starting idea (no code is shared).
- The algebra follows Joel S. Cohen's *Computer Algebra and Symbolic
  Computation*; the commands and their names follow
  [Maxima](https://maxima.sourceforge.io/).
- Colours from [Gruvbox](https://github.com/morhetz/gruvbox) by Pavel
  Pertsev.

## License

MIT, see [LICENSE](LICENSE).
