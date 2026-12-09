/* gui.c: the home menu, the file browser and the editor. */
#define EDIT_MAX   (128u << 10)          /* biggest file the editor opens */
#define GUI_MEMORY (EDIT_MAX * 8 + 8192)

void gui_init(u8 *mem);       /* GUI_MEMORY bytes */
int  gui_home(void);          /* returns 1 for the Workbench, 2 for Math (0: F5 ran a file) */
void gui_files(void);         /* returns when the user leaves the file browser */

extern const char *gui_run;   /* set when the user asks to run a file (F5) */

/* lisp.c: evaluate the n characters at src; what's printed and the value
   (or the error) go into out. Returns 0 if it went well, 1 on an error. */
int lisp_eval_capture(const char *src, u32 n, char *out, u32 max);
void gui_edit(const char *name);   /* open a file in the editor */
