/* pc.c: MOTHLISP on bare metal. entry.S has put the CPU in 32-bit
   protected mode; the BIOS still does the keyboard, video modes, clock
   and disk (including USB sticks), through bios_call(), which drops back
   to real mode for each call.

   Memory map:
     0x0000-0x04FF  BIOS interrupt table and data
     0x0500-0x0523  register block for BIOS calls (entry.S)
     0x05F0-0x05FF  disk address packet for LBA disk calls
     0x0800-0x7BFF  real-mode stack, used only inside BIOS calls
     0x7C00-0x7DFF  boot sector
     0x7E00-...     this kernel (below 0x80000, build.sh checks)
     0x80000-0x87FFF disk bounce buffer (the BIOS needs it below 1 MB)
     0x100000-      C stack, 1 MB, grows down from 0x200000
     0x200000-      Lisp heap (ARENA_SIZE) */
#include "plat.h"

extern u8 boot_drive;           /* from entry.S */
int plat_echo = 1;
int plat_has_gui = 1;
static u32 spt = 18, heads = 2; /* disk geometry, replaced by the BIOS's */
#define BOUNCE ((u8 *)0x80000)
#define BOUNCE_SECTORS 64
#define DAP ((u8 *)0x5F0)
static int use_lba;             /* the BIOS has the LBA disk calls */

void *memcpy(void *d, const void *s, __SIZE_TYPE__ n)
{
    void *dd = d;
    __asm__ volatile("cld\n\trep movsb" : "+D"(dd), "+S"(s), "+c"(n) : : "memory");
    return d;
}

void *memset(void *d, int c, __SIZE_TYPE__ n)
{
    void *dd = d;
    __asm__ volatile("cld\n\trep stosb" : "+D"(dd), "+c"(n) : "a"(c) : "memory");
    return d;
}

/* ---------- BIOS calls ---------- */

struct bregs {
    u32 eax, ebx, ecx, edx, esi, edi, ebp;
    u16 ds, es;
    u32 eflags;
};
int bios_call(int n, struct bregs *r);  /* entry.S */
#define CARRY 1
#define ZERO  0x40

static struct bregs bios(int n, u32 ax, u32 bx, u32 cx, u32 dx)
{
    struct bregs r = {0};
    r.eax = ax; r.ebx = bx; r.ecx = cx; r.edx = dx;
    bios_call(n, &r);
    return r;
}

static void int10(u32 ax, u32 bx, u32 dx) { bios(0x10, ax, bx, 0, dx); }

static int int13(u32 *ax, u32 *bx, u32 *cx, u32 *dx)
{
    struct bregs r = bios(0x13, *ax, *bx, *cx, *dx);
    *ax = r.eax; *bx = r.ebx; *cx = r.ecx; *dx = r.edx;
    return r.eflags & CARRY;
}

static u32 int16(u32 ax, int *zf)
{
    struct bregs r = bios(0x16, ax, 0, 0, 0);
    if (zf) *zf = (r.eflags & ZERO) != 0;
    return r.eax & 0xFFFF;
}

/* ---------- interrupts ---------- */

extern u32 isr_table[32];
extern u8 idt[32 * 8];

void idt_init(void)
{
    int i;
    for (i = 0; i < 32; i++) {
        u32 a = isr_table[i];
        u8 *e = idt + i * 8;
        e[0] = a; e[1] = a >> 8;            /* handler address, low */
        e[2] = 0x08; e[3] = 0;              /* code segment */
        e[4] = 0; e[5] = 0x8E;              /* present, interrupt gate */
        e[6] = a >> 16; e[7] = a >> 24;     /* handler address, high */
    }
}

/* A CPU exception means a bug in MOTHLISP itself: show what happened
   on a red screen, straight in video memory, and stop. */
struct frame { u32 edi, esi, ebp, esp, ebx, edx, ecx, eax, vec, err, eip; };

static void crash_text(int x, int y, const char *s)
{
    volatile u16 *v = (u16 *)0xB8000 + y * 80 + x;
    while (*s) *v++ = (u8)*s++ | 0x4F00;
}

static void crash_hex(int x, int y, u32 n)
{
    char b[9];
    int i;
    for (i = 7; i >= 0; i--, n >>= 4) b[i] = "0123456789ABCDEF"[n & 15];
    b[8] = 0;
    crash_text(x, y, b);
}

void cpu_exception(struct frame *f)
{
    static const char *const names[20] = {
        "divide by zero", "debug", "NMI", "breakpoint", "overflow",
        "bound", "invalid instruction", "no FPU", "double fault",
        "FPU segment", "bad TSS", "segment missing", "stack fault",
        "general protection fault", "page fault", "?", "FPU error",
        "alignment", "machine check", "SIMD error" };
    volatile u16 *v = (u16 *)0xB8000;
    int i;
    for (i = 0; i < 80 * 25; i++) v[i] = 0x4F20;
    crash_text(2, 2, "MOTHLISP crashed: CPU exception");
    crash_text(2, 3, f->vec < 20 ? names[f->vec] : "?");
    crash_text(2, 5, "at");    crash_hex(10, 5, f->eip);
    crash_text(2, 6, "error"); crash_hex(10, 6, f->err);
    crash_text(2, 7, "eax");   crash_hex(10, 7, f->eax);
    crash_text(2, 8, "esp");   crash_hex(10, 8, f->esp);
    crash_text(2, 10, "Notes and definitions already saved are safe.");
    crash_text(2, 11, "Press Ctrl+Alt+Del or hold the power button to restart.");
    for (;;) __asm__ volatile("cli\n\thlt");
}

void plat_putc(int c)
{
    if (c == '\n') int10(0x0E0D, 0x0007, 0);
    int10(0x0E00 | (c & 0xFF), 0x0007, 0);
}

/* The BIOS translates keys as if every keyboard were US. Letters sit in
   the same places on a Latin American keyboard, so only the other keys
   are remapped, by scancode (their physical position): { plain, shift }.
   0xFF swallows the key: the accent keys, and the ones whose characters
   the screen font can't show here. */
static const u8 latam[0x57][2] = {
    [0x29] = {'|', 0xFF},
    [0x02] = {'1', '!'}, [0x03] = {'2', '"'}, [0x04] = {'3', '#'},
    [0x05] = {'4', '$'}, [0x06] = {'5', '%'}, [0x07] = {'6', '&'},
    [0x08] = {'7', '/'}, [0x09] = {'8', '('}, [0x0A] = {'9', ')'},
    [0x0B] = {'0', '='}, [0x0C] = {'\'', '?'}, [0x0D] = {0xFF, 0xFF},  /* ¿ ¡ */
    [0x1A] = {0xFF, 0xFF},                                       /* ´ ¨ */
    [0x1B] = {'+', '*'},
    [0x27] = {0xFF, 0xFF},                                       /* ñ */
    [0x28] = {'{', '['}, [0x2B] = {'}', ']'},
    [0x33] = {',', ';'}, [0x34] = {'.', ':'}, [0x35] = {'-', '_'},
    [0x56] = {'<', '>'},
};

/* AltGr (right Alt) arrives as Alt: no character, just the scancode */
static int altgr(u32 sc)
{
    switch (sc) {
    case 0x10: return '@';                  /* AltGr+Q */
    case 0x0C: case 0x82: return '\\';      /* AltGr+' */
    case 0x1B: return '~';                  /* AltGr++ */
    case 0x28: return '^';                  /* AltGr+{ */
    case 0x2B: return '`';                  /* AltGr+} */
    }
    return -1;
}

/* The settings sector: "MOTHCFG1", then the layout byte */
static u8 settings[512];
static int layout = KEYMAP_LATAM;

int plat_layout(void) { return layout; }

static void load_settings(void)
{
    const char *m = "MOTHCFG1";
    int i;
    if (plat_disk_read(SETTINGS_LBA, 1, settings)) return;
    for (i = 0; i < 8; i++) if (settings[i] != m[i]) return;
    layout = settings[8] & 1;
}

static void save_settings(void)
{
    const char *m = "MOTHCFG1";
    int i;
    for (i = 0; i < 512; i++) settings[i] = i < 8 ? m[i] : 0;
    settings[8] = layout;
    plat_disk_write(SETTINGS_LBA, 1, settings);
}

extern u8 int15_hook[], kbd_raw[16];
extern volatile u8 kbd_altgr, kbd_pos;
extern u16 old_int15[2];

/* Watch raw scancodes through the BIOS's INT 15h hook (see entry.S). */
static void hook_keyboard(void)
{
    volatile u16 *v = (volatile u16 *)(0x15 * 4);
    old_int15[0] = v[0];
    old_int15[1] = v[1];
    v[0] = (u16)(uptr)int15_hook;
    v[1] = 0;
}

/* the raw scancodes since the last call, oldest first */
int plat_scancodes(u8 *out)
{
    static u8 seen;
    int n = 0;
    while (seen != kbd_pos) { out[n++] = kbd_raw[seen]; seen = (seen + 1) & 15; }
    return n;
}

static int keycode(u32 ax)
{
    u32 al = ax & 0xFF, sc = (ax >> 8) & 0xFF;
    u8 shifts = *(volatile u8 *)0x417;      /* BIOS: bit 0-1 shift, 2 ctrl */
    if (al == 0 && sc == 0x3C) {            /* F2: switch layout */
        layout = !layout;
        save_settings();
        return K_F2;
    }
    if (!layout) goto plain;
    /* AltGr: the BIOS may report it as Alt (no character) or not at all,
       giving the plain letter; then its "right Alt held" flag still says */
    if ((al == 0 || (*(volatile u8 *)0x496 & 8) || kbd_altgr) && altgr(sc) >= 0)
        return altgr(sc);
    if (al != 0 && al != 0xE0 && !(shifts & 4) && sc < 0x57 && latam[sc][0]) {
        u8 c = latam[sc][(shifts & 3) ? 1 : 0];
        return c == 0xFF ? 0 : c;
    }
plain:
    return (al == 0 || al == 0xE0) ? 256 + (int)sc : (int)al;
}

int plat_getkey(void) { return keycode(int16(0x1000, 0)); }
int plat_rawkey(void) { return (int)(int16(0x1000, 0) & 0xFFFF); }

int plat_keyp(void)
{
    int zf;
    int16(0x1100, &zf);
    return !zf;
}

int plat_break(void)
{
    int zf;
    u32 ax = int16(0x1100, &zf);
    if (zf || (ax & 0xFF) != 27) return 0;
    int16(0x1000, 0);
    return 1;
}

/* One BIOS disk transfer of n sectors at lba, through BOUNCE.
   cmd: 2 read, 3 write. LBA calls (AH=42h/43h) move n sectors at once;
   the old CHS calls go one sector at a time. Three tries each. */
static int disk_io(u32 cmd, u32 lba, u32 n)
{
    u32 tries, i;
    if (use_lba) {
        for (tries = 0; tries < 3; tries++) {
            struct bregs r = {0};
            DAP[0] = 16; DAP[1] = 0;
            DAP[2] = n; DAP[3] = 0;
            DAP[4] = 0; DAP[5] = 0;                         /* offset */
            DAP[6] = ((u32)(uptr)BOUNCE >> 4) & 0xFF;       /* segment */
            DAP[7] = (u32)(uptr)BOUNCE >> 12;
            for (i = 0; i < 4; i++) { DAP[8 + i] = lba >> (8 * i); DAP[12 + i] = 0; }
            r.eax = (cmd + 0x40) << 8;                      /* write: AL = 0, no verify */
            r.edx = boot_drive;
            r.esi = (u32)(uptr)DAP;
            bios_call(0x13, &r);
            if (!(r.eflags & CARRY)) return 0;
            bios(0x13, 0, 0, 0, boot_drive);                /* reset, try again */
        }
        return 1;
    }
    for (i = 0; i < n; i++) {
        u32 t = spt * heads, s = lba + i, cyl = s / t, rem = s % t;
        u32 head = rem / spt, sec = rem % spt + 1;
        for (tries = 0; tries < 3; tries++) {
            struct bregs r = {0};
            r.eax = (cmd << 8) | 1;
            r.ebx = (i * 512) & 0xFFFF;
            r.es = ((u32)(uptr)BOUNCE >> 4) + ((i * 512) >> 16 << 12);
            r.ecx = ((cyl & 0xFF) << 8) | ((cyl >> 2) & 0xC0) | sec;
            r.edx = (head << 8) | boot_drive;
            bios_call(0x13, &r);
            if (!(r.eflags & CARRY)) break;
            bios(0x13, 0, 0, 0, boot_drive);
        }
        if (tries == 3) return 1;
    }
    return 0;
}

int plat_disk_read(u32 lba, u32 n, u8 *buf)
{
    while (n) {
        u32 k = n < BOUNCE_SECTORS ? n : BOUNCE_SECTORS;
        if (disk_io(2, lba, k)) return 1;
        memcpy(buf, BOUNCE, k * 512);
        lba += k; buf += k * 512; n -= k;
    }
    return 0;
}

int plat_disk_write(u32 lba, u32 n, const u8 *buf)
{
    while (n) {
        u32 k = n < BOUNCE_SECTORS ? n : BOUNCE_SECTORS;
        memcpy(BOUNCE, buf, k * 512);
        if (disk_io(3, lba, k)) return 1;
        lba += k; buf += k * 512; n -= k;
    }
    return 0;
}

u32 plat_peek(u32 a) { return *(volatile u8 *)(uptr)a; }
void plat_poke(u32 a, u32 v) { *(volatile u8 *)(uptr)a = v; }

/* the BIOS's 8x8 character shapes (characters 0-127), for graphics */
const u8 *plat_font8(void)
{
    static const u8 *font;
    if (!font) {
        struct bregs r = bios(0x10, 0x1130, 0x0300, 0, 0);
        font = (const u8 *)(uptr)((u32)r.es * 16 + (r.ebp & 0xFFFF));
    }
    return font;
}

u32 plat_in(u32 port)
{
    u8 v;
    __asm__ volatile("inb %w1, %0" : "=a"(v) : "Nd"((u16)port));
    return v;
}

void plat_out(u32 port, u32 v)
{
    __asm__ volatile("outb %0, %w1" : : "a"((u8)v), "Nd"((u16)port));
}

/* Wooden toys on paper: Gruvbox light for the paper, ink and paints,
   plus three tones of wood. Same order as the colour roles in gui.c. */
static const u8 palette[16][3] = {
    {0xfb, 0xf1, 0xc7},  /* BG         paper        */
    {0x45, 0x85, 0x88},  /* BLUE                    */
    {0x98, 0x97, 0x1a},  /* GREEN                   */
    {0x68, 0x9d, 0x6a},  /* AQUA                    */
    {0xcc, 0x24, 0x1d},  /* RED                     */
    {0xb1, 0x62, 0x86},  /* PURPLE                  */
    {0xd6, 0x5d, 0x0e},  /* ORANGE                  */
    {0x3c, 0x38, 0x36},  /* TEXT       brown ink    */
    {0xbd, 0xae, 0x93},  /* FRAME                   */
    {0xf0, 0xd3, 0x9b},  /* WOOD_LIGHT              */
    {0xeb, 0xdb, 0xb2},  /* TRACK                   */
    {0xd9, 0xa9, 0x65},  /* WOOD       honey        */
    {0x7c, 0x6f, 0x64},  /* DIM                     */
    {0xa8, 0x74, 0x3f},  /* WOOD_DARK               */
    {0xfa, 0xbd, 0x2f},  /* YELLOW                  */
    {0x28, 0x28, 0x28},  /* INK        darkest      */
};

static void moth_palette(void)
{
    u32 i;
    int10(0x1003, 0x0000, 0);              /* bit 7 = bright background, not blink */
    for (i = 0; i < 16; i++) {
        int10(0x1000, (i << 8) | i, 0);    /* colour i -> DAC entry i */
        plat_out(0x3C8, i);
        plat_out(0x3C9, palette[i][0] >> 2);   /* the DAC takes 6 bits */
        plat_out(0x3C9, palette[i][1] >> 2);
        plat_out(0x3C9, palette[i][2] >> 2);
    }
}

void plat_mode(u32 m)
{
    int10(m & 0xFF, 0, 0);
    if ((m & 0x7F) == 3) moth_palette();
}

/* Asking the BIOS (not just reading its counter) briefly turns
   interrupts on, so a timer tick waiting in the controller gets counted. */
u32 plat_ticks(void)
{
    struct bregs r = bios(0x1A, 0, 0, 0, 0);
    return (r.ecx & 0xFFFF) << 16 | (r.edx & 0xFFFF);
}
u16 *plat_screen(void) { return (u16 *)0xB8000; }

void plat_cursor(int x, int y)
{
    int10(0x0200, 0, ((u32)(y > 24 ? 25 : y) << 8) | (u32)x);
}

int plat_time(void)
{
    struct bregs r = bios(0x1A, 0x0200, 0, 0, 0);
    u32 cx = r.ecx;
    if (r.eflags & CARRY) return -1;
    /* BCD: CH = hours, CL = minutes */
    return ((cx >> 12) & 15) * 1000 + ((cx >> 8) & 15) * 100 +
           ((cx >> 4) & 15) * 10 + (cx & 15);
}
u32 plat_date(void)
{
    struct bregs r = bios(0x1A, 0x0400, 0, 0, 0);
    u32 c = r.ecx, d = r.edx;
    if ((r.eflags & CARRY) || !c) return 0;
#define BCD(x) ((((x) >> 4) & 15) * 10 + ((x) & 15))
    return (BCD(c >> 8) * 100 + BCD(c & 0xFF)) * 10000 + BCD(d >> 8) * 100 + BCD(d & 0xFF);
}

u8 *plat_arena(void) { return (u8 *)0x200000; }
uptr plat_stack_size(void) { return 0xF0000; }

static void say(const char *s) { while (*s) plat_putc(*s++); }

void kmain(void)
{
    u32 ax = 0x0800, bx = 0, cx = 0, dx = boot_drive;
    volatile u32 *lo = (u32 *)0x7D00, *hi = (u32 *)0x107D00;
    u32 saved = *lo;

    /* If the A20 line is off, 0x107D00 is the same memory as 0x7D00
       (in the old boot sector, no longer needed). */
    *lo = 0x12345678;
    *hi = 0x87654321;
    if (*lo != 0x12345678) {
        say("MOTHLISP: could not enable memory above 1 MB (A20)\n");
        for (;;) __asm__ volatile("hlt");
    }
    *lo = saved;

    if (!int13(&ax, &bx, &cx, &dx) && (cx & 0x3F)) {
        spt = cx & 0x3F;
        heads = ((dx >> 8) & 0xFF) + 1;
    }
    {   /* does the BIOS have the LBA disk calls (EDD)? */
        struct bregs r = bios(0x13, 0x4100, 0x55AA, 0, boot_drive);
        use_lba = !(r.eflags & CARRY) && (r.ebx & 0xFFFF) == 0xAA55 && (r.ecx & 1);
    }
    /* the FPU: no emulation, no task-switch trap, all exceptions masked */
    __asm__ volatile("movl %%cr0, %%eax\n\t"
                     "andl $~0xC, %%eax\n\t"
                     "orl $0x22, %%eax\n\t"
                     "movl %%eax, %%cr0\n\t"
                     "fninit" ::: "eax");
    load_settings();
    hook_keyboard();
    plat_mode(3);
    lisp_main();
}
