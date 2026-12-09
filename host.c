/* host.c: run MOTHLISP as a Linux program, for testing.
   The "disk" is the file host-disk.img in the current directory, and
   PEEK/POKE touch a fake 1 MB memory instead of real hardware. The text
   screen is a fake too: Ctrl+P prints it. Arrow keys and friends arrive
   as terminal escape sequences (ESC [ A and so on). */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "plat.h"

int plat_echo = 0;              /* the terminal already echoes */
int plat_has_gui = 0;           /* no home menu at startup */
static u16 fake_screen[80 * 25];
static int cursor_x, cursor_y;
static u8 fake_mem[1 << 20];

void plat_putc(int c) { putchar(c); }

/* CP437 characters the GUI uses, shown as ASCII */
static int ascii(int c)
{
    switch (c) {
    case 0xC4: case 0xCD: return '-';
    case 0xB3: case 0xBA: return '|';
    case 0xDA: case 0xBF: case 0xC0: case 0xD9: return '+';
    case 0xDB: case 0xDC: case 0xDF: case 0xDD: case 0xDE: return '#';
    case 0xFA: return '.';
    case 0x10: return '>';
    case 0x18: return '^';
    case 0x19: return 'v';
    case 0x1E: return '^';
    case 0x1F: return 'v';
    case 0x04: return '*';
    case 0: return ' ';
    }
    return c < 32 || c > 126 ? '?' : c;
}

static void dump_screen(void)
{
    int x, y, end;
    printf("+--------------------------------------------------------------------------------+\n");
    for (y = 0; y < 25; y++) {
        putchar('|');
        for (x = 0; x < 80; x++) {
            int ch = fake_screen[y * 80 + x] & 0xFF;
            putchar(x == cursor_x && y == cursor_y ? '_' : ascii(ch));
        }
        end = printf("|\n");
        (void)end;
    }
    printf("+--------------------------------------------------------------------------------+\n");
}

static int raw_key(void)
{
    int c;
    fflush(stdout);
    c = getchar();
    if (c == EOF) { putchar('\n'); exit(0); }
    return c;
}

int plat_layout(void) { return 0; }

int plat_rawkey(void) { return plat_getkey(); }
int plat_scancodes(u8 *out) { (void)out; return 0; }

int plat_getkey(void)
{
    int c;
    for (;;) {
        c = raw_key();
        if (c == 16) { dump_screen(); continue; }          /* Ctrl+P */
        if (c == '\n') return 13;
        if (c == 127) return 8;
        if (c != 27) return c;
        c = getchar();
        if (c != '[') { if (c != EOF) ungetc(c, stdin); return 27; }
        switch (raw_key()) {
        case 'A': return K_UP;
        case 'B': return K_DOWN;
        case 'C': return K_RIGHT;
        case 'D': return K_LEFT;
        case 'H': return K_HOME;
        case 'F': return K_END;
        case '3': raw_key(); return K_DEL;
        case '5': raw_key(); return K_PGUP;
        case '6': raw_key(); return K_PGDN;
        }
    }
}

int plat_keyp(void) { return 0; }
int plat_break(void) { return 0; }

static FILE *disk(void)
{
    static FILE *f;
    if (!f) f = fopen("host-disk.img", "r+b");
    if (!f) f = fopen("host-disk.img", "w+b");
    return f;
}

/* Writes can be made to fail, to test crash safety: if the environment
   variable FAIL_WRITES_AFTER is n, every write after the n-th fails. */
static long writes, fail_after = -1;

int plat_disk_read(u32 lba, u32 n, u8 *buf)
{
    FILE *f = disk();
    size_t got;
    if (!f || fseek(f, (long)lba * 512, SEEK_SET)) return 1;
    got = fread(buf, 1, n * 512, f);
    while (got < n * 512) buf[got++] = 0;
    return 0;
}

int plat_disk_write(u32 lba, u32 n, const u8 *buf)
{
    FILE *f = disk();
    if (fail_after < 0 && getenv("FAIL_WRITES_AFTER")) fail_after = atol(getenv("FAIL_WRITES_AFTER"));
    if (getenv("WRITE_LOG")) fprintf(stderr, "write lba %u n %u\n", lba, n);
    if (fail_after >= 0 && writes++ >= fail_after) {
        /* a torn write: half of it reaches the disk, then the power dies */
        if (f && !fseek(f, (long)lba * 512, SEEK_SET)) { fwrite(buf, 1, n * 256, f); fflush(f); }
        return 1;
    }
    if (!f || fseek(f, (long)lba * 512, SEEK_SET)) return 1;
    if (fwrite(buf, 1, n * 512, f) != n * 512) return 1;
    return fflush(f) != 0;
}

u32 plat_peek(u32 a) { return fake_mem[a & 0xFFFFF]; }
void plat_poke(u32 a, u32 v) { fake_mem[a & 0xFFFFF] = v; }
const u8 *plat_font8(void) { return 0; }
u32 plat_in(u32 port) { (void)port; return 0; }
void plat_out(u32 port, u32 v) { (void)port; (void)v; }
void plat_mode(u32 m) { (void)m; }
u16 *plat_screen(void) { return fake_screen; }
void plat_cursor(int x, int y) { cursor_x = x; cursor_y = y; }

int plat_time(void)
{
    time_t t = time(0);
    struct tm *tm = localtime(&t);
    return tm->tm_hour * 100 + tm->tm_min;
}
u32 plat_date(void)
{
    time_t t = time(0);
    struct tm *tm = localtime(&t);
    return (tm->tm_year + 1900) * 10000 + (tm->tm_mon + 1) * 100 + tm->tm_mday;
}
u32 plat_ticks(void) { return (u32)(clock() * 182 / (CLOCKS_PER_SEC * 10)); }
uptr plat_stack_size(void) { return 4u << 20; }

u8 *plat_arena(void)
{
    u8 *m = malloc(ARENA_SIZE);
    if (!m) { perror("malloc"); exit(1); }
    return m;
}

int main(void)
{
    lisp_main();
    return 0;
}
