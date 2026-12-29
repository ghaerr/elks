//------------------------------------------------------------------------------
// MINIX Boot Block (first block of the filesystem)
// Sourced from DEV86 bootblocks
// Reworked for ELKS to load directly the kernel without any helper
// Sector 2 : boot loader
//
// Boots /linux, unless /boot/bootmenu exists. In that case bootmenu is loaded and
// asked which kernel to boot, see boot_menu.c. If a key was already pressed by the
// time we get here bootmenu is skipped (fallback for broken bootmenu function)
//------------------------------------------------------------------------------

#include "linuxmt/config.h"
#include "minix.h"

// Global constants

#define LOADSEG DEF_INITSEG
#define OPTSEG	SEG_OPTSEG             // bootopts copied here

// Global variables

// Uninitialized data is not set to zero by default
// as the context is not a user process
// but code loaded in uninitialized memory

static byte_t sb_block [BLOCK_SIZE];  // super block block buffer
#define sb_data	((struct super_block *)sb_block)

static char linux[] = "/" KERNEL_NAME;
static unsigned loadseg;             // segment where the next block is loaded
static int blocks;                   // blocks of current file left to load, minus 1
static int ib_first;                 // inode first block

static byte_t i_block [BLOCK_SIZE];  // inode block buffer

static zone_nr z_block [NR_INDIRECTS];  // indirect zone block buffer

// Directory buffer:
//
// * Put it at a fixed offset from the start of our 64K segment. Make sure it's past
//   the end of .bss (see minix.map)
//
// * Must be a multiple of 16, because load_file () takes a segment argument
//
// Segment is rather empty, dir buffer can hold about 3200 entries before running
// into the stack

#define D_DIR	0x2000
#define d_dir	((char *) D_DIR)
static char * d_end;                 // end of the directory now in d_dir


//------------------------------------------------------------------------------

// Helpers from boot sector

void except (char code);

void puts (const char * s);

int seg_data ();

void disk_read_blk (unsigned block, const byte_t *buf, const int seg);

void run_prog ();

static int str_ne (const char * s, const char * d);
static void load_super ();
static void load_zone (zone_nr * z, int count);
static void load_file (inode_nr ino, unsigned seg);
static void load_dir (inode_nr ino);
static inode_nr find_file (const char * name);
static inode_nr run_menu (inode_nr i_menu, inode_nr i_linux);


//------------------------------------------------------------------------------

#define seg_data()	__builtin_ia16_near_data_segment ()
#define _MK_FP(seg,off)	((void __far *)((((unsigned long)(seg)) << 16) | (off)))

//------------------------------------------------------------------------------

// This must occur right at the start of the payload.  Currently this is done
// by specifying -fno-toplevel-reorder in the Makefile, which forces GCC to
// output all functions, variables, and __asm's in the same order as in the
// source code.  FIXME: find a better way.
//
// REALLY running out of space here [HS] 805/2023
//
// Now only 3 bytes left. Try to put extra functionality in boot_menu.c
// instead [CP] 2026-12-28

void load_prog ()
{
	inode_nr i_linux, i_opts, i_menu = 0;

	// Avoid reuse of an old copy of /bootopts in memory
	// if we're rebooting with no /bootopts
	int __far *optseg = _MK_FP(OPTSEG, 0);
	*optseg = 0;

	// The BIOS keeps typed keys in a ring buffer. Its head and tail offsets are at
	// 0040:001A and 0040:001C, and are only equal if no key is waiting. Comparing
	// them is smaller than calling INT 16h.
	int __far *kbd = _MK_FP(0x40, 0x1a);

	load_super ();
	load_dir (ROOT_INODE);
	i_linux = find_file (linux + 1);
	i_opts = find_file ("bootopts");
#ifndef CONFIG_ARCH_PC98            // current bootmenu impl needs an IBM BIOS
	i_menu = find_file (BOOT_DIR);   // just the directory, for now
#endif

	if (i_opts)
		load_file (i_opts, OPTSEG);

	if (i_menu) {
		load_dir (i_menu);           // replaces the root directory in d_dir
		i_menu = find_file ("bootmenu");
	}
	if (i_menu && kbd [0] == kbd [1])
		i_linux = run_menu (i_menu, i_linux);
	else
		puts (linux);

	if (i_linux) {
		load_file (i_linux, LOADSEG);
		run_prog ();
	}
}

//------------------------------------------------------------------------------

// Return 0 if the strings are equal, 1 if not. There is no room here for a full strcmp

static int str_ne (const char * s, const char * d)
{
	do {
		if (*s != *d++) return 1;
	} while (*s++);
	return 0;
}

//------------------------------------------------------------------------------

static void load_super ()
{
	disk_read_blk (1, sb_block, seg_data ());

	/*
	if (sb_data->s_log_zone_size) {
		//log_err ("zone size");
		err = -1;
		break;
	}
	*/

	ib_first = 2 + sb_data->s_imap_blocks + sb_data->s_zmap_blocks;

	/*
	if (sb_data->s_magic == SUPER_MAGIC) {
		dir_32 = 0;
	} else if (sb_data->s_magic == SUPER_MAGIC2) {
		dir_32 = 1;
	} else {
		//log_err ("super magic");
		err = -1;
	}
	*/
}

//------------------------------------------------------------------------------

// Load blocks listed in a zone table, stopping early at the end of the file
//
// Floppy DMA can't cross a 64K physical boundary (0x10000, 0x20000, ...) within one
// read, thus LOADSEG must be on a 1K boundary so that each 64K boundary falls between
// two of our 1K reads

static void load_zone (zone_nr * z, int count)
{
	do {
		if (blocks < 0) return;
		blocks--;

		// Stepping the segment, not the offset. avoids 32-bit math we don't have
		// room for.
		disk_read_blk (*z++, 0, loadseg);
		loadseg += BLOCK_SIZE >> 4;
	} while (--count);
}

//------------------------------------------------------------------------------

static void load_file (inode_nr ino, unsigned seg)
{
	struct inode_s * i_data;
	byte_t * i_size;

	loadseg = seg;

	// Compute inode block and load it, inode numbers are base 1
	ino--;
	disk_read_blk (ib_first + ino / INODES_PER_BLOCK, i_block, seg_data ());
	i_data = (struct inode_s *) i_block + ino % INODES_PER_BLOCK;

	// Only directories are loaded this high. If /boot is not one then load nothing,
	// which looks like an empty directory. A big file would run over our own code.
	if (loadseg >= D_DIR >> 4 && !(i_data->i_mode & (I_DIRECTORY & ~I_REGULAR))) return;

	// Number of the last block, so -1 for an empty file. This is (i_size - 1) >> 10
	// without the 32-bit math: take the middle two bytes of the size, and borrow
	// from them only if the low byte is zero.
	i_size = (byte_t *) &i_data->i_size;
	blocks = *(int *) (i_size + 1);
	if (!*i_size) blocks--;
	blocks >>= 2;

	// Direct zones
	load_zone (&(i_data->i_zone [ZONE_IND_L0]), ZONE_IND_L1 - ZONE_IND_L0);
	if (blocks < 0) return;

	// Indirect zones
	disk_read_blk (i_data->i_zone [ZONE_IND_L1], (byte_t *) z_block, seg_data ());
	load_zone (z_block, NR_INDIRECTS);

	// Double-indirect zones are not supported, so files are limited to 519K
}

//------------------------------------------------------------------------------

static void load_dir (inode_nr ino)
{
	load_file (ino, seg_data () + (D_DIR >> 4));
	d_end = (char *) ((loadseg - seg_data ()) << 4);
}

//------------------------------------------------------------------------------

// Look up a name in the directory now in d_dir, return its inode number or 0

static inode_nr find_file (const char * name)
{
	for (char * d = d_dir; d < d_end; d += DIRENT_SIZE) {
		// A deleted entry keeps its name, only the inode number is zeroed
		inode_nr ino = *(inode_nr *) d;
		if (ino && !str_ne (d + 2, name))
			return ino;
	}
	return 0;
}

//------------------------------------------------------------------------------

// Load bootmenu where the kernel will go later and far call it.  Passed in:
//
//   AX = inode number of /linux (or 0)
//   DX = segment of the /boot directory entries
//   CX = their size in bytes
//
// Returns the inode number of the kernel to boot in AX.

static inode_nr run_menu (inode_nr i_menu, inode_nr i_linux)
{
	unsigned dir_seg = seg_data () + (D_DIR >> 4);
	unsigned dir_len = d_end - d_dir;

	load_file (i_menu, LOADSEG);
	asm volatile (
		"lcall %3,$0"
		: "+a" (i_linux), "+d" (dir_seg), "+c" (dir_len)
		: "i" (LOADSEG)
		: "bx", "cc", "memory");
	return i_linux;
}

//------------------------------------------------------------------------------
