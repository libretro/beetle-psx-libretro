/* Versions linked with the first libetc (SLPS-00001), whose VSync() keeps
 * no count of vertical blanks. VSync(0) masks the vertical blank's
 * interrupt (the BIOS's handler acknowledges it otherwise), clears its
 * bit in the interrupt status, waits for the bit to be set again or,
 * interlaced, for the field to change, and unmasks it; VSync(1) only
 * returns the lines since the last wait.
 *
 * So the patch keeps the count itself, in its own state: one each time it
 * waits for a blank as the library does, and between its waits so many as
 * whole fields' lines (263 at most each) have gone by since the blank it
 * last saw, on the root counter that counts the lines. Every call of
 * VSync() is the patch's, so its waits are where the game's were. The
 * library's count of lines at its last wait stays the library's. */

#define RR_OE_ISTAT   (*(volatile u32 *)0x1f801070)
#define RR_OE_IMASK   (*(volatile u32 *)0x1f801074)
#define RR_OE_GPUSTAT (*(volatile u32 *)0x1f801814)
#define RR_OE_LINE    (*(volatile u32 *)0x1f801110)
#define RR_OE_COUNT   (*(s32 *)RRA_VCOUNT)
/* the line count at the blank the count last took */
#define RR_OE_AT      (*(u32 *)(RRA_VCOUNT - 4))
#define RR_OE_FIELD   263u

static s32 rr_oe_count(void)
{
   u32 d = (RR_OE_LINE - RR_OE_AT) & 0xffff;
   if (d >= RR_OE_FIELD)
   {
      u32 n = d / RR_OE_FIELD;
      RR_OE_COUNT += (s32)n;
      RR_OE_AT     = (RR_OE_AT + n * RR_OE_FIELD) & 0xffff;
   }
   return RR_OE_COUNT;
}

/* The next blank, as the library waits for it */
static void rr_oe_blank(void)
{
   u32 mask = RR_OE_IMASK;
   u32 stat = RR_OE_GPUSTAT;
   RR_OE_IMASK = mask & ~1u;
   if (stat & 0x80000)
      while (!((stat ^ RR_OE_GPUSTAT) & 0x80000000))
         *(volatile u32 *)0x1f802060 = 0;
   else
   {
      RR_OE_ISTAT = ~1u;
      while (!(RR_OE_ISTAT & 1))
         *(volatile u32 *)0x1f802060 = 0;
   }
   RR_OE_IMASK = mask;
   RR_OE_COUNT++;
   RR_OE_AT = RR_OE_LINE & 0xffff;
}

#define VCOUNT      rr_oe_count()
#define VSYNC_V     (*(s32 *)RRA_VSYNC_V)
#define VSYNC_H     (*(u32 *)RRA_VSYNC_H)
#define RR_IDLE_TURN() rr_oe_blank()
