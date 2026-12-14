/*
 *  linux/arch/i86/kernel/irq.c
 *
 *  Copyright (C) 1992 Linus Torvalds
 *  Modified for Linux/8086 by Alan Cox Nov 1995.
 *
 * This file contains the code used by various IRQ handling routines:
 * asking for different IRQ's should be done through these routines
 * instead of just grabbing them. Thus setups with different IRQ numbers
 * shouldn't result in any weird surprises, and installing new handlers
 * should be easier.
 *
 * 9/1999 For ROM debuggers you can configure that not all interrupts
 *        disable.
 */

#include <linuxmt/config.h>
#include <linuxmt/errno.h>
#include <linuxmt/init.h>
#include <linuxmt/kernel.h>
#include <linuxmt/segment.h>
#include <linuxmt/sched.h>
#include <linuxmt/timer.h>
#include <linuxmt/types.h>
#include <linuxmt/heap.h>

#include <arch/irq.h>
#include <arch/ports.h>
#include <arch/segment.h>
#include <arch/seg286.h>

#if defined(CONFIG_ARCH_NECV25)
#define NR_INTRS    0x14            /* catch INT 13h */
#elif defined(CONFIG_286_PMODE)
#define NR_INTRS    0x11            /* catch INT 10h */
#else
#define NR_INTRS    3               /* catch INT 0/2 (DIV0, NMI) */
#endif

#define MAX_TRAMP   (16+NR_INTRS)   /* # static trampolines allocated */

/* Trampolines are called directly from the IDT or IVT with an index number (idx).
 * Index numbers < 16 are IRQs used for hardware interrupts and PIC EOI sent before IRET.
 * Otherwise, index is interrupt number + 16 for hardware exceptions or INT opcodes.
 * This allows handling of all IRQs, interrupts and processor exceptions.
 */
struct trampoline {
    byte_t call;        /* CALLF opcode (9Ah) */
    int_proc proc;      /* seg:proc to call (normally _irqit) */
    seg_t seg;          /* always KERNEL_CS */
    byte_t idx;         /* (0..15) -> irq number, 16+ -> intr number less 16 */
    int_proc handler;   /* C handler called from do_irq() */
} __attribute__ ((packed));

static struct trampoline trampoline[MAX_TRAMP];
static struct trampoline syscall_trampoline;

/* called by _irqit assembler hook after saving registers */
void do_IRQ(int i, struct pt_regs *regs)
{
    irq_handler ih = (irq_handler)trampoline[i].handler;
    if (!ih)
        printk("Unexpected interrupt: %u\n", i);
    else (*ih)(i < 16? i: i-16, regs);
}

/* install interrupt vector to point to handler trampoline */
static void install_trampoline(int intr, int vect, int_proc proc, int flag)
{
    struct trampoline *h;
    flag_t flags;

    save_flags(flags);
    clr_irq();
    if (intr == 0x80)       /* handle syscall intr outside of smaller trampoline array */
        h = &syscall_trampoline;
    else
        h = &trampoline[intr];
    if (flag == INT_SPECIFIC) {
        h->proc = proc;             /* routine called directly from trampoline */
        h->handler = 0;
    } else {
        h->proc = _irqit;
        h->handler = proc;          /* C handler routine called from do_IRQ() */
    }
    h->call = 0x9A;                 /* CALLF opcode before seg:proc addr */
    h->seg  = KERNEL_CS;            /* resident kernel code segment */
    h->idx  = intr;
#ifdef CONFIG_286_PMODE
    /* IDT gate runs the trampoline via the data-as-code alias (trampoline[] is data) */
    idt_gate_set(vect, (word_t)h, SEL_KDATA_EXEC, GATE_INT286);
#else
    int_vector_set(vect, (word_t)h, kernel_ds);
#endif
    restore_flags(flags);
}

/* request an interrupt (not IRQ) */
int request_intr(int intr, irq_handler handler, int hflag)
{
    int vec = intr;

    if ((intr += 16) >= MAX_TRAMP)
        return -EINVAL;
    if (trampoline[intr].handler)
        return -EBUSY;

    install_trampoline(intr, vec, (int_proc)handler, hflag);
    return 0;
}

/* request an IRQ from 0 to 15 */
int request_irq(int irq, irq_handler handler, int hflag)
{
    irq = remap_irq(irq);
    if (irq < 0 || !handler) return -EINVAL;
    if (trampoline[irq].handler) return -EBUSY;

    install_trampoline(irq, irq_vector(irq), (int_proc)handler, hflag);
    enable_irq(irq);
    return 0;
}

int free_irq(int irq)
{
    flag_t flags;

    irq = remap_irq(irq);
    if (irq < 0) return -EINVAL;

    save_flags(flags);
    clr_irq();
    disable_irq(irq);
    /* don't reset actual vector, instead allow "unexpected interrupt" above */
    trampoline[irq].handler = NULL;
    restore_flags(flags);
    return 0;
}

/*
 *  IRQ and interrupt vector setup.
 */
void INITPROC irq_init(void)
{
    int intr;

    install_trampoline(0x80, 0x80, _irqit, INT_GENERIC);  /* INT 80 for system calls */

    /* handle INT 0 - INT 7 exceptions (DIV0, NMI, etc) */
    for (intr = 0; intr <= 7; intr++)
        request_intr(intr, fault_handler, INT_GENERIC);

#ifdef CONFIG_286_PMODE
    request_intr(0x10, fault_handler, INT_GENERIC);     /* BIOS INT 10h called in PM */
#endif

#if defined(CONFIG_ARCH_NECV25)
    request_intr(0x13, ibrk_handler, INT_GENERIC);      /* INT 0x13 IO Break  */
#endif

#if defined(CONFIG_TIMER_INT0F) || defined(CONFIG_TIMER_INT1C)
    /* Use IRQ 7 vector (simulated by INT 0Fh) for timer interrupt handler */
    if (request_irq(7, timer_tick, INT_GENERIC))
        panic("Unable to get timer");

#if defined(CONFIG_TIMER_INT1C)
    /* Also map BIOS INT 1C user timer callout to INT 0Fh */
    unsigned long __far *vec1C = _MK_FP(0, 0x1C << 2);  /* BIOS user timer callout */
    unsigned long __far *vec0F = _MK_FP(0, 0x0F << 2);  /* IRQ 7 vector (INT 0Fh) */
    *vec1C = *vec0F;            /* point INT 1C to INT 0F vector */
#endif

#else /* normal IRQ 0 timer */
    initialize_irq();           /* IRQ and/or PIC initialization */
    disable_timer_tick();       /* not needed on IBM PC as IRQ 0 vector untouched */
#ifndef CONFIG_286_PMODE
    save_timer_irq();           /* save BIOS IRQ 0 vector (reads IVT via ES=0; PM uses IDT) */
#endif

    /* Connect timer interrupt handler to hardware IRQ 0 */
    if (request_irq(TIMER_IRQ, timer_tick, INT_GENERIC))
        panic("Unable to get timer");

    enable_timer_tick();        /* reprogram timer for 100 HZ */
#endif
}
