/*
 * meminfo.c
 *
 * Copyright (c) 2002 Harry Kalogirou
 * harkal@gmx.net
 *
 * Enhanced by Greg Haerr 24 Apr 2020
 *
 * This file may be distributed under the terms of the GNU General Public
 * License v2, or at your option any later version.
 */
#define __LIBC__            /* get all typedefs */
#include <linuxmt/types.h>
#include <linuxmt/mm.h>
#include <linuxmt/mem.h>
#include <linuxmt/segment.h>
#include <linuxmt/heap.h>
#include <linuxmt/sched.h>
#include <arch/segment.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>

int aflag;      /* show application memory*/
int fflag;      /* show free memory*/
int tflag;      /* show tty and driver memory*/
int bflag;      /* show buffer memory*/
int sflag;      /* show system memory*/
int mflag;      /* show main memory*/
int allflag;    /* show all memory*/

int fd;
unsigned int ds;
unsigned int heap_all;
unsigned int seg_all;
unsigned int taskoff;
int pmode;
int maxtasks;
int kstack_bytes;
int tasksiz;
char taskbuf[1024];      /* variable-sized kernel task_struct */
struct pt_regs *t_regs;

int memread(word_t off, word_t seg, void *buf, int size)
{
    /* set /dev/kmem location using far pointer rather than linear address */
    if (lseek(fd, _MK_LP(seg, off), SEEK_SET) == -1)
        return -1;

    return read(fd, buf, size);
}

word_t getword(word_t off, word_t seg)
{
    word_t word;

    if (memread(off, seg, &word, sizeof(word)) != sizeof(word))
        return 0;
    return word;
}

addr_t getlong(word_t off, word_t seg)
{
    addr_t addr;

    if (memread(off, seg, &addr, sizeof(addr)) != sizeof(addr))
        return 0;
    return addr;
}

void process_name(unsigned int off, unsigned int seg)
{
    int argc, argv, n;
    char buf[80];

    argc = getword(off, seg);

    while (argc-- > 0) {
        off += 2;
        argv = getword(off, seg);
        if ((n = memread(argv, seg, buf, sizeof(buf)-1)) <= 0)
            return;
        buf[n-1] = '\0';
        printf("%s ", buf);
        break;      /* display only executable name for now */
    }
}

struct task_struct *find_process(unsigned int seg)
{
    int i;
    int off = taskoff;
    struct task_struct *task_table = (struct task_struct *)taskbuf;

    for (i = 0; i < maxtasks; i++) {
        if (memread(off, ds, taskbuf, sizeof(taskbuf)) != sizeof(taskbuf)) {
            perror("taskinfo");
            exit(1);
        }
        if ((unsigned)task_table->mm[SEG_CODE] == seg ||
            (unsigned)task_table->mm[SEG_DATA] == seg) {
            return task_table;      /* always returns fixed address at taskbuf */
        }
        off += tasksiz;
    }
    return NULL;
}

static long total_segsize = 0;
static char *segtype[] =
    { "free", "CSEG", "DSEG", "DDAT", "FDAT", "BUF ", "RDSK", "VID " };

void display_seg(word_t mem)
{
    seg_t segbase = getword(mem + offsetof(segment_s, base), ds);
    selext_t segsize = getword(mem + offsetof(segment_s, size), ds);
    word_t segflags = getword(mem + offsetof(segment_s, flags), ds) & SEG_FLAG_TYPE;
    byte_t ref_count = getword(mem + offsetof(segment_s, ref_count), ds);
    struct task_struct *t;
    addr_t addr;
    unsigned int segsize_hi;

    if (pmode) {
        addr = getlong(mem + offsetof(segment_s, addr), ds) << 4;

        /* handle variable-sized 'size' field in protected mode */
        segsize_hi = getword(mem + offsetof(segment_s, size)+2, ds);
        segsize += (unsigned long)segsize_hi <<  16;
    } else
        addr = (unsigned long)segbase << 4;

    printf("   %06lx   %04x   %s %8lu %4d  ",
        addr, segbase, segtype[segflags], segsize << 4, ref_count);
    if (segflags == SEG_FLAG_CSEG || segflags == SEG_FLAG_DSEG) {
        if ((t = find_process(mem)) != NULL) {          /* t -> taskbuf */
            process_name(t->t_begstack, t_regs->ss);    /* t_regs -> taskbuf */
        }
    }

    total_segsize += (long)segsize << 4;
}

void dump_segs(void)
{
    word_t n, mem, arena = 2;
    addr_t addr, oldaddr = 0;       /* paragraph addresses */

    printf("    ADDR    SEG   TYPE      SIZE  CNT  NAME\n");
    n = getword (seg_all + offsetof(list_s, next), ds);
    while (n != seg_all) {
        mem = n - offsetof(segment_s, all);
        if (pmode)
             addr = getlong(mem + offsetof(segment_s, addr), ds);
        else
            addr = getword(mem + offsetof(segment_s, base), ds);
        if (addr < oldaddr || ((addr & 0x000F0000) && !(oldaddr & 0x000F0000)))
            printf("[Arena %d]\n", arena++);
        oldaddr = addr;
        display_seg(mem);
        printf("\n");

        /* next in list */
        n = getword(n + offsetof(list_s, next), ds);
    }
}

void dump_heap(void)
{
    word_t total_size = 0;
    word_t total_free = 0;
    static char *heaptype[] =
        { "free", "MEM ", "DRVR", "TTY ", "TASK", "BUFH", "PIPE", "INOD", "FILE", "CACH"};

    /* split into two to save floppy space; linker will combine 2nd with above printf */
    printf("  HEAP   TYPE   SIZE");
    printf("    ADDR    SEG   TYPE     SIZE  CNT  NAME\n");

    word_t n = getword (heap_all + offsetof(list_s, next), ds);
    while (n != heap_all) {
        word_t h = n - offsetof(heap_s, all);
        word_t size = getword(h + offsetof(heap_s, size), ds);
        byte_t tag = getword(h + offsetof(heap_s, tag), ds) & HEAP_TAG_TYPE;
        word_t mem = h + sizeof(heap_s);
        word_t segflags;
        int free, app, tty, buffer, system;

        if (tag == HEAP_TAG_SEG)
            segflags = getword(mem + offsetof(segment_s, flags), ds) & SEG_FLAG_TYPE;
        else segflags = -1;
        free = (tag == HEAP_TAG_FREE || segflags == SEG_FLAG_FREE);
        app = ((tag == HEAP_TAG_SEG)
            && (segflags == SEG_FLAG_CSEG || segflags == SEG_FLAG_DSEG ||
                segflags == SEG_FLAG_DDAT || segflags == SEG_FLAG_FDAT));
        tty = (tag == HEAP_TAG_TTY || tag == HEAP_TAG_DRVR);
        buffer = (tag == HEAP_TAG_SEG && segflags == SEG_FLAG_EXTBUF)
            || tag == HEAP_TAG_BUFHEAD || tag == HEAP_TAG_CACHE || tag == HEAP_TAG_PIPE;
        system = (tag == HEAP_TAG_TASK || tag == HEAP_TAG_INODE || tag == HEAP_TAG_FILE);

        if (allflag || (fflag && free) || (aflag && app) || (tflag && tty)
                    || (bflag && buffer) || (sflag && system)) {
            printf("  %04x   %s %5d", mem, heaptype[tag], size);
            total_size += size + sizeof(heap_s);
            if (tag == HEAP_TAG_FREE)
                total_free += size;

            switch (tag) {
            case HEAP_TAG_SEG:
                display_seg(mem);
                break;
            }
            printf("\n");
        }

        /* next in heap*/
        n = getword(n + offsetof(list_s, next), ds);
    }

    printf("  Heap %d/%3dK used, %dK free\n", (total_size-total_free+523) >> 10,
        (total_size+512) >> 10,
        (total_free+512) >> 10);
}

void usage(void)
{
    printf("usage: meminfo [-amftbsh]\n");
}

int main(int argc, char **argv)
{
    int c;
    struct mem_usage mu;

    if (argc < 2)
        allflag = 1;
    else while ((c = getopt(argc, argv, "amftbsh")) != -1) {
        switch (c) {
            case 'a':
                aflag = 1;
                break;
            case 'm':
                mflag = 1;
                break;
            case 'f':
                fflag = 1;
                break;
            case 't':
                tflag = 1;
                break;
            case 'b':
                bflag = 1;
                break;
            case 's':
                sflag = 1;
                break;
            case 'h':
                usage();
                return 0;
            default:
                usage();
                return 1;
        }
    }

    if ((fd = open("/dev/kmem", O_RDONLY|O_ALT)) < 0) {
        perror("meminfo");
        return 1;
    }
    if (ioctl(fd, MEM_GETDS, &ds) ||
        ioctl(fd, MEM_GETHEAP, &heap_all) ||
        ioctl(fd, MEM_GETSEGALL, &seg_all) ||
        ioctl(fd, MEM_GETTASK, &taskoff) ||
        ioctl(fd, MEM_GETKSTACKBYTES, &kstack_bytes) < 0 ||
        ioctl(fd, MEM_GETMAXTASKS, &maxtasks)) {
          perror("meminfo");
          return 1;
    }
    tasksiz = offsetof(struct task_struct, t_kstack) + kstack_bytes;
    t_regs = (struct pt_regs *)&taskbuf[tasksiz];
    tasksiz += sizeof(struct pt_regs);

    pmode = (ds == SEL_KDATA);
    if (memread(taskoff, ds, &taskbuf, sizeof(taskbuf)) != sizeof(taskbuf)) {
        perror("taskinfo");
    }
    if (mflag)
        dump_segs();
    else dump_heap();

    if (!ioctl(fd, MEM_GETUSAGE, &mu)) {
        /* note MEM_GETUSAGE amounts are floors, so total may display less by 1k than actual*/
        printf("  Main %d/%dK used, %dK free, ",
            mu.main_used, mu.main_used + mu.main_free, mu.main_free);
        printf("XMS %d/%dK used, %dK free, ",
            mu.xms_used, mu.xms_used + mu.xms_free, mu.xms_free);
        printf("Total %dK\n", mu.main_used + mu.main_free + mu.xms_used + mu.xms_free);
    }

    return 0;
}
