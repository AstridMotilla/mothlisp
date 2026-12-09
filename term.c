/* term.c: the Workbench console on the real screen.

   Everything printed goes into a scrollback of TERM_LINES lines, so the
   console can be redrawn after graphics mode or a visit to the file
   browser, and scrolled back with PgUp. Input is edited in place with
   syntax colours, history and Tab completion. */
#include "plat.h"
#include "ui.h"
#include "term.h"

#define COLS     SW
#define VIEW     (SH - 2)              /* rows between the two bars */
#define HIST     48
#define HISTLEN  2048

static u16 *lines;                      /* TERM_LINES * COLS cells, a ring */
static u32 last, cx;                    /* line being written, column */
static u32 back;                        /* lines scrolled back from the end */
static int attr = AT(BG, TEXT);
static int hidden;                      /* 0 shown, 1 hidden, 2 graphics mode */
static char *hist;                      /* HIST entries of HISTLEN */
static u32 nhist;
static u8 *hl;                          /* colours for the input being edited */
static char *in;                        /* the input being edited */
static u32 ilen, icur, imax;
static u32 sline, scol;                 /* where the input starts */
static int done;                        /* input submitted: no bracket marks */

static const char lisp_hint[] =
    "~F3~ Math ~Tab~ complete ~Up~ history ~PgUp~ scroll ~Esc~ clear ~F1~ menu";
static const char math_hint[] =
    "~F3~ Lisp ~Tab~ complete ~Up~ history ~PgUp~ scroll ~Esc~ clear ~F1~ menu";
static int math;                        /* maths mode */
static char mprompt[16];
#define hint (math ? math_hint : lisp_hint)
#define TITLE (math ? "Math" : "Workbench")

void term_math(int on, const char *p)
{
    u32 i;
    math = on;
    for (i = 0; p && p[i] && i < sizeof mprompt - 1; i++) mprompt[i] = p[i];
    mprompt[i] = 0;
}

void term_init(u8 *mem)
{
    lines = (u16 *)mem;            mem += TERM_LINES * COLS * 2;
    hist = (char *)mem;            mem += HIST * HISTLEN;
    hl = mem;
    last = cx = 0;
    term_clear();
}

static u16 *row(u32 l) { return lines + (l % TERM_LINES) * COLS; }

static void blank(u32 l)
{
    u32 i;
    u16 *r = row(l);
    for (i = 0; i < COLS; i++) r[i] = ' ' | AT(BG, TEXT) << 8;
}

void term_clear(void)
{
    u32 i;
    for (i = 0; i < VIEW; i++) blank(last + i);
    cx = 0;
    back = 0;
}

static void prompt(void)                 /* "> " or "(%i1) " at the start of a fresh line */
{
    sline = last;
    if (math) {
        u32 i;
        for (i = 0; mprompt[i]; i++) row(last)[i] = (u8)mprompt[i] | AT(BG, AQUA) << 8;
        scol = cx = i;
        return;
    }
    row(last)[0] = 0x10 | AT(BG, RED) << 8;
    row(last)[1] = ' ' | AT(BG, TEXT) << 8;
    scol = cx = 2;
}

/* first line of the view on screen */
static u32 view_top(void)
{
    u32 top = last + 1 > VIEW ? last + 1 - VIEW : 0;
    return top > back ? top - back : 0;
}

static void draw_view(void)
{
    u16 *s = plat_screen();
    u32 top = view_top(), r, i;
    if (hidden) return;
    for (r = 0; r < VIEW; r++) {
        u16 *src = row(top + r), *dst = s + (1 + r) * COLS;
        int old = top + r + TERM_LINES <= last;     /* fell out of the ring */
        for (i = 0; i < COLS; i++)
            dst[i] = (top + r > last || old) ? (' ' | AT(BG, TEXT) << 8) : src[i];
    }
    if (back) {                                  /* a marker while scrolled back */
        static const char m[] = " scrolled back - any key returns ";
        u16 *d = s + VIEW * COLS + COLS - sizeof m;
        for (i = 0; m[i]; i++) d[i] = (u8)m[i] | AT(YELLOW, INK) << 8;
    }
}

void term_redraw(void)
{
    hidden = 0;
    gui_bars(TITLE, hint);
    draw_view();
}

void term_hide(int how) { hidden = how; }

void term_attr(int a) { attr = a; }

static void newline(void)
{
    last++;
    cx = 0;
    blank(last);
    draw_view();
}

void term_putc(int c)
{
    if (hidden == 2) plat_putc(c);       /* graphics mode: the BIOS draws it */
    if (c == '\n') { newline(); return; }
    if (c == '\r') return;
    if (c == '\t') c = ' ';
    if (cx >= COLS) newline();
    row(last)[cx] = (u8)c | attr << 8;
    if (!hidden && !back) {
        u32 top = view_top();
        plat_screen()[(1 + last - top) * COLS + cx] = (u8)c | attr << 8;
    }
    cx++;
}

/* ---------- reading a line ---------- */


static int balanced(void)
{
    int depth = 0, any = 0;
    u32 i;
    for (i = 0; i < ilen; i++) {
        char c = in[i];
        if (c == ';' && !math) { while (i < ilen && in[i] != '\n') i++; continue; }
        if (c == '"') { for (i++; i < ilen && in[i] != '"'; i++) ; continue; }
        if (c == '(' || (math && c == '[')) depth++;
        else if (c == ')' || (math && c == ']')) depth--;
        if (c != ' ' && c != '\n') any = 1;
    }
    return !any || depth <= 0;
}

/* column to indent a new line to: two past the innermost open ( */
static u32 indent(void)
{
    int depth = 0;
    u32 i = icur, ls;
    while (i-- > 0) {
        if (in[i] == ')' || in[i] == ']') depth++;
        else if ((in[i] == '(' || in[i] == '[') && depth-- == 0) {
            for (ls = i; ls > 0 && in[ls - 1] != '\n'; ls--) ;
            return i - ls + 2;
        }
    }
    return 0;
}

static void insert(const char *s, u32 n)
{
    u32 i;
    if (ilen + n >= imax) return;
    for (i = ilen; i > icur; i--) in[i - 1 + n] = in[i - 1];
    for (i = 0; i < n; i++) in[icur + i] = s[i];
    ilen += n;
    icur += n;
}

static void erase(u32 at, u32 n)
{
    u32 i;
    if (at + n > ilen) n = ilen - at;
    for (i = at; i + n < ilen; i++) in[i] = in[i + n];
    ilen -= n;
    if (icur > at) icur = icur > at + n ? icur - n : at;
}

/* Rewrite the input after the prompt, in colour, and place the cursor. */
static void render(void)
{
    u32 i, l, curl = 0, curc = 0, top;
    int match = -1;
    if (done) ;
    else if (icur > 0 && (in[icur - 1] == ')' || (math && in[icur - 1] == ']'))) match = icur - 1;
    else if (icur < ilen && (in[icur] == '(' || (math && in[icur] == '['))) match = icur;
    if (math) hl_math(in, ilen, hl, match);
    else hl_lisp(in, ilen, hl, 0, match);
    for (l = sline + 1; l <= last; l++) blank(l);
    for (i = scol; i < COLS; i++) row(sline)[i] = ' ' | AT(BG, TEXT) << 8;
    last = sline;
    cx = scol;
    for (i = 0; i <= ilen; i++) {
        if (i == icur) { curl = last; curc = cx; }
        if (i == ilen) break;
        if (in[i] == '\n') {
            last++; cx = 0; blank(last);
            row(last)[0] = ' ' | AT(BG, TEXT) << 8;
            cx = 2;                                  /* continuation indent */
            continue;
        }
        if (cx >= COLS) { last++; cx = 0; blank(last); }
        row(last)[cx++] = (u8)in[i] | hl[i] << 8;
    }
    if (curc >= COLS) { curl++; curc = 0; }
    draw_view();
    top = view_top();
    if (back) plat_cursor(0, SH);                 /* scrolled back: no cursor */
    else plat_cursor((int)curc, 1 + (int)(curl - top));
}

/* Tab: complete the word before the cursor from the defined names. */
static void complete(void)
{
    char add[64], list[160];
    u32 s = icur, n;
    while (s > 0 && in[s - 1] != ' ' && in[s - 1] != '(' && in[s - 1] != '\n' &&
           in[s - 1] != '\'' && in[s - 1] != ')' &&
           !(math && !((in[s - 1] >= 'a' && in[s - 1] <= 'z') || (in[s - 1] >= 'A' && in[s - 1] <= 'Z') ||
                       (in[s - 1] >= '0' && in[s - 1] <= '9') || in[s - 1] == '_' || in[s - 1] == '%'))) s--;
    if (s == icur) return;
    n = lisp_complete(in + s, icur - s, add, sizeof add, list, sizeof list);
    if (add[0]) { u32 k = 0; while (add[k]) k++; insert(add, k); }
    if (n > 1 && !add[0]) {                       /* show the choices */
        u32 i;
        render();
        newline();
        attr = AT(BG, DIM);
        for (i = 0; list[i]; i++) term_putc(list[i]);
        attr = AT(BG, TEXT);
        newline();
        prompt();
    }
}

static void recall(u32 k)                         /* history entry k from the end */
{
    const char *h = hist + ((nhist - k) % HIST) * HISTLEN;
    ilen = 0;
    while (h[ilen] && ilen < imax - 1) { in[ilen] = h[ilen]; ilen++; }
    icur = ilen;
}

int term_read(char *line, u32 max)
{
    u32 hpos = 0;
    int k;
    static char draft[HISTLEN];
    in = line;
    imax = max - 1;
    ilen = icur = 0;
    if (cx > 0) newline();
    prompt();
    for (;;) {
        render();
        k = plat_getkey();
        if (back && k != K_PGUP && k != K_PGDN) { back = 0; draw_view(); }
        switch (k) {
        case K_ENTER: case '\n':
            if (!balanced()) {
                u32 n = indent(), i;
                insert("\n", 1);
                for (i = 0; i < n; i++) insert(" ", 1);
                break;
            }
            icur = ilen;
            done = 1;
            render();
            done = 0;
            if (ilen) {                                   /* remember it */
                char *h = hist + (nhist % HIST) * HISTLEN;
                const char *prev = hist + ((nhist + HIST - 1) % HIST) * HISTLEN;
                u32 i, same = nhist > 0;
                for (i = 0; i < ilen && i < HISTLEN - 1; i++) if (prev[i] != in[i]) same = 0;
                if (prev[i]) same = 0;
                if (!same) {
                    for (i = 0; i < ilen && i < HISTLEN - 1; i++) h[i] = in[i];
                    h[i] = 0;
                    nhist++;
                }
            }
            in[ilen++] = '\n';
            in[ilen] = 0;
            plat_cursor(0, SH);
            newline();
            return 0;
        case K_BKSP: case 127: if (icur) erase(icur - 1, 1); break;
        case K_DEL: erase(icur, 1); break;
        case K_LEFT: if (icur) icur--; break;
        case K_RIGHT: if (icur < ilen) icur++; break;
        case K_HOME: case CTRL('a'): while (icur > 0 && in[icur - 1] != '\n') icur--; break;
        case K_END: case CTRL('e'): while (icur < ilen && in[icur] != '\n') icur++; break;
        case K_UP:
            if (hpos < nhist && hpos < HIST) {
                if (hpos == 0) { u32 i; for (i = 0; i < ilen && i < HISTLEN - 1; i++) draft[i] = in[i]; draft[i] = 0; }
                recall(++hpos);
            }
            break;
        case K_DOWN:
            if (hpos > 1) recall(--hpos);
            else if (hpos == 1) {
                hpos = 0;
                for (ilen = 0; draft[ilen]; ilen++) in[ilen] = draft[ilen];
                icur = ilen;
            }
            break;
        case K_TAB: complete(); break;
        case K_ESC: ilen = icur = 0; hpos = 0; break;
        case K_PGUP: back += VIEW - 2; if (back > last) back = last; draw_view(); continue;
        case K_PGDN: back = back > VIEW - 2 ? back - VIEW + 2 : 0; draw_view(); continue;
        case CTRL('l'):                                   /* clear the screen */
            { u32 i; for (i = 1; i <= VIEW; i++) blank(last + i); }
            last += VIEW;
            prompt();
            break;
        case K_F1: case K_F3:
            plat_cursor(0, SH);
            newline();
            return k;
        case K_F2: gui_bars(TITLE, hint); break;   /* layout switched */
        default:
            if (k >= 32 && k < 127) { char c = k; insert(&c, 1); }
        }
    }
}
