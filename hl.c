/* hl.c: syntax colours for Lisp, shared by the editor and the Workbench.

   Parentheses are painted by depth like a stack of toy blocks, special
   forms are red, numbers and T/NIL purple, quotes aqua, comments dim.
   A ")" with nothing to close is white on red. */
#include "plat.h"
#include "ui.h"

static const int paints[6] = { RED, ORANGE, GREEN, AQUA, BLUE, PURPLE };

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int delim(int c)
{
    return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '(' ||
           c == ')' || c == '\'' || c == ';' || c == '"';
}

/* is s[0..n) one of the words in the space-separated list? */
static int word_in(const char *s, unsigned n, const char *list)
{
    while (*list) {
        unsigned i = 0;
        while (i < n && list[i] && list[i] != ' ' && lower(list[i]) == lower(s[i])) i++;
        if (i == n && (!list[i] || list[i] == ' ')) return 1;
        while (*list && *list != ' ') list++;
        while (*list == ' ') list++;
    }
    return 0;
}

static const char specials[] =
    "define lambda if cond let progn and or quote";

int hl_lisp(const char *s, unsigned n, unsigned char *a, int depth, int match)
{
    unsigned i = 0, j;
    int partner = match >= 0 ? hl_partner(s, n, (unsigned)match) : -1;
    while (i < n) {
        char c = s[i];
        if (c == ';') {                               /* comment to end of line */
            while (i < n && s[i] != '\n') a[i++] = AT(BG, DIM);
        } else if (c == '"') {                        /* string */
            a[i++] = AT(BG, GREEN);
            while (i < n && s[i] != '"') {
                if (s[i] == '\\' && i + 1 < n) a[i++] = AT(BG, GREEN);
                a[i++] = AT(BG, GREEN);
            }
            if (i < n) a[i++] = AT(BG, GREEN);
        } else if (c == '(') {
            a[i++] = AT(BG, paints[depth % 6]);
            depth++;
        } else if (c == ')') {
            if (depth > 0) { depth--; a[i++] = AT(BG, paints[depth % 6]); }
            else a[i++] = AT(RED, BG);                /* nothing to close */
        } else if (c == '\'') {
            a[i++] = AT(BG, AQUA);
        } else if (delim(c)) {
            a[i++] = AT(BG, TEXT);
        } else {                                      /* a word */
            int col = TEXT, num = 1;
            j = i;
            while (j < n && !delim(s[j])) j++;
            for (unsigned k = i; k < j; k++)
                if (!((s[k] >= '0' && s[k] <= '9') || (k == i && s[k] == '-' && j - i > 1)))
                    num = 0;
            if (j - i > 2 && s[i] == '#' && lower(s[i + 1]) == 'x') num = 1;
            if (num || word_in(s + i, j - i, "t nil")) col = PURPLE;
            else if (word_in(s + i, j - i, specials)) col = RED;
            while (i < j) a[i++] = AT(BG, col);
        }
    }
    if (match >= 0 && partner >= 0) {
        a[match] = (a[match] & 0x0F) | (YELLOW << 4);
        a[partner] = (a[partner] & 0x0F) | (YELLOW << 4);
    }
    return depth;
}

/* The parenthesis matching the one at s[at], skipping comments. */
int hl_partner(const char *s, unsigned n, unsigned at)
{
    int d = 0;
    unsigned i;
    if (at >= n) return -1;
    if (s[at] == '(') {
        for (i = at; i < n; i++) {
            if (s[i] == ';') { while (i < n && s[i] != '\n') i++; continue; }
            if (s[i] == '(') d++;
            else if (s[i] == ')' && --d == 0) return (int)i;
        }
    } else if (s[at] == ')') {
        for (i = at + 1; i-- > 0;) {
            /* a ; earlier on this line makes this a comment: rare, ignored */
            if (s[i] == ')') d++;
            else if (s[i] == '(' && --d == 0) return (int)i;
        }
    }
    return -1;
}

int hl_is_lisp_name(const char *name)
{
    unsigned n = 0;
    while (name[n]) n++;
    return n > 5 && lower(name[n - 5]) == '.' && lower(name[n - 4]) == 'l' &&
           lower(name[n - 3]) == 'i' && lower(name[n - 2]) == 's' && lower(name[n - 1]) == 'p';
}

/* ---------- maths notation ---------- */

static int m_open(char c) { return c == '(' || c == '['; }
static int m_close(char c) { return c == ')' || c == ']'; }

static int m_partner(const char *s, unsigned n, unsigned at)
{
    int depth = 0;
    unsigned i;
    if (m_open(s[at])) {
        for (i = at; i < n; i++) {
            if (m_open(s[i])) depth++;
            else if (m_close(s[i]) && --depth == 0) return (int)i;
        }
    } else if (m_close(s[at])) {
        for (i = at + 1; i-- > 0;) {
            if (m_close(s[i])) depth++;
            else if (m_open(s[i]) && --depth == 0) return (int)i;
        }
    }
    return -1;
}

static int m_word(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '%';
}

/* Brackets painted by depth, numbers purple, function names blue,
   constants like %pi purple, operators red, ; and $ dim. */
int hl_math(const char *s, unsigned n, unsigned char *a, int match)
{
    static const int paint[6] = { RED, ORANGE, GREEN, AQUA, BLUE, PURPLE };
    unsigned i = 0, j;
    int depth = 0, partner = match >= 0 ? m_partner(s, n, (unsigned)match) : -1;
    while (i < n) {
        char c = s[i];
        if (m_open(c)) { a[i++] = AT(BG, paint[depth % 6]); depth++; }
        else if (m_close(c)) {
            if (depth > 0) { depth--; a[i++] = AT(BG, paint[depth % 6]); }
            else a[i++] = AT(RED, BG);
        } else if ((c >= '0' && c <= '9') || (c == '.' && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '9')) {
            while (i < n && (m_word(s[i]) || s[i] == '.')) a[i++] = AT(BG, PURPLE);
        } else if (m_word(c)) {
            int color;
            for (j = i; j < n && m_word(s[j]); j++) ;
            color = c == '%' ? PURPLE : (j < n && s[j] == '(') ? BLUE : TEXT;
            while (i < j) a[i++] = AT(BG, color);
        } else if (c == '"') {
            a[i++] = AT(BG, GREEN);
            while (i < n && s[i] != '"') a[i++] = AT(BG, GREEN);
            if (i < n) a[i++] = AT(BG, GREEN);
        } else if (c == ';' || c == '$') a[i++] = AT(BG, DIM);
        else if (c == ' ' || c == '\n' || c == ',') a[i++] = AT(BG, TEXT);
        else a[i++] = AT(BG, RED);
    }
    if (match >= 0 && partner >= 0) {
        a[match] = (a[match] & 0x0F) | YELLOW << 4;
        a[partner] = (a[partner] & 0x0F) | YELLOW << 4;
    }
    return depth;
}
