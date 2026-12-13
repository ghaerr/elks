/*
 * 286/386+ real -> protected mode switch and auxillary routines.
 *
 * Called as last step in gdt_init(), after GDT initialization. enable_protected_mode()
 * is passed the two lgdt/lidt operands, which are the physical addresses of
 * the GDT and IDT.
 * The GDT kernel selectors used are:
 *     SEL_KCODE = GDT[1] kernel code, base = kernel_cs << 4
 *     SEL_KDATA = GDT[2] kernel data, base = kernel_ds << 4
 * Both bases equal the kernel's real-mode segments, so the same offsets resolve
 * to the same physical addresses across the switch (CS:IP and SS:SP stay valid).
 *
 * NOTE: enters PM with interrupts OFF.  gdt_init() has filled the IDT:
 * every vector points at pm_fault_stub (report on COM1 + halt) until irq_init()
 * installs the real IRQ/syscall handlers.  ftext has its own descriptor
 * and far-call selectors.
 */
#include <arch/segment.h>

        .arch   i286, nojumps
        .code16
        .text
        .global enable_protected_mode

// void pm_enable(struct dtr *gdtr, struct dtr *idtr);
enable_protected_mode:
        push    %bp
        mov     %sp,%bp
        cli                     // no interrupts before or after the transition
        pushf                   // save flag word w/interrupts disabled

        mov     4(%bp),%bx      // bx -> gdtr { word limit; long base }
        lgdt    (%bx)
        mov     6(%bp),%bx      // bx -> idtr (empty for now)
        lidt    (%bx)

        smsw    %ax             // 286: enter PM via LMSW (no mov-to-CR0)
        or      $1,%ax          // set PE
        lmsw    %ax             // *** now in protected mode ***

        ljmp    $SEL_KCODE,$pm_cs // load CS = kernel code selector, flush prefetch
pm_cs:
        mov     $SEL_KDATA,%ax  // kernel data selector
        mov     %ax,%ds
        mov     %ax,%es
        mov     %ax,%ss         // SS base = kernel_ds<<4 (same phys as real-mode SS)

        popf                    // restore flag word, interrupts remain disabled
        pop     %bp
        ret                     // return (in PM) to gdt_init -> crt0 -> start_kernel

// PM default CPU exception vectors
// IDT vectors 0..31 point to pm_fault_vector + vec*8, the rest to pm_fault_vector32.
// Each stub pushes its vector then jumps to the C pm_fault_panic reporter.

        .balign 2
        .global pm_fault_vector
        .extern pm_fault_panic
        .extern istack
pm_fault_vector:                // first 32 IDT entries report vector numbers 0..31
        .set    fltv, 0
        .rept   32
        .if fltv == 8 || (fltv >= 10 && fltv <= 14) || fltv == 17
        nop; nop                // exceptions with an error word already pushed on stack
        .else
        push    $0
        .endif
        push    $fltv
        .byte   0xe9            // jmp pm_fault
        .word   pm_fault - (. + 2)
        nop
        .set    fltv, fltv + 1
        .endr
pm_fault_vector32:              // IDT entries 32+ all point here
        push    $0
        push    $0xFFFF         // remainder vectors report vector FFFF
pm_fault:
        push    %es
        push    %ds
        mov     %sp,%bx         // SS:SP -> CX:BX
        mov     %ss,%cx
        mov     %cx,%es         // save fault stack segment
        mov     $SEL_KDATA,%ax  // KERNEL_DS
        mov     %ax,%ds
        mov     %ax,%ss         // switch to interrupt stack forces SS = DS CLI, no return
        mov     $istack,%sp
        // push arguments to C pm_fault_panic reporter function
        push    %es:12(%bx)     // flags
        push    %es:10(%bx)     // CS
        push    %es:8(%bx)      // IP
        push    %es:6(%bx)      // error
        push    %es:4(%bx)      // vector
        push    %es:2(%bx)      // original ES
        push    %es:(%bx)       // original DS
        mov     %ax,%es
        call    pm_fault_panic
        // no return

// send AL to COM1. Used as early_putchar before console init.
        .global putc_ser
putc_ser:
        push    %ax
        push    %dx
        mov     %al,%ah
8:      mov     $0x3FD,%dx      // LSR
        inb     %dx,%al
        test    $0x20,%al       // THR empty?
        jz      8b
        mov     $0x3F8,%dx      // THR
        mov     %ah,%al
        outb    %al,%dx
        pop     %dx
        pop     %ax
        ret
