/* ui.h: what the screen-drawing parts (gui.c, term.c, hl.c) share. */
#define SW 80
#define SH 25

/* colour roles; plat_mode(3) loads the wooden-toy palette into them
   (Gruvbox light paper and paints, plus three tones of wood) */
enum { BG, BLUE, GREEN, AQUA, RED, PURPLE, ORANGE, TEXT, FRAME, WOOD_LIGHT,
       TRACK, WOOD, DIM, WOOD_DARK, YELLOW, INK };
#define AT(bg, fg) (((bg) << 4) | (fg))

#define K_ENTER 13
#define K_ESC   27
#define K_BKSP  8
#define K_TAB   9
#define K_F1    (256 + 59)
#define K_F5    (256 + 63)
#define K_F3    (256 + 61)
#define CTRL(c) ((c) & 31)

/* gui.c */
void gui_bars(const char *where, const char *hint);  /* title and hint bars */
int  gui_keys(int x, int y, const char *s);          /* "~Esc~ Back" in a bar */

/* hl.c: syntax colours for Lisp text. For each of the n characters of s
   it stores a colour attribute in a[]. depth is the parenthesis depth
   at s[0]. If match >= 0, the parenthesis at that offset and its
   partner are marked. Returns the depth at the end. */
int  hl_lisp(const char *s, unsigned n, unsigned char *a, int depth, int match);
int  hl_partner(const char *s, unsigned n, unsigned at);   /* -1 if none */
int  hl_is_lisp_name(const char *name);                     /* ends in .lisp */
int  hl_math(const char *s, unsigned n, unsigned char *a, int match);
