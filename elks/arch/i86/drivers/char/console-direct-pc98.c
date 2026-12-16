/*
 * Direct video memory display driver
 * Saku Airila 1996
 * Color originally written by Mbit and Davey
 * Re-wrote for new ntty iface
 * Al Riddoch  1999
 *
 * Rewritten by Greg Haerr <greg@censoft.com> July 1999
 * added reverse video, cleaned up code, reduced size
 * added enough ansi escape sequences for visual editing
 *
 * Modified for PC-98
 * T. Yamada 2021
 *
 */

#include <linuxmt/config.h>
#include <linuxmt/mm.h>
#include <linuxmt/sched.h>
#include <linuxmt/string.h>
#include <linuxmt/errno.h>
#include <linuxmt/chqueue.h>
#include <linuxmt/ntty.h>
#include <linuxmt/kd.h>
#include <arch/io.h>
#include "console.h"
#include "conio-pc98-asm.h"

/* Assumes ASCII values. */
#define isalpha(c) (((unsigned char)(((c) | 0x20) - 'a')) < 26)

#define A_DEFAULT 	0x07
#define A_BOLD 		0x08
#define A_UNDERLINE 	0x07
#define A_BLINK 	0x80
#define A_REVERSE	0x70
#define A_BLANK		0x00

#define A98_DEFAULT	0xE1

/* character definitions*/
#define BS		'\b'
#define NL		'\n'
#define CR		'\r'
#define TAB		'\t'
#define ESC		'\x1B'
#define BEL		'\x07'

#define MAXPARMS	28

#define MAX_DISPLAYS 1

struct console;
typedef struct console Console;

struct console {
    int Width, Height;
    int cx, cy;			/* cursor position */
    unsigned char display;
    unsigned char unused;
    unsigned char attr;		/* current attribute */
    unsigned char XN;		/* delayed newline on column 80 */
    void (*fsm)(Console *, int);
    unsigned int vseg;		/* vram for this console page */
    unsigned int vseg_offset;	/* vram offset of vseg for this console page */
    int savex, savey;		/* saved cursor position */
    unsigned char *parmptr;	/* ptr to params */
    unsigned char params[MAXPARMS];	/* ANSI params */
};

static Console *glock;
static struct wait_queue glock_wait;
static Console *Visible[MAX_DISPLAYS];
static Console Con[MAX_CONSOLES];
static int NumConsoles = MAX_CONSOLES;

int Current_VCminor;
int kraw;
unsigned VideoSeg;
unsigned AttributeSeg;

static void std_char(Console *, int);

/* low level video output routines */
#include "direct-pc98.c"

/* shared console routines*/
#include "console.c"

/* This also tells the keyboard driver which tty to direct it's output to...
 * CAUTION: It *WILL* break if the console driver doesn't get tty0-X.
 */

void Console_set_vc(int N)
{
    Console *C = &Con[N];
    if ((N >= NumConsoles) || (Visible[C->display] == C) || glock)
        return;
    Visible[C->display] = C;
    SetDisplayPage(Visible[C->display]);
    PositionCursor(Visible[C->display]);
    Current_VCminor = N;
}

struct tty_ops dircon_ops = {
    Console_open,
    Console_release,
    Console_write,
    NULL,
    Console_ioctl,
    Console_conout
};

void INITPROC console_init(void)
{
    Console *C = &Con[0];
    int i;
    unsigned PageSizeW;

    VideoSeg = 0xA000;
    AttributeSeg = 0xA200;

    if (peekb(0x501,0) & 8) { /* High Resolution PC-98 */
	VideoSeg = 0xE000;
	AttributeSeg = 0xE200;
    }

    C->Width = 80;
    C->Height = 25;

    PageSizeW = 2000;

    NumConsoles = 1;

    for (i = 0; i < NumConsoles; i++) {
	C->display = 0;
	C->cx = C->cy = 0;
	if (!i) {
	    Visible[C->display] = C;
	    C->cx = read_tvram_x() % 160;
	    C->cy = read_tvram_x() / 160;
	}
	C->fsm = std_char;
	C->vseg_offset = i * PageSizeW;
	C->vseg = VideoSeg + (C->vseg_offset >> 3);
	C->attr = A_DEFAULT;
	C->savex = C->savey = 0;

	/* Do not erase early printk() */
	/* ClearRange(C, 0, C->cy, MaxCol, MaxRow); */

	C++;
    }

    kbd_init();

    printk("Direct console, %s kbd %ux%u (%d virtual ANSI consoles)\n",
	   kbd_name, Con[0].Width, Con[0].Height, NumConsoles);
}
