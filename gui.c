/* gui.c: MOTHLISP's text-mode desktop: the home menu, the file browser
   and the editor. Everything is drawn straight into the 80x25 text
   screen, using the CP437 characters built into every VGA card. Files
   live in MothFS (fs.c). */
#include "plat.h"
#include "ui.h"
#include "gui.h"
#include "fs.h"

#define TOP 2                   /* first text row in the editor */
#define ROWS 21                 /* text rows in the editor */

static int lm = 2, tw = 76;     /* left margin, text width: code has a gutter */
static int code;                /* editing a .lisp file */
static const int toys[6] = { RED, ORANGE, GREEN, AQUA, BLUE, PURPLE };
#define K_CTRL_S 19

const char *gui_run;            /* a file the user asked to run (F5) */

static u16 *scr;
static char *buf, *sector, *ubuf, *ybuf;
static u8 *hlbuf;                       /* syntax colours of buf */
static u32 *rows;
static u32 len, cur, nrows, top, goal;
static u32 ulen, ucur, ylen;            /* undo snapshot, yank register */
static int has_undo, yank_lines;
static char fname[FS_NAME_MAX + 1];     /* the file being edited */

void gui_init(u8 *mem)
{
    buf = (char *)mem;
    sector = buf + EDIT_MAX + 8;
    ubuf = sector + 512;
    ybuf = ubuf + EDIT_MAX + 8;
    rows = (u32 *)(ybuf + EDIT_MAX + 8);    /* up to one row per character */
    hlbuf = (u8 *)(rows + EDIT_MAX + 8);
}

/* ---------- drawing ---------- */

static void put(int x, int y, int ch, int a)
{
    if (x >= 0 && x < SW && y >= 0 && y < SH)
        scr[y * SW + x] = (u16)((a << 8) | (u8)ch);
}

static void fill(int x, int y, int w, int h, int a)
{
    int i, j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) put(x + i, y + j, ' ', a);
}

static int text(int x, int y, const char *s, int a)
{
    while (*s) put(x++, y, *s++, a);
    return x;
}

static int number(int x, int y, u32 n, int a)
{
    char b[11];
    int i = 0;
    do b[i++] = '0' + n % 10; while (n /= 10);
    while (i) put(x++, y, b[--i], a);
    return x;
}

static int str_is(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

static int number_width(u32 n) { int w = 1; while (n >= 10) { n /= 10; w++; } return w; }

/* "~Esc~ Back": the parts between tildes are drawn as keycaps */
static int keys(int x, int y, const char *s, int a, int ka)
{
    int k = 0;
    for (; *s; s++) {
        if (*s == '~') { k = !k; put(x++, y, ' ', ka); continue; }
        put(x++, y, *s, k ? ka : a);
    }
    return x;
}


static void box(int x, int y, int w, int h, int a)
{
    int i;
    put(x, y, 0xDA, a); put(x + w - 1, y, 0xBF, a);
    put(x, y + h - 1, 0xC0, a); put(x + w - 1, y + h - 1, 0xD9, a);
    for (i = 1; i < w - 1; i++) { put(x + i, y, 0xC4, a); put(x + i, y + h - 1, 0xC4, a); }
    for (i = 1; i < h - 1; i++) { put(x, y + i, 0xB3, a); put(x + w - 1, y + i, 0xB3, a); }
}

/* The wooden title bar and the key hints at the bottom. */
void gui_bars(const char *where, const char *hint)
{
    int x, t;
    scr = plat_screen();
    fill(0, 0, SW, 1, AT(WOOD, INK));
    put(1, 0, 0x04, AT(WOOD, RED));
    x = text(3, 0, "MOTHLISP OS", AT(WOOD, INK));
    if (where) {
        x = text(x, 0, "  \xFA  ", AT(WOOD, WOOD_DARK));
        text(x, 0, where, AT(WOOD, INK));
    }
    keys(SW - 12, 0, plat_layout() ? "~LA~" : "~US~", AT(WOOD, INK), AT(WOOD_DARK, BG));
    t = plat_time();
    if (t >= 0) {
        put(SW - 6, 0, '0' + t / 1000, AT(WOOD, INK));
        put(SW - 5, 0, '0' + t / 100 % 10, AT(WOOD, INK));
        put(SW - 4, 0, ':', AT(WOOD, WOOD_DARK));
        put(SW - 3, 0, '0' + t / 10 % 10, AT(WOOD, INK));
        put(SW - 2, 0, '0' + t % 10, AT(WOOD, INK));
    }
    fill(0, SH - 1, SW, 1, AT(WOOD, INK));
    keys(1, SH - 1, hint, AT(WOOD, INK), AT(WOOD_DARK, BG));
}

int gui_keys(int x, int y, const char *s)
{
    scr = plat_screen();
    return keys(x, y, s, AT(WOOD, INK), AT(WOOD_DARK, BG));
}

/* Title bar, empty body, and the key hints at the bottom. */
static void screen(const char *where, const char *hint)
{
    gui_bars(where, hint);
    fill(0, 1, SW, SH - 2, AT(BG, TEXT));
}

/* ---------- home ---------- */

/* The logo: a wooden toy die with an M carved into it. The front face
   has rounded corners, the top is lighter and the side darker. In the
   letter, # is a full block, b a lower half and t an upper half. */
static const char *const letter_m[5] = {
    "###b   b###",
    "## t#b#t ##",
    "##  t#t  ##",
    "##       ##",
    "##       ##",
};
#define DIE_W 17
#define DIE_H 7

static void draw_die(int x0, int y0)
{
    int x, y;
    for (x = 2; x < DIE_W + 1; x++) put(x0 + x, y0 - 1, ' ', AT(WOOD_LIGHT, WOOD_LIGHT));
    put(x0 + 1, y0 - 1, 0xDE, AT(BG, WOOD_LIGHT));             /* top face */
    put(x0 + DIE_W + 1, y0 - 1, 0xDD, AT(BG, WOOD_LIGHT));
    for (y = 0; y < DIE_H; y++) {                              /* side face */
        put(x0 + DIE_W, y0 + y, ' ', AT(WOOD_DARK, WOOD_DARK));
        if (y < DIE_H - 1) put(x0 + DIE_W + 1, y0 + y, 0xDD, AT(BG, WOOD_DARK));
    }
    fill(x0, y0, DIE_W, DIE_H, AT(WOOD, WOOD));                /* front face */
    put(x0, y0, 0xDC, AT(BG, WOOD));                           /* rounded corners */
    put(x0 + DIE_W - 1, y0, 0xDC, AT(WOOD_LIGHT, WOOD));
    put(x0, y0 + DIE_H - 1, 0xDF, AT(BG, WOOD));
    put(x0 + DIE_W - 1, y0 + DIE_H - 1, 0xDF, AT(WOOD_DARK, WOOD));
    for (y = 0; y < 5; y++)
        for (x = 0; x < 11; x++) {
            int c = letter_m[y][x];
            int ch = c == '#' ? 0xDB : c == 'b' ? 0xDC : c == 't' ? 0xDF : 0;
            if (ch) put(x0 + 3 + x, y0 + 1 + y, ch, AT(WOOD, RED));
        }
}

/* each letter painted a different colour, like wooden blocks */
static void painted(int y, const char *s)
{
    int n = 0, x, i = 0;
    while (s[n]) n++;
    for (x = (SW - n) / 2; *s; s++, x++)
        if (*s != ' ') put(x, y, *s, AT(BG, toys[i++ % 6]));
}

static void center(int y, const char *s, int a)
{
    int n = 0;
    while (s[n]) n++;
    text((SW - n) / 2, y, s, a);
}

int gui_home(void)
{
    static const char *const item[3] = { "Files", "Workbench", "Math" };
    static const char *const what[3] = { "notes and programs", "build things in Lisp",
                                         "algebra and calculus" };
    static int sel;
    int i, k;
    for (;;) {
        plat_cursor(0, SH);
        screen(0, "~j k~ Choose  ~Enter~ Open  ~F~ Files  ~W~ Workbench  ~M~ Math");
        draw_die((SW - DIE_W - 2) / 2, 3);
        painted(12, "M O T H L I S P   O S");
        center(13, "my lisp machine", AT(BG, DIM));
        center(22, plat_layout() ? "keyboard: Latin American  -  F2 switches to US"
                                 : "keyboard: US  -  F2 switches to Latin American", AT(BG, DIM));
        for (i = 0; i < 3; i++) {
            int y = 15 + i * 2, a = i == sel ? AT(YELLOW, INK) : AT(BG, TEXT);
            fill(20, y, 40, 1, a);
            put(22, y, i == sel ? 0x10 : ' ', a);
            text(24, y, item[i], a);
            text(36, y, what[i], i == sel ? a : AT(BG, DIM));
        }
        k = plat_getkey();
        if (k == K_DOWN || k == 'j') sel = (sel + 1) % 3;
        else if (k == K_UP || k == 'k') sel = (sel + 2) % 3;
        else if (k == 'f' || k == 'F' || k == 'n' || k == 'N') sel = 0, k = K_ENTER;
        else if (k == 'w' || k == 'W') sel = 1, k = K_ENTER;
        else if (k == 'm' || k == 'M') sel = 2, k = K_ENTER;
        if (k == K_ENTER || k == '\n') {
            if (sel) return sel;
            gui_files();
            if (gui_run) return 0;
        }
    }
}

/* ---------- editor ---------- */

/* A small vim. Normal mode moves and edits, insert mode types, and ':'
   runs commands. j/k move by screen rows, which suits wrapped prose. */

enum { M_NORMAL, M_INSERT, M_COMMAND, M_SEARCH };

static char cmd[64], pattern[64];
static u32 cmdlen, patlen;
static const char *msg;
static int msg_ok;              /* msg is good news: green, not red */
static int modified;

/* Split the text into screen rows, wrapping at spaces. rows[r] is the
   offset where row r starts. */
static void layout(void)
{
    u32 s = 0, i, space;
    nrows = 0;
    for (;;) {
        rows[nrows++] = s;
        space = (u32)-1;
        for (i = s; i < len && buf[i] != '\n' && i - s < (u32)tw; i++)
            if (buf[i] == ' ') space = i;
        if (i >= len) return;
        if (buf[i] == '\n') s = i + 1;
        else if (buf[i] == ' ') s = i + 1;
        else if (space != (u32)-1) s = space + 1;
        else s = i;
    }
}

static u32 row_of(u32 off)
{
    u32 lo = 0, hi = nrows - 1;
    while (lo < hi) {
        u32 mid = (lo + hi + 1) / 2;
        if (rows[mid] <= off) lo = mid; else hi = mid - 1;
    }
    return lo;
}

static u32 row_end(u32 r) { return r + 1 < nrows ? rows[r + 1] - 1 : len; }

/* move by screen rows, keeping the column we came from */
static void move_rows(int n)
{
    u32 r = row_of(cur);
    if (n < 0) r = (u32)-n < r ? r + n : 0;
    else r = r + n < nrows ? r + n : nrows - 1;
    cur = rows[r] + goal;
    if (cur > row_end(r)) cur = row_end(r);
}

/* ----- text positions ----- */

static u32 line_start(u32 o) { while (o > 0 && buf[o - 1] != '\n') o--; return o; }
static u32 line_end(u32 o) { while (o < len && buf[o] != '\n') o++; return o; }
static u32 next_line(u32 o) { o = line_end(o); return o < len ? o + 1 : len; }

static u32 first_nonblank(u32 o)
{
    o = line_start(o);
    while (o < len && buf[o] == ' ') o++;
    return o;
}

static u32 goto_line(u32 n)
{
    u32 o = 0;
    while (n-- > 1 && line_end(o) < len) o = next_line(o);
    return o;
}

static u32 line_number(u32 o)
{
    u32 i, n = 1;
    for (i = 0; i < o; i++) if (buf[i] == '\n') n++;
    return n;
}

/* 0 = blank, 1 = letters and digits, 2 = punctuation */
static int kind(u32 o)
{
    char c;
    if (o >= len) return 0;
    c = buf[o];
    if (c == ' ' || c == '\n') return 0;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_') return 1;
    return 2;
}

static u32 word_fwd(u32 o)
{
    int k = kind(o);
    if (k) while (o < len && kind(o) == k) o++;
    while (o < len && kind(o) == 0) o++;
    return o;
}

static u32 word_back(u32 o)
{
    int k;
    if (!o) return 0;
    o--;
    while (o > 0 && kind(o) == 0) o--;
    k = kind(o);
    while (o > 0 && k && kind(o - 1) == k) o--;
    return o;
}

static u32 word_end(u32 o)
{
    int k;
    if (o < len) o++;
    while (o < len && kind(o) == 0) o++;
    k = kind(o);
    while (o + 1 < len && k && kind(o + 1) == k) o++;
    return o;
}

/* ----- changing the text ----- */

static void snapshot(void)              /* remember the text for u */
{
    u32 i;
    for (i = 0; i < len; i++) ubuf[i] = buf[i];
    ulen = len;
    ucur = cur;
    has_undo = 1;
}

static void undo(void)                  /* swap with the snapshot: u again redoes */
{
    char *t;
    u32 n;
    if (!has_undo) { msg = "Nothing to undo"; return; }
    t = buf; buf = ubuf; ubuf = t;
    n = len; len = ulen; ulen = n;
    n = cur; cur = ucur; ucur = n;
    modified = 1;
}

static int insert_text(u32 at, const char *s, u32 n)
{
    u32 i;
    if (len + n > EDIT_MAX) { msg = "The file is too big for the editor."; return 0; }
    for (i = len; i > at; i--) buf[i - 1 + n] = buf[i - 1];
    for (i = 0; i < n; i++) buf[at + i] = s[i];
    len += n;
    modified = 1;
    return 1;
}

static void yank(u32 a, u32 b, int lines)
{
    u32 i, n = b - a;
    for (i = 0; i < n; i++) ybuf[i] = buf[a + i];
    if (lines && (!n || ybuf[n - 1] != '\n')) ybuf[n++] = '\n';
    ylen = n;
    yank_lines = lines;
}

static void remove_text(u32 a, u32 b)
{
    u32 i, n = b - a;
    if (!n) return;
    for (i = a; i + n < len; i++) buf[i] = buf[i + n];
    len -= n;
    cur = a <= len ? a : len;
    modified = 1;
}

/* the lines dd/yy/cc work on: count lines from the cursor's */
static void line_range(u32 count, u32 *a, u32 *b)
{
    u32 e = line_start(cur);
    *a = e;
    while (count--) {
        e = line_end(e);
        if (e >= len) break;
        e++;
    }
    *b = e;
}

static void delete_lines(u32 count)
{
    u32 a, b;
    line_range(count, &a, &b);
    yank(a, b, 1);
    if (b == len && a > 0 && (b == a || buf[b - 1] != '\n')) a--;   /* last line */
    remove_text(a, b);
    cur = first_nonblank(cur < len ? cur : line_start(len));
}

static void paste(int before)
{
    u32 at;
    if (!ylen) return;
    snapshot();
    if (!yank_lines) {
        at = (before || cur >= len || buf[cur] == '\n') ? cur : cur + 1;
        if (insert_text(at, ybuf, ylen)) cur = at + ylen - 1;
        return;
    }
    if (before) at = line_start(cur);
    else {
        at = line_end(cur);
        if (at < len) at++;
        else {                                      /* after the last line */
            if (!insert_text(len, "\n", 1)) return;
            insert_text(len, ybuf, ylen - 1);
            cur = first_nonblank(at + 1);
            return;
        }
    }
    if (insert_text(at, ybuf, ylen)) cur = first_nonblank(at);
}

/* ----- search ----- */

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int match_at(u32 o)
{
    u32 i;
    if (o + patlen > len) return 0;
    for (i = 0; i < patlen; i++)
        if (lower(buf[o + i]) != lower(pattern[i])) return 0;
    return 1;
}

static void search(int forward)
{
    u32 i, o = cur;
    if (!patlen) { msg = "No previous search"; return; }
    for (i = 0; i <= len; i++) {
        o = forward ? (o >= len ? 0 : o + 1) : (o == 0 ? len : o - 1);
        if (match_at(o)) { cur = o; return; }
    }
    msg = "Pattern not found";
}

/* ----- drawing ----- */

static void draw_editor(int mode, const char *pend)
{
    u32 r, i, line, col, cr, words = 0;
    int x, in = 0;
    screen(fname, "");
    if (modified) { x = text(19, 0, fname, AT(WOOD, INK)); text(x + 2, 0, " modified ", AT(ORANGE, BG)); }

    cr = row_of(cur);
    if (code) {                         /* colours, and the bracket under the cursor */
        int match = -1;
        if (cur < len && (buf[cur] == '(' || buf[cur] == ')')) match = cur;
        else if (mode == M_INSERT && cur > 0 && buf[cur - 1] == ')') match = cur - 1;
        hl_lisp(buf, len, hlbuf, 0, match);
    }
    line = nrows ? line_number(rows[top]) : 1;
    for (r = 0; r < ROWS && top + r < nrows; r++) {
        u32 s0 = rows[top + r], e = top + r + 1 < nrows ? rows[top + r + 1] : len;
        if (code && (s0 == 0 || buf[s0 - 1] == '\n')) {     /* line number */
            if (r > 0) line++;
            x = 4;
            for (i = line; x >= 1; i /= 10) { put(x--, TOP + r, '0' + i % 10, AT(BG, FRAME)); if (i < 10) break; }
        }
        for (i = s0, x = lm; i < e; i++)
            if (buf[i] != '\n') put(x++, TOP + r, buf[i], code ? hlbuf[i] : AT(BG, TEXT));
    }
    if (nrows > ROWS) {                              /* scroll position */
        int y = TOP + (int)(top * (ROWS - 1) / (nrows - ROWS));
        for (r = 0; r < ROWS; r++) put(SW - 1, TOP + r, 0xB3, AT(BG, FRAME));
        put(SW - 1, y, 0xDB, AT(BG, WOOD_DARK));
    }

    /* bottom bar: mode, then a message or hints; position on the right */
    if (mode == M_COMMAND || mode == M_SEARCH) {
        put(1, SH - 1, mode == M_COMMAND ? ':' : '/', AT(WOOD, RED));
        for (i = 0; i < cmdlen; i++) put(2 + i, SH - 1, cmd[i], AT(WOOD, INK));
        plat_cursor(2 + (int)cmdlen, SH - 1);
        return;
    }
    if (mode == M_INSERT) x = text(1, SH - 1, " INSERT ", AT(GREEN, BG));
    else x = text(1, SH - 1, " NORMAL ", AT(BLUE, BG));
    x += 2;
    if (msg) {                          /* red for trouble, green for results */
        int a = msg_ok ? AT(GREEN, BG) : AT(RED, BG), end = SW - 32;
        put(x - 1, SH - 1, ' ', a);
        for (i = 0; msg[i] && x < end; i++) put(x++, SH - 1, msg[i] == '\n' ? ' ' : msg[i], a);
        if (msg[i]) put(x - 1, SH - 1, 0xAF, a);     /* >> : there's more */
        put(x, SH - 1, ' ', a);
    }
    else if (mode == M_INSERT)
        keys(x, SH - 1, "~Esc~ stop writing", AT(WOOD, INK), AT(WOOD_DARK, BG));
    else if (code)
        keys(x, SH - 1, "~i~ write ~:w~ save ~^E~ eval ~F5~ run", AT(WOOD, INK), AT(WOOD_DARK, BG));
    else
        keys(x, SH - 1, "~i~ write  ~:w~ save  ~:q~ close",
             AT(WOOD, INK), AT(WOOD_DARK, BG));

    for (i = 0; i < len; i++) {
        int sp = buf[i] == ' ' || buf[i] == '\n';
        if (!sp && !in) words++;
        in = !sp;
    }
    line = line_number(cur);
    col = cur - line_start(cur) + 1;
    x = SW - 2 - 4 - number_width(line) - 6 - number_width(col) - 5 - number_width(words) - 6;
    text(x - 6, SH - 1, pend, AT(WOOD, BLUE));
    x = text(x, SH - 1, "Ln ", AT(WOOD, INK));
    x = number(x, SH - 1, line, AT(WOOD, INK));
    x = text(x, SH - 1, "  Col ", AT(WOOD, INK));
    x = number(x, SH - 1, col, AT(WOOD, INK));
    x = text(x, SH - 1, "  \xFA  ", AT(WOOD, WOOD_DARK));
    x = number(x, SH - 1, words, AT(WOOD, INK));
    text(x, SH - 1, " words", AT(WOOD, INK));
    plat_cursor(lm + (int)(cur - rows[cr]), TOP + (int)(cr - top));
}

/* ----- the editor loop ----- */

static const char *error_msg(int err)
{
    static char m[72];
    const char *e = fs_error(err);
    int i = 0;
    const char *p = "Not saved: ";
    while (*p) m[i++] = *p++;
    while (*e && i < 70) m[i++] = *e++;
    m[i] = 0;
    return m;
}

static int save(void)
{
    int err = fs_write(fname, buf, len);
    if (err) { msg = error_msg(err); return 0; }
    modified = 0;
    msg = "Saved.";
    return 1;
}

/* Runs a ':' command. Returns 1 if the editor should close. */
static int ex_command(void)
{
    char *c = cmd;
    u32 n = 0, i;
    cmd[cmdlen] = 0;
    while (*c == ' ') c++;
    if (*c >= '0' && *c <= '9') {
        while (*c >= '0' && *c <= '9') n = n * 10 + (*c++ - '0');
        cur = first_nonblank(goto_line(n));
        return 0;
    }
    for (i = 0; c[i] && c[i] != ' '; i++) ;
    if (c[i]) {                                     /* :w name saves a copy as name */
        char *arg = c + i + 1;
        u32 j;
        c[i] = 0;
        while (*arg == ' ') arg++;
        for (j = 0; arg[j] && arg[j] != ' '; j++) ;
        arg[j] = 0;
        if (*arg && (str_is(c, "w") || str_is(c, "wq"))) {
            if (!fs_valid_name(arg)) { msg = fs_error(FS_BAD_NAME); return 0; }
            for (j = 0; arg[j] && j < FS_NAME_MAX; j++) fname[j] = arg[j];
            fname[j] = 0;
            return save() && str_is(c, "wq");
        }
    }
    c[i] = 0;
    if (!c[0]) return 0;
    if (str_is(c, "w")) { save(); return 0; }
    if (str_is(c, "wq") || str_is(c, "x")) return save();
    if (str_is(c, "q!")) return 1;
    if (str_is(c, "q")) {
        if (!modified) return 1;
        msg = "Unsaved: :wq saves, :q! discards";
        return 0;
    }
    msg = "Unknown command";
    return 0;
}

/* Indentation for a new line at offset o: two past the innermost open
   bracket, or nothing at the top level. Brackets in comments count;
   that's rare enough. */
static u32 lisp_indent(u32 o)
{
    int depth = 0;
    u32 i = o, ls;
    while (i-- > 0) {
        if (buf[i] == ')') depth++;
        else if (buf[i] == '(' && depth-- == 0) {
            for (ls = i; ls > 0 && buf[ls - 1] != '\n'; ls--) ;
            return i - ls + 2;
        }
    }
    return 0;
}

/* Ctrl+E: evaluate the top-level form the cursor is in (or the one just
   before it) and show the result in the bottom bar. */
static void eval_form(void)
{
    static char res[200];
    u32 i, start = len, end = 0;
    for (i = 0; i < len; i++) {
        int p;
        if (buf[i] == ';') { while (i < len && buf[i] != '\n') i++; continue; }
        if (buf[i] != '(') continue;
        p = hl_partner(buf, len, i);
        if (p < 0) { msg = "This bracket is never closed."; return; }
        if (i <= cur) { start = i; end = (u32)p; }
        if (i > cur && start == len) { start = i; end = (u32)p; }
        if (i > cur) break;
        i = (u32)p;
    }
    if (start == len) { msg = "Nothing to evaluate here."; return; }
    msg_ok = !lisp_eval_capture(buf + start, end - start + 1, res, sizeof res);
    msg = res;
}

static void edit(const char *name)
{
    int mode = M_NORMAL, k, pending = 0, keep_goal, op_g = 0;
    u32 count = 0, n, r, a, b;
    char pend[8];

    msg = 0;
    modified = 0;
    has_undo = 0;
    {
        int f = fs_find(name), n;
        u32 j;
        for (j = 0; name[j] && j < FS_NAME_MAX; j++) fname[j] = name[j];
        fname[j] = 0;
        len = 0;
        if (f >= 0) {
            n = fs_read(f, buf, EDIT_MAX);
            if (n < 0) {
                msg = fs_size(f) > EDIT_MAX ? "This file is too big for the editor."
                                            : "Could not read this file!";
                return;
            }
            len = n;
        }
        if (!len) msg = "Empty file: press i to start writing";
    }
    code = hl_is_lisp_name(fname);
    lm = code ? 6 : 2;
    tw = code ? 72 : 76;
    cur = top = goal = 0;
    for (;;) {
        if (cur > len) cur = len;
        /* like vim, normal mode sits on the last character, not after it */
        if (mode == M_NORMAL && cur == line_end(cur) && cur > line_start(cur)) cur--;
        layout();
        r = row_of(cur);
        if (r < top) top = r;
        if (r >= top + ROWS) top = r - ROWS + 1;
        a = 0;
        if (count) { u32 c = count, d = 1; while (c / d >= 10) d *= 10;
                     for (; d; d /= 10) pend[a++] = '0' + count / d % 10; }
        if (pending) pend[a++] = pending;
        pend[a] = 0;
        draw_editor(mode, pend);
        msg = 0;
        msg_ok = 0;
        k = plat_getkey();

        if (k == K_CTRL_S) { save(); continue; }
        if (code && k == K_F5) {                    /* save, then run it in the Workbench */
            if (save()) { gui_run = fname; plat_cursor(0, SH); return; }
            continue;
        }
        if (code && k == CTRL('e') && mode != M_COMMAND && mode != M_SEARCH) {
            eval_form();
            continue;
        }

        if (mode == M_COMMAND || mode == M_SEARCH) {
            if (k == K_ESC) mode = M_NORMAL;
            else if (k == K_BKSP || k == 127) { if (cmdlen) cmdlen--; else mode = M_NORMAL; }
            else if (k == K_ENTER || k == '\n') {
                int was = mode;
                mode = M_NORMAL;
                if (was == M_COMMAND) {
                    if (ex_command()) { plat_cursor(0, SH); return; }
                } else {
                    for (patlen = 0; patlen < cmdlen; patlen++) pattern[patlen] = cmd[patlen];
                    search(1);
                }
                goal = cur - rows[row_of(cur)];
            } else if (k >= 32 && k < 127 && cmdlen < sizeof cmd - 1) cmd[cmdlen++] = k;
            continue;
        }

        if (mode == M_INSERT) {
            switch (k) {
            case K_ESC:
                mode = M_NORMAL;
                if (cur > 0 && buf[cur - 1] != '\n') cur--;
                break;
            case K_LEFT:  if (cur) cur--; break;
            case K_RIGHT: if (cur < len) cur++; break;
            case K_UP:    move_rows(-1); continue;
            case K_DOWN:  move_rows(1); continue;
            case K_HOME:  cur = line_start(cur); break;
            case K_END:   cur = line_end(cur); break;
            case K_BKSP: case 127:
                if (cur) { cur--; remove_text(cur, cur + 1); }
                break;
            case K_DEL:
                remove_text(cur, cur < len ? cur + 1 : cur);
                break;
            default:
                if ((k == K_ENTER || k == '\n') && code) {   /* new line, indented */
                    u32 in = lisp_indent(cur), j;
                    if (insert_text(cur, "\n", 1)) cur++;
                    for (j = 0; j < in; j++) if (insert_text(cur, " ", 1)) cur++;
                    break;
                }
                if (k == K_ENTER || k == '\n') k = '\n';
                else if (k == '\t') { if (insert_text(cur, "  ", 2)) cur += 2; break; }
                else if (k < 32 || k > 126) break;
                { char ch = k; if (insert_text(cur, &ch, 1)) cur++; }
            }
            layout();
            goal = cur - rows[row_of(cur)];
            continue;
        }

        /* ---- normal mode ---- */
        if (pending == 'r') {
            if (k >= 32 && k < 127 && cur < len && buf[cur] != '\n') {
                snapshot(); buf[cur] = k; modified = 1;
            }
            pending = 0; count = 0;
            continue;
        }
        if ((k >= '1' && k <= '9') || (k == '0' && count)) {
            if (count < 100000) count = count * 10 + (k - '0');
            continue;
        }
        n = count ? count : 1;
        keep_goal = 0;

        if (pending == 'g' || pending == 'Z') {
            int p = pending;
            pending = 0;
            if (p == 'g' && k == 'g') cur = first_nonblank(goto_line(n));
            if (p == 'Z' && k == 'Z') { if (!modified || save()) { plat_cursor(0, SH); return; } }
            if (p == 'Z' && k == 'Q') { plat_cursor(0, SH); return; }
            count = 0;
            goal = cur - rows[row_of(cur)];
            continue;
        }

        if (pending == 'd' || pending == 'c' || pending == 'y') {
            int op = pending;
            pending = 0;
            a = cur; b = cur;
            if (k == 'g' && !op_g) { op_g = 1; pending = op; continue; }   /* dgg ... */
            if (k == 'G' || (k == 'g' && op_g)) {    /* dG, dgg: whole lines to the end / start */
                op_g = 0;
                if (k == 'G') { a = line_start(cur); b = len; }
                else { a = 0; b = next_line(cur); }
                if (op != 'y') snapshot();
                if (op == 'c' && b > a && buf[b - 1] == '\n') b--;
                yank(a, b, 1);
                if (op == 'd' && b == len && a > 0) a--;    /* also the newline before */
                if (op != 'y') { remove_text(a, b); cur = line_start(a); }
                if (op == 'c') mode = M_INSERT;
                count = 0;
                goal = cur - rows[row_of(cur)];
                continue;
            }
            op_g = 0;
            if (k == op) {                           /* dd, cc, yy */
                if (op == 'y') { line_range(n, &a, &b); yank(a, b, 1); }
                else if (op == 'd') { snapshot(); delete_lines(n); }
                else {
                    snapshot();
                    line_range(n, &a, &b);
                    if (b > a && buf[b - 1] == '\n') b--;
                    yank(a, b, 1);
                    remove_text(a, b);
                    mode = M_INSERT;
                }
                count = 0;
                goal = cur - rows[row_of(cur)];
                continue;
            }
            if (k == 'w' || k == 'e') {
                while (n--) b = (op == 'c' || k == 'e') ? word_end(b) + 1 : word_fwd(b);
                if (b > len) b = len;
                if (line_end(a) < b) b = line_end(a);    /* stay on this line */
            } else if (k == 'b') { while (n--) a = word_back(a); }
            else if (k == '$') b = line_end(cur);
            else if (k == '0') a = line_start(cur);
            else { count = 0; continue; }
            if (op == 'y') yank(a, b, 0);
            else {
                snapshot();
                yank(a, b, 0);
                remove_text(a, b);
                if (op == 'c') mode = M_INSERT;
            }
            count = 0;
            goal = cur - rows[row_of(cur)];
            continue;
        }

        switch (k) {
        case 'h': case K_LEFT:
            while (n-- && cur > 0 && buf[cur - 1] != '\n') cur--;
            break;
        case 'l': case K_RIGHT:
            while (n-- && cur < len && buf[cur] != '\n') cur++;
            break;
        case 'j': case K_DOWN: move_rows((int)n); keep_goal = 1; break;
        case 'k': case K_UP:   move_rows(-(int)n); keep_goal = 1; break;
        case CTRL('d'): move_rows(ROWS / 2); keep_goal = 1; break;
        case CTRL('u'): move_rows(-ROWS / 2); keep_goal = 1; break;
        case CTRL('f'): case K_PGDN: move_rows(ROWS - 1); keep_goal = 1; break;
        case CTRL('b'): case K_PGUP: move_rows(-(ROWS - 1)); keep_goal = 1; break;
        case 'w': while (n--) cur = word_fwd(cur); break;
        case 'b': while (n--) cur = word_back(cur); break;
        case 'e': while (n--) cur = word_end(cur); if (cur > len) cur = len; break;
        case '0': case K_HOME: cur = line_start(cur); break;
        case '^': cur = first_nonblank(cur); break;
        case '$': case K_END: cur = line_end(cur); break;
        case '%': {                                 /* jump to the matching bracket */
            u32 o = cur;
            int p;
            while (o < len && buf[o] != '\n' && buf[o] != '(' && buf[o] != ')') o++;
            p = hl_partner(buf, len, o);
            if (p >= 0) cur = (u32)p;
            break;
        }
        case 'G': cur = first_nonblank(count ? goto_line(count) : line_start(len)); break;
        case 'g': case 'd': case 'c': case 'y': case 'r': case 'Z':
            pending = k;
            continue;                                /* keep the count */
        case 'x': case K_DEL:
            b = cur;
            while (n-- && b < len && buf[b] != '\n') b++;
            if (b > cur) { snapshot(); yank(cur, b, 0); remove_text(cur, b); }
            break;
        case 'X':
            a = cur;
            while (n-- && a > 0 && buf[a - 1] != '\n') a--;
            if (a < cur) { snapshot(); yank(a, cur, 0); remove_text(a, cur); }
            break;
        case 'D': case 'C':
            snapshot();
            yank(cur, line_end(cur), 0);
            remove_text(cur, line_end(cur));
            if (k == 'C') mode = M_INSERT;
            break;
        case 'J':
            snapshot();
            while (n--) {
                b = line_end(cur);
                if (b >= len) break;
                buf[b] = ' ';
                cur = b;
                modified = 1;
            }
            break;
        case 'p': paste(0); break;
        case 'P': paste(1); break;
        case 'u': undo(); break;
        case 'i': snapshot(); mode = M_INSERT; break;
        case 'a':
            snapshot();
            if (cur < len && buf[cur] != '\n') cur++;
            mode = M_INSERT;
            break;
        case 'I': snapshot(); cur = first_nonblank(cur); mode = M_INSERT; break;
        case 'A': snapshot(); cur = line_end(cur); mode = M_INSERT; break;
        case 'o':
            snapshot();
            b = line_end(cur);
            if (insert_text(b, "\n", 1)) { cur = b + 1; mode = M_INSERT; }
            break;
        case 'O':
            snapshot();
            a = line_start(cur);
            if (insert_text(a, "\n", 1)) { cur = a; mode = M_INSERT; }
            break;
        case ':': mode = M_COMMAND; cmdlen = 0; break;
        case '/': mode = M_SEARCH; cmdlen = 0; break;
        case 'n': search(1); break;
        case 'N': search(0); break;
        }
        count = 0;
        if (!keep_goal) { layout(); goal = cur - rows[row_of(cur)]; }
    }
}

/* ---------- file browser ---------- */

static int draw_size(int x, int y, u32 n, int a)
{
    if (n < 1000) { x = number(x, y, n, a); return text(x, y, " B", a); }
    if (n < 1000000) {
        x = number(x, y, n / 1000, a);
        put(x++, y, '.', a);
        x = number(x, y, n / 100 % 10, a);
        return text(x, y, " KB", a);
    }
    x = number(x, y, n / 1000000, a);
    put(x++, y, '.', a);
    x = number(x, y, n / 100000 % 10, a);
    return text(x, y, " MB", a);
}

static void two(int x, int y, u32 n, int a)
{
    put(x, y, '0' + n / 10 % 10, a);
    put(x + 1, y, '0' + n % 10, a);
}

static void draw_date(int x, int y, u32 date, u32 time, int a)
{
    if (!date) return;
    number(x, y, date / 10000, a);
    put(x + 4, y, '-', a); two(x + 5, y, date / 100, a);
    put(x + 7, y, '-', a); two(x + 8, y, date, a);
    two(x + 11, y, time / 100, a);
    put(x + 13, y, ':', a); two(x + 14, y, time, a);
}

/* A one-line text field in the bottom bar. Returns 0 if cancelled. */
static int ask(const char *question, char *answer, u32 max)
{
    u32 n = 0, i;
    int k, x;
    while (answer[n]) n++;
    for (;;) {
        fill(0, SH - 1, SW, 1, AT(WOOD, INK));
        x = text(1, SH - 1, question, AT(WOOD, INK)) + 1;
        fill(x, SH - 1, (int)max + 1, 1, AT(BG, TEXT));
        for (i = 0; i < n; i++) put(x + (int)i, SH - 1, answer[i], AT(BG, TEXT));
        keys(x + (int)max + 3, SH - 1, "~Enter~ OK  ~Esc~ Cancel", AT(WOOD, INK), AT(WOOD_DARK, BG));
        plat_cursor(x + (int)n, SH - 1);
        k = plat_getkey();
        if (k == K_ESC) { plat_cursor(0, SH); return 0; }
        if (k == K_ENTER || k == '\n') { plat_cursor(0, SH); return n > 0; }
        if ((k == K_BKSP || k == 127) && n) n--;
        else if (k > 32 && k < 127 && n < max) answer[n++] = k;
        answer[n] = 0;
    }
}

void gui_files(void)
{
    static int order[FS_FILES];
    const int list_top = 4, list_rows = 17;
    int sel = 0, scroll = 0, i, k, n, confirm = 0, prev = 0;
    const char *note = 0;
    char name[FS_NAME_MAX + 1];
    for (;;) {
        n = fs_list(order);
        if (sel >= n) sel = n ? n - 1 : 0;
        plat_cursor(0, SH);
        screen("Files", confirm
            ? "Delete this file?  ~y~ Yes  ~n~ No"
            : "~j k~ Choose ~Enter~ Open ~F5~ Run ~n~ New ~r~ Rename ~dd~ Delete ~q~ Back");
        box(1, 1, SW - 2, SH - 2, AT(BG, FRAME));
        text(4, 1, " Files ", AT(BG, RED));
        {   /* free space, top right of the box */
            int x = text(SW - 20, 1, " ", AT(BG, DIM));
            x = draw_size(x, 1, fs_free(), AT(BG, DIM));
            text(x, 1, " free ", AT(BG, DIM));
        }
        text(4, 2, "name", AT(BG, DIM));
        text(SW - 34, 2, "size", AT(BG, DIM));
        text(SW - 22, 2, "changed", AT(BG, DIM));
        if (note) { text(4, SH - 3, note, AT(BG, RED)); note = 0; }
        if (!n) text(4, list_top + 1, "No files yet. Press n to make one.", AT(BG, DIM));
        if (sel < scroll) scroll = sel;
        if (sel >= scroll + list_rows) scroll = sel - list_rows + 1;
        for (i = 0; i < list_rows && scroll + i < n; i++) {
            int s = scroll + i, f = order[s], y = list_top + i, on = s == sel;
            int a = on ? AT(YELLOW, INK) : AT(BG, TEXT);
            int dim = on ? a : AT(BG, DIM);
            int mark = on ? a : AT(BG, toys[s % 6]);
            fill(3, y, SW - 6, 1, a);
            put(4, y, 0xFE, mark);
            text(6, y, fs_name(f), a);
            draw_size(SW - 34, y, fs_size(f), dim);
            draw_date(SW - 22, y, fs_date(f), fs_time(f), dim);
        }
        if (scroll > 0) put(SW - 3, list_top, 0x1E, AT(BG, FRAME));
        if (scroll + list_rows < n) put(SW - 3, list_top + list_rows - 1, 0x1F, AT(BG, FRAME));

        k = plat_getkey();
        if (confirm) {
            if (k == 'y' || k == 'Y') {
                int err = fs_delete(fs_name(order[sel]));
                if (err) note = fs_error(err);
            }
            confirm = 0;
            continue;
        }
        switch (k) {
        case 'k': case K_UP:   if (sel > 0) sel--; break;
        case 'j': case K_DOWN: if (sel < n - 1) sel++; break;
        case CTRL('b'): case CTRL('u'): case K_PGUP:
            sel = sel > list_rows ? sel - list_rows : 0; break;
        case CTRL('f'): case CTRL('d'): case K_PGDN:
            sel = sel + list_rows < n ? sel + list_rows : n - 1; break;
        case 'g': if (prev == 'g') { sel = 0; k = 0; } break;
        case K_HOME: sel = 0; break;
        case 'G': case K_END: sel = n - 1; break;
        case 'd': if (prev != 'd') break; k = 0;     /* dd */ /* fall through */
        case 'x': case K_DEL: if (n) confirm = 1; break;
        case 'n': case 'a': case 'o':
            name[0] = 0;
            if (!ask("New file name:", name, FS_NAME_MAX)) break;
            if (!fs_valid_name(name)) { note = fs_error(FS_BAD_NAME); break; }
            edit(name);
            if (gui_run) return;
            n = fs_list(order);
            for (i = 0; i < n; i++) if (fs_same_name(fs_name(order[i]), name)) sel = i;
            break;
        case 'r':
            if (!n) break;
            for (i = 0; (name[i] = fs_name(order[sel])[i]); i++) ;
            if (ask("Rename to:", name, FS_NAME_MAX)) {
                int err = fs_rename(fs_name(order[sel]), name);
                if (err) note = fs_error(err);
            }
            break;
        case 'l': case K_ENTER: case '\n':
            if (!n) break;
            for (i = 0; (name[i] = fs_name(order[sel])[i]); i++) ;
            edit(name);
            if (gui_run) return;
            break;
        case K_F5:                                  /* run a program */
            if (!n || !hl_is_lisp_name(fs_name(order[sel]))) break;
            for (i = 0; (fname[i] = fs_name(order[sel])[i]); i++) ;
            gui_run = fname;
            return;
        case 'q': case 'h': case K_ESC: return;
        }
        prev = k;
    }
}

void gui_edit(const char *name)
{
    edit(name);
}
