/*
 * direct console video output for PC-98.
 */

#define A98_DEFAULT	0xE1

static void SetDisplayPage(Console * C)
{
}

static void PositionCursor(Console * C)
{
    unsigned int Pos;

    Pos = C->cx + C->Width * C->cy + C->vseg_offset;
    cursor_set(Pos * 2);
}

static void DisplayCursor(Console * C, int onoff)
{
    if (onoff)
        cursor_on();
    else
        cursor_off();
}

static word_t conv_pcattr(word_t attr)
{
    static unsigned char grb[8] = {0x00, 0x20, 0x80, 0xA0, 0x40, 0x60, 0xC0, 0xE0};

    word_t attr98;
    unsigned char fg_grb;
    unsigned char bg_grb;

    fg_grb = grb[attr & 0x7];
    bg_grb = grb[(attr & 0x70) >> 4];

    if ((fg_grb == 0) && (bg_grb == 0))
        attr98 = fg_grb;        /* No display */
    else if (bg_grb != 0)
        attr98 = 0x05 | bg_grb; /* Use bg color and invert */
    else
        attr98 = 0x01 | fg_grb; /* Use fg color */

    return attr98;
}

static void VideoWrite(Console * C, int c)
{
    word_t addr;
    word_t attr;

    addr = (C->cx + C->cy * C->Width) << 1;
    attr = (C->attr == A_DEFAULT) ? A98_DEFAULT : conv_pcattr(C->attr);

    pokew(addr, (seg_t) C->vseg+C->aoff, attr);
    pokew(addr, (seg_t) C->vseg, c & 255);
}

static void ClearRange(Console * C, int x, int y, int xx, int yy)
{
    __u16 *vp;
    word_t attr;

    attr = (C->attr == A_DEFAULT) ? A98_DEFAULT : conv_pcattr(C->attr);

    xx = xx - x + 1;
    vp = (__u16 *)((__u16)(x + y * C->Width) << 1);
    do {
        for (x = 0; x < xx; x++) {
            pokew((word_t) vp, C->vseg+C->aoff, attr);
            pokew((word_t) (vp++), (seg_t) C->vseg, (word_t) ' ');
        }
        vp += (C->Width - xx);
    } while (++y <= yy);
}

static void ScrollUp(Console * C, int y)
{
    __u16 *vp;
    int MaxRow = C->Height - 1;
    int MaxCol = C->Width - 1;

    vp = (__u16 *)((__u16)(y * C->Width) << 1);
    if ((unsigned int)y < MaxRow) {
        fmemcpyb(vp, C->vseg+C->aoff, vp + C->Width, C->vseg+C->aoff, (MaxRow - y) * (C->Width << 1));
        fmemcpyb(vp, C->vseg, vp + C->Width, C->vseg, (MaxRow - y) * (C->Width << 1));
    }
    ClearRange(C, 0, MaxRow, MaxCol, MaxRow);
}

static void ScrollDown(Console * C, int y)
{
    __u16 *vp;
    int MaxRow = C->Height - 1;
    int MaxCol = C->Width - 1;
    int yy = MaxRow;

    vp = (__u16 *)((__u16)(yy * C->Width) << 1);
    while (--yy >= y) {
        fmemcpyb(vp, C->vseg+C->aoff, vp - C->Width, C->vseg+C->aoff, C->Width << 1);
        fmemcpyb(vp, C->vseg, vp - C->Width, C->vseg, C->Width << 1);
        vp -= C->Width;
    }
    ClearRange(C, 0, y, MaxCol, y);
}
