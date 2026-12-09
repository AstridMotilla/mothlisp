/* What the interpreter needs from the machine. pc.c implements it
   on bare metal through the BIOS; host.c implements it on Linux. */
#include "config.h"

typedef unsigned int u32;
typedef int i32;
typedef unsigned short u16;
typedef unsigned char u8;
typedef unsigned long uptr;   /* pointer-sized: 32 bits on the PC, 64 on Linux */

#define ARENA_SIZE (16u << 20) /* heap, symbols and buffers */

extern int plat_echo;         /* 1 if the line editor must echo typed keys */
extern int plat_has_gui;      /* 1 if there is a real screen for the home menu */

/* keys returned by plat_getkey() besides plain ASCII */
#define K_UP    (256 + 72)
#define K_DOWN  (256 + 80)
#define K_LEFT  (256 + 75)
#define K_RIGHT (256 + 77)
#define K_HOME  (256 + 71)
#define K_END   (256 + 79)
#define K_PGUP  (256 + 73)
#define K_PGDN  (256 + 81)
#define K_DEL   (256 + 83)
#define K_F2     (256 + 60)

void plat_putc(int c);
int  plat_getkey(void);
int  plat_rawkey(void);
const u8 *plat_font8(void);   /* 8x8 character shapes, or 0 */
int  plat_scancodes(u8 *out); /* raw scancodes since last call (up to 16) */       /* the BIOS's own code: scancode << 8 | char */       /* ASCII, or 256 + scancode for special keys */
int  plat_layout(void);       /* keyboard layout: 0 US, 1 Latin American;
                                 F2 switches it and returns K_F2 */
int  plat_keyp(void);         /* is a key waiting? */
int  plat_break(void);        /* was ESC pressed? (consumes it) */
int  plat_disk_read(u32 lba, u32 n, u8 *buf);        /* n sectors, 0 = ok */
int  plat_disk_write(u32 lba, u32 n, const u8 *buf);
u32  plat_peek(u32 addr);
void plat_poke(u32 addr, u32 val);
u32  plat_in(u32 port);
void plat_out(u32 port, u32 val);
void plat_mode(u32 mode);     /* BIOS video mode; mode 3 gets the moth palette */
u32  plat_ticks(void);        /* 18.2 per second */
int  plat_time(void);         /* hours * 100 + minutes, or -1 */
u32  plat_date(void);         /* yyyymmdd, or 0 */
u16 *plat_screen(void);       /* 80x25 text cells: character | colour << 8 */
void plat_cursor(int x, int y);  /* y >= 25 hides it */
u8  *plat_arena(void);        /* ARENA_SIZE bytes */
uptr plat_stack_size(void);   /* how deep the C stack may grow */

void lisp_main(void);
