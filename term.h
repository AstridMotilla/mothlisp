/* term.c: the Workbench console on the real screen. */
#define TERM_LINES  1000
#define TERM_MEMORY (TERM_LINES * 80 * 2 + 48 * 2048 + 8192)

void term_init(u8 *mem);      /* TERM_MEMORY bytes */
void term_clear(void);
void term_redraw(void);       /* show the console (after the GUI or graphics) */
void term_hide(int how);      /* 1: the GUI has the screen, 2: graphics mode */
void term_attr(int a);        /* colour for what's printed next */
void term_putc(int c);
int  term_read(char *line, u32 max);   /* 0, or K_F1 (home menu) or K_F3 (switch mode) */
void term_math(int on, const char *prompt);   /* maths mode, with this prompt */

/* lisp.c: Tab completion. Puts what all the names starting with the
   prefix have in common beyond it into add, and up to listmax bytes of
   them, space-separated, into list. Returns how many there are. */
u32 lisp_complete(const char *prefix, u32 n, char *add, u32 addmax,
                  char *list, u32 listmax);
