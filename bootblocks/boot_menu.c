/* ****************************************************************************
   An ELKS kernel boot menu for the MINIX bootblock

    This routine is NOT required! The bootblock works without it,

   but if you want a kernel boot selection menu, build this and install it
   on a MINIX filesystem at abspath:

      /boot/bootmenu

   NOTE: This is not an ELKS program, it runs before any kernel is loaded, it's
   a program fragment.  By the time it is called the bootblock (see
   boot_minix.c) has already read the /boot directory entries into memory. If
   it finds this routine on disk at the location above it loads it at:

       LOADSEG:0    (see load_file() in boot_minix.c)

   and far-calls it with:

     AX = inode number of /linux, 0 if there is none
     DX = segment of the /boot directory entries, starting at offset 0
     CX = size of the directory in bytes

   and expects a return of:

     AX = The inode number of the chosen kernel file.

   which bootblock will then load... right on top of us.

   Since bootblock hands us the /boot directory entries, we only need to pick one.
   So no disk or filesystem code is needed.  Just BIOS calls for the screen and
   keyboard.

   Memory rules:
    bootmenu owns the 16K starting at LOADSEG:0, for code, variables and stack.
    The bootblock, its stack and the directory entries must all be outside of it.

   (Dev note: Though they are loaded, don't be tempted to call bootblock's
   functions. Bootblock is an independent external program from bootmenu's
   point of view.)

   For this particular implementation of `bootmenu`, all files (in /boot) with
   names starting with "linux" are listed in alphabetical order. The default kernel
   is whichever one "/linux" hard links. To change the default:

     cp my-new-kernel /boot/linux{something}  # under 15 chars of course
     rm /linux
     ln /boot/linux{something} /linux

   Do not do this:

      cp my-new-kernel /linux   # don't!

   It will work of course, but now you've wiped out the old kernel file.  If the
   new kernel isn't stable, you're stuck reaching for a recovery floppy. [CP]

   Must be built with: `-fno-toplevel-reorder`

 *************************************************************************** */

#include "linuxmt/config.h"
#include "minix.h"

#define TIMEOUT		(5*18)          /* about 5 seconds, in BIOS timer ticks. See menu() text */
#define MAX_ITEMS	20              /* must fit on a 25 line screen */

#define _MK_FP(seg,off)	((void __far *)((((unsigned long)(seg)) << 16) | (off)))

/* The BIOS timer interrupt increments this about 18.2 times a second */
#define bios_ticks	(*(volatile unsigned __far *) _MK_FP (0x40, 0x6c))

/* ****************************************************************************
   Entry point, NO functions above here!

   This must be the first thing in the file as the bootblock calls offset 0.
   See boot_minix.c for why this works (-fno-toplevel-reorder).

   GCC's tiny model needs CS = DS = SS, so move to our stack and put the caller's
   back when done.

   Do not change AX, DX or CX here, they contain what menu() needs since we're
   compiled with -mregparmcall, don't change AX afterwards, that's the return
   inode.
 */

asm (
	"	push %ds\n"                 /* save caller's reg-set */
	"	push %es\n"
	"	push %si\n"
	"	push %di\n"
	"	push %bp\n"

	"	mov %cs,%bx\n"              /* lcall only set CS, get to our data */
	"	mov %bx,%ds\n"
	"	mov %bx,%es\n"

	"	mov %ss,%si\n"              /* stash caller's stack */
	"	mov %sp,%di\n"

	"	cli\n"                      /* make our stack at 16k (see mem rules above) */
	"	mov %bx,%ss\n"
	"	mov $0x4000,%sp\n"
	"	sti\n"

	"	push %si\n"                 /* save caller's stack loc in our stack... */
	"	push %di\n"

	"	cld\n"                      /* ensure str-inc direction and call menu() */
	"	call menu\n"

	"	pop %di\n"                  /* ...and get it back */
	"	pop %si\n"

	"	cli\n"                      /* restore caller's stack */
	"	mov %si,%ss\n"
	"	mov %di,%sp\n"
	"	sti\n"

	"	pop %bp\n"                 /* restore caller's reg-set */
	"	pop %di\n"
	"	pop %si\n"
	"	pop %es\n"
	"	pop %ds\n"

	"	lret\n"                    /* expects an lcall for entry */
);

/* ****************************************************************************
   Nothing zeroes .bss for us, set before use below
*/
static unsigned dir_seg;
static unsigned items [MAX_ITEMS + 1];  /* offsets of directory entries, sorted */
static int count;

/* Stands in for a directory entry when /linux is not linked to one of the files
   in /boot.
   Can't be mistaken for a real entry in `items`, those are at multiples of
   (inode + name = ) 16 bytes. */
#define ROOT_LINUX	1

static const char keys [] = "123456789abcdefghijkl";

/* ************************************************************************* */

static void putch (char c)
{
	/* INT 10h AH=0Eh, teletype write. BX = page 0, color 7 (graphics modes only).

	   Some BIOSes destroy BP when the screen scrolls. */
	asm volatile (
		"push %%bp\n"
		"int $0x10\n"
		"pop %%bp"
		: : "a" (0x0e00 | (unsigned char) c), "b" (7) : "cc");
}

static void print (const char * s)
{
	while (*s)
		putch (*s++);
}

/* ****************************************************************************
   Wait up to 'ticks' for a key, or forever if 0. Return its ASCII code, 0 on timeout,
   or KEY_OTHER for keys that have no ASCII code, such as the arrow and function keys.
*/

#define KEY_OTHER	0x100

static int get_key (unsigned ticks)
{
	unsigned start = bios_ticks;
	int waiting, key;

	for (;;) {
		/* INT 16h AH=1, peek at the keyboard buffer. ZF is clear if there is a
		   key. MOV does not change flags, so ZF is still good for the JZ. */
		asm volatile (
			"int $0x16\n"
			"mov $0,%0\n"
			"jz 1f\n"
			"inc %0\n"
			"1:"
			: "=b" (waiting) : "a" (0x0100) : "cc");
		if (waiting) break;

		/* Unsigned subtract, so this still works if the count wraps. The BIOS
		   zeroes it at midnight, then we may just time out early. */
		if (ticks && bios_ticks - start >= ticks)
			return 0;
	}

	/* INT 16h AH=0, remove the key from the buffer */
	asm volatile ("int $0x16" : "=a" (key) : "0" (0) : "cc");
	key &= 0xff;                            /* drop the scan code */
	return key ? key : KEY_OTHER;
}

/* ************************************************************************* */

static inode_nr entry_inode (unsigned entry)
{
	return *(inode_nr __far *) _MK_FP (dir_seg, entry);
}

/* Get a character of the name. A name that uses all 14 characters has no NUL at the
   end, so this makes one up. */

static unsigned char entry_char (unsigned entry, int i)
{
	return (i < NAME_SIZE) ? *(unsigned char __far *) _MK_FP (dir_seg, entry + 2 + i) : 0;
}

static int is_kernel (unsigned entry)
{
	static const char prefix [] = KERNEL_NAME;

	if (!entry_inode (entry)) return 0;     /* deleted file, its name is still there */
	for (int i = 0; prefix [i]; i++)
		if (entry_char (entry, i) != prefix [i]) return 0;
	return 1;
}

static int is_after (unsigned a, unsigned b)
{
	unsigned char ca, cb;
	int i = 0;

	do {
		ca = entry_char (a, i);
		cb = entry_char (b, i++);
	} while (ca == cb && ca);
	return ca > cb;
}

static void print_item (int n)
{
	char c;

	if (items [n] == ROOT_LINUX)
		print ("/" KERNEL_NAME);
	else {
		print ("/" BOOT_DIR "/");
		for (int i = 0; (c = entry_char (items [n], i)); i++)
			putch (c);
	}
}

/* ****************************************************************************
   Insertion sort. If there are too many, the last ones in the alphabet are dropped.
*/

static void add_item (unsigned entry)
{
	int i;

	if (count == MAX_ITEMS) {
		if (is_after (entry, items [count - 1])) return;
		count--;
	}
	for (i = count++; i > 0 && is_after (items [i - 1], entry); i--)
		items [i] = items [i - 1];
	items [i] = entry;
}

/* ****************************************************************************
   What you came here for
*/
inode_nr menu (inode_nr i_linux, unsigned seg, unsigned len)
{
	int i, key, def = -1;
	unsigned ticks = TIMEOUT;

	dir_seg = seg;
	count = 0;

	for (unsigned entry = 0; entry < len; entry += DIRENT_SIZE)
		if (is_kernel (entry))
			add_item (entry);

	for (i = 0; i < count; i++)
		if (def < 0 && entry_inode (items [i]) == i_linux)
			def = i;

	if (def < 0) {
		def = 0;
		if (i_linux) {                      /* a separate file, so list it too */
			def = count;
			items [count++] = ROOT_LINUX;
		}
	}
	if (!count) return 0;

	if (count > 1) {
		print ("\r\n\r\n");
		for (i = 0; i < count; i++) {
			putch (keys [i]);
			print (i == def ? " * " : "   ");
			print_item (i);
			print ("\r\n");
		}
		print ("\r\nBooting * in 5 seconds (Enter: now, Space: wait)\r\n");

		/* Enter or a timeout takes the default. Any key that is not on the menu
		   stops the clock, but we only mention Space to keep the choice simple.
		   The prompt is not printed until then, to show that it worked. */
		while ((key = get_key (ticks)) && key != '\r') {
			for (i = 0; i < count && keys [i] != key; i++)
				;
			if (i < count) {
				def = i;
				break;
			}
			if (ticks) print ("Kernel? ");
			ticks = 0;
		}
	}
	print_item (def);
	return (items [def] == ROOT_LINUX) ? i_linux : entry_inode (items [def]);
}
