#include <linuxmt/config.h>
#include <linuxmt/mm.h>
#include <linuxmt/segment.h>
#include <linuxmt/sched.h>
#include <arch/io.h>

/*
 * ELKS real and protected mode general exception handler
 *
 * 19 Aug 24 Greg Haerr Divide by zero and divide overflow exception handler
 * 13 Dec 2026 Add all 8086 exceptions 0-7, PM INT 10h
 */

#define DEBUG       0   /* =1 for CS:IP detail of fault */

static const char *fault_name[8] = {
    "DIVIDE",
    "TRAP",
    "NMI",
    "BPT",
    "OFLOW",
    "BOUNDS",
    "OPCODE",
    "NO FPU"
};

void fault_handler(int intr, struct pt_regs *regs)
{
#if CONFIG_286_PMODE
    if (intr >= 0x10)
        printk("BIOS INT %x IN PM\n", intr);
    else
#endif
    printk("%s FAULT\n", fault_name[intr]);

    switch (intr) {
    case 2:             /* NMI */
#ifdef CONFIG_ARCH_PC98
        if (inb(0x33) & 0x02)
            printk("Extended slot memory parity error\n");
        outb(0x08,0x37); /* Disable parity check to clear the error */
        outb(0x09,0x37); /* Enable parity check */
#endif
        return;
    }

    if (intr_count > 1 /*|| current->t_regs.ss == KERNEL_DS*/) {
#if DEBUG
        struct uregs __far *sys_stack;
        sys_stack = _MK_FP(regs->ss, regs->sp);
        printk("CS:IP %04x:%04x\n", sys_stack->cs, sys_stack->ip);
#endif
        /*
         * Trap from kernel code or idle task.
         *
         * For divide faults:
         * Not calling panic at this point involves determining the CS:IP of the
         * faulting instruction, then doing two different things depending on
         * whether the CPU is 8088/8086/V20/V30 or 286/386+: the former trap
         * pushes the CS:IP following the DIV, while the latter pushes CS:IP of
         * the DIV instruction. Incrementing IP on 286+ would involve decoding
         * all forms of DIV, while allowing either would introduce undefined
         * behaviour as a result of an incorrect calcuation. So we panic.
         */
        panic("FAULT IN KERNEL");
    } else {
#if DEBUG
        struct uregs __far *user_stack;
        user_stack = _MK_FP(current->t_regs.ss, current->t_regs.sp);
        printk("CS:IP %04x:%04x\n", user_stack->cs, user_stack->ip);
#endif
        /* For user mode faults send SIGABRT to kill the process */
        sys_kill(current->pid, SIGABRT);    /* no SIGFPE so send SIGABRT */
    }
}
