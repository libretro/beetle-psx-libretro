/* linktest: a PlayStation program that exchanges bytes with another
 * console over the link cable (SIO1), for tools/link_sio/run.sh.
 *
 * Each round: reset the port, set 8N1 at about 117 kbaud with DTR and
 * RTS up, wait for DSR (the other end's DTR) and a little more, then
 * send 256 bytes and take 256, polling the port. When the other end's DTR drops (its cable
 * pulled) the round ends and the next waits for DSR again.
 *
 * What it found is kept at 0x800F0000 (struct linktest_result), where
 * the harness reads it: state, rounds passed and failed, overruns, the
 * bytes of the last round and their count. No interrupt is used */

#define SIO_DATA (*(volatile unsigned char  *)0x1f801050)
#define SIO_STAT (*(volatile unsigned short *)0x1f801054)
#define SIO_MODE (*(volatile unsigned short *)0x1f801058)
#define SIO_CTRL (*(volatile unsigned short *)0x1f80105a)
#define SIO_BAUD (*(volatile unsigned short *)0x1f80105e)

#define STAT_TX_READY 0x0001
#define STAT_RX_READY 0x0002
#define STAT_OVERRUN  0x0010
#define STAT_DSR      0x0080

#define CTRL_RUN      0x0027 /* TXEN, DTR, RXEN, RTS */
#define CTRL_ACK      0x0010
#define CTRL_RESET    0x0040

#define LINKTEST_BYTES 256
#define LINKTEST_KEY   0x5a

enum
{
   LINKTEST_BOOTED  = 1,
   LINKTEST_WAITING = 2,  /* for DSR */
   LINKTEST_MOVING  = 3,  /* bytes */
   LINKTEST_DONE    = 4,  /* round over, until DSR drops */
   LINKTEST_DROPPED = 5   /* DSR dropped */
};

struct linktest_result
{
   unsigned char state;
   unsigned char rounds_good;
   unsigned char rounds_bad;
   unsigned char overruns;
   unsigned short received;
   unsigned short sent;
   unsigned char bytes[LINKTEST_BYTES];
};

#define RESULT ((volatile struct linktest_result *)0x800F0000)

static void linktest_round(void)
{
   unsigned received = 0, sent = 0, i, good = 1;

   SIO_CTRL = CTRL_RESET;
   SIO_MODE = 0x004e;               /* 8 data bits, 1 stop, x16 */
   SIO_BAUD = 18;                   /* 33868800 / (18 * 16) */
   SIO_CTRL = CTRL_RUN;

   RESULT->state    = LINKTEST_WAITING;
   RESULT->received = 0;
   RESULT->sent     = 0;
   while (!(SIO_STAT & STAT_DSR))
      ;
   /* and a while longer, for the other end to set its port up: one just
    * reset raises DTR as it boots, while this end may still be waiting
    * for it to drop */
   for (i = 0; i < 100000; i++)
      (void)SIO_STAT;

   RESULT->state = LINKTEST_MOVING;
   while (received < LINKTEST_BYTES || sent < LINKTEST_BYTES)
   {
      unsigned short stat = SIO_STAT;

      if (sent < LINKTEST_BYTES && (stat & STAT_TX_READY))
      {
         SIO_DATA = (unsigned char)(sent ^ LINKTEST_KEY);
         RESULT->sent = (unsigned short)++sent;
      }
      while (SIO_STAT & STAT_RX_READY)
      {
         unsigned char b = SIO_DATA;
         if (received < LINKTEST_BYTES)
            RESULT->bytes[received] = b;
         RESULT->received = (unsigned short)++received;
      }
      if (stat & STAT_OVERRUN)
      {
         RESULT->overruns++;
         SIO_CTRL = CTRL_RUN | CTRL_ACK;
      }
      if (!(stat & STAT_DSR))
         break;
   }

   for (i = 0; i < LINKTEST_BYTES; i++)
      if (i >= received || RESULT->bytes[i] != (unsigned char)(i ^ LINKTEST_KEY))
         good = 0;
   if (good)
      RESULT->rounds_good++;
   else
      RESULT->rounds_bad++;

   RESULT->state = LINKTEST_DONE;
   while (SIO_STAT & STAT_DSR)
      ;
   RESULT->state = LINKTEST_DROPPED;
}

void linktest_main(void)
{
   unsigned i;
   volatile unsigned char *r = (volatile unsigned char *)RESULT;

   for (i = 0; i < sizeof(struct linktest_result); i++)
      r[i] = 0;
   RESULT->state = LINKTEST_BOOTED;
   /* DTR stays down a while after a reset, as a console's would while
    * its BIOS boots, so the other end sees it drop */
   SIO_CTRL = CTRL_RESET;
   for (i = 0; i < 1000000; i++)
      (void)SIO_STAT;
   for (;;)
      linktest_round();
}
