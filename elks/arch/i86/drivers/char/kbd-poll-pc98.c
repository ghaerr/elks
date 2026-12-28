/*
 * Polling keyboard driver
 *
 * Calls conio_poll to get kbd input
 */
#include <linuxmt/config.h>
#include <linuxmt/timer.h>
#include <linuxmt/sched.h>
#include "console.h"
#include "conio.h"
#include "conio-pc98-asm.h"

char kbd_name[] = "polling";

static void restart_timer(void);

/*
 * Poll for keyboard character
 * Decodes non-zero high byte into arrow/fn keys
 */
static void kbd_timer(int data)
{
    int dav, extra = 0;
    int grph, f6_f1;

    grph = peekb(0x53A, 0) & 0x08;

    if ((dav = conio_poll()) || grph) {
        if (dav & 0xFF)
            Console_conin(dav & 0x7F);
        else {
            dav = (dav >> 8) & 0xFF;

            if (grph) {       /* GRPH key */
                f6_f1 = peekb(0x536, 0) & 0xFC;
                if (f6_f1 == 0x04)              /* GRPH-F1 */
                    Console_set_vc(0x00);
                else if (f6_f1 == 0x08)         /* GRPH-F2 */
                    Console_set_vc(0x01);
                else if (f6_f1 == 0x10)         /* GRPH-F3 */
                    Console_set_vc(0x02);
            } else if (dav >= 0x62 && dav < 0x6C) {     /* Function keys */
                dav = dav - 0x62 + 'a';
                Console_conin(033);
                Console_conin(dav);
            } else {
                if (dav & 0x4)
                    dav = 'A';  /* up */
                else if (dav & 0x20)
                    dav = 'B';  /* down */
                else if (dav & 0x10)
                    dav = 'C';  /* right */
                else if (dav & 0x8)
                    dav = 'D';  /* left */
                else if (dav & 0x80) {          /* Roll Down for PC-98 */
                    dav = '5';  /* pgup */
                    extra = '~';
                } else if (dav & 0x40) {        /* Roll Up for PC-98 */
                    dav = '6';  /* pgdn */
                    extra = '~';
                } else
                    dav = 0;

                if (dav) {
                    Console_conin(033);
                    Console_conin('[');
                    Console_conin(dav);
                    if (extra)
                        Console_conin(extra);
                }
            }
        }
    }
    restart_timer();
}

static void restart_timer(void)
{
    static struct timer_list timer;

    timer.tl_expires = jiffies + (8 * HZ/100); /* every 8/100 second*/
    timer.tl_function = kbd_timer;
    add_timer(&timer);
}


void kbd_init(void)
{
    conio_init();
    restart_timer();
}
