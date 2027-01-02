/* mdec_words_test: the MDEC's fast paths against the plain ones, and what
 * it decodes against what a console did.
 *
 * - Two pictures that a PlayStation decoded (mdec_console.h), to the bit.
 * - A row's colours, in 24 and in 16 bits, against the sums they are for,
 *   for every chroma with every luma.
 * - The words that DMA moves many at a time against the same moved one by
 *   one: pictures of every depth, commands between them that drop what was
 *   not read, the decoder's clock at random. What is read, where it goes and
 *   the decoder's whole state after each step must be the same.
 */
#include <stdio.h>
#include <stdlib.h>

#include "mednafen/psx/mdec.c"
#include "mdec_console.h"

int32_t EventCycles = 128;

/* What mdec.c takes from the rest of the core */
void DMA_NoteActivity(void) { }
static int32_t dma_update(const int32_t timestamp) { return timestamp; }
int32_t (*DMA_Update)(const int32_t timestamp) = dma_update;
bool PSX_AnyEventVirtual(void) { return false; }
void PSX_WakeVirtual(bool from_cpu) { (void)from_cpu; }
void PSX_SetEventNT(const int type, const int32_t next_timestamp)
{
   (void)type;
   (void)next_timestamp;
}
int32_t psx_overclock_factor;
int32_t psx_overclock_rem[OVERCLOCK_REM_ROOM];
int MDFNSS_StateAction(void *st, int load, int data_only, SFORMAT *sf,
      const char *name)
{
   (void)st; (void)load; (void)data_only; (void)sf; (void)name;
   return 1;
}

#define RAM_WORDS 4096

struct whole
{
   int32_t  clock;
   unsigned phase;
   FastFIFO in, out;
   int8_t   y[8][8], cb[8][8], cr[8][8];
   uint32_t control, command, in_command;
   uint8_t  q[2][64];
   uint32_t qindex, mindex;
   int16_t  matrix[64], coeff[64];
   uint32_t scale, cindex, wb;
   uint32_t pix[48], pread, pcount;
   uint32_t counter, ry, rc, rw;
   uint32_t ram[RAM_WORDS];
   uint32_t at, moved;
};

static uint32_t ram[RAM_WORDS];
static uint32_t ram_at, moved;
static uint32_t rstate = 1;

static uint32_t rnd(void)
{
   rstate ^= rstate << 13;
   rstate ^= rstate >> 17;
   rstate ^= rstate << 5;
   return rstate;
}

static void take(struct whole *w)
{
   memset(w, 0, sizeof(*w));
   w->clock   = ClockCounter;
   w->phase   = MDRPhase;
   w->in      = InFIFO;
   w->out     = OutFIFO;
   memcpy(w->y, block_y, sizeof(w->y));
   memcpy(w->cb, block_cb, sizeof(w->cb));
   memcpy(w->cr, block_cr, sizeof(w->cr));
   w->control = Control;
   w->command = Command;
   w->in_command = InCommand;
   memcpy(w->q, QMatrix, sizeof(w->q));
   w->qindex  = QMIndex;
   w->mindex  = IDCTMIndex;
   memcpy(w->matrix, IDCTMatrix, sizeof(w->matrix));
   memcpy(w->coeff, Coeff, sizeof(w->coeff));
   w->scale   = QScale;
   w->cindex  = CoeffIndex;
   w->wb      = DecodeWB;
   memcpy(w->pix, PixelBuffer.pix32, sizeof(w->pix));
   w->pread   = PixelBufferReadOffset;
   w->pcount  = PixelBufferCount32;
   w->counter = InCounter;
   w->ry      = RAMOffsetY;
   w->rc      = RAMOffsetCounter;
   w->rw      = RAMOffsetWWS;
   memcpy(w->ram, ram, sizeof(w->ram));
   w->at      = ram_at;
   w->moved   = moved;
}

static void give(const struct whole *w)
{
   ClockCounter = w->clock;
   MDRPhase     = w->phase;
   InFIFO       = w->in;
   OutFIFO      = w->out;
   memcpy(block_y, w->y, sizeof(w->y));
   memcpy(block_cb, w->cb, sizeof(w->cb));
   memcpy(block_cr, w->cr, sizeof(w->cr));
   Control      = w->control;
   Command      = w->command;
   InCommand    = w->in_command != 0;
   memcpy(QMatrix, w->q, sizeof(w->q));
   QMIndex      = w->qindex;
   IDCTMIndex   = w->mindex;
   memcpy(IDCTMatrix, w->matrix, sizeof(w->matrix));
   IDCTStale    = true;
   memcpy(Coeff, w->coeff, sizeof(w->coeff));
   QScale       = (uint8_t)w->scale;
   CoeffIndex   = w->cindex;
   DecodeWB     = w->wb;
   memcpy(PixelBuffer.pix32, w->pix, sizeof(w->pix));
   PixelBufferReadOffset = w->pread;
   PixelBufferCount32    = w->pcount;
   InCounter    = (uint16_t)w->counter;
   RAMOffsetY   = (uint8_t)w->ry;
   RAMOffsetCounter = (uint8_t)w->rc;
   RAMOffsetWWS = (uint8_t)w->rw;
   memcpy(ram, w->ram, sizeof(w->ram));
   ram_at       = w->at;
   moved        = w->moved;
}

static void write_words(const uint32_t *words, uint32_t n, bool fast)
{
   while (n)
   {
      uint32_t done = fast ? MDEC_DMAWriteWords(words, n) : 0;
      if (!done)
      {
         MDEC_DMAWrite(*words);
         done = 1;
      }
      words += done;
      n     -= done;
   }
}

static void read_words(uint32_t n, bool fast)
{
   while (n)
   {
      uint32_t first = 0, last = 0, done = 0;

      if (fast)
      {
         done   = MDEC_DMAReadWords(ram, (RAM_WORDS - 1) * 4, ram_at, n,
               &first, &last);
         moved += done;
      }
      if (!done)
      {
         uint32_t offs = 0;
         uint32_t v    = MDEC_DMARead(&offs);
         ram[((ram_at + (offs << 2)) >> 2) & (RAM_WORDS - 1)] = v;
         done          = 1;
      }
      ram_at += done * 4;
      n      -= done;
   }
}

static uint32_t word(void)
{
   uint32_t v = 0, i;

   for (i = 0; i < 2; i++)
   {
      uint32_t half = rnd() % 4 == 0 ? 0xFE00
         : ((rnd() % 8) << 10) | (rnd() & 0x3FF);
      if (rnd() % 64 == 0)
         half = rnd() & 0xFFFF;
      v = v >> 16 | half << 16;
   }
   return v;
}

static int test_words(void)
{
   static struct whole before, slow, fast;
   uint32_t words[32], left = 0, step, i, all = 0;

   MDEC_Power();
   Control = 3u << 29;
   for (step = 0; step < 400000; step++)
   {
      const uint32_t kind = rnd() % 8;
      const uint32_t n    = 1 + rnd() % 32;
      const int32_t clock = (int32_t)(rnd() % 600);

      for (i = 0; i < n; i++)
      {
         if (!left)
         {
            const uint32_t what = rnd() % 16;
            left     = what == 0 ? 32 : what == 1 ? 16 : rnd() % 300 + 1;
            words[i] = what == 0 ? 3u << 29 : what == 1 ? 2u << 29
               : 1u << 29 | (rnd() & 0xF) << 25 | left;
         }
         else
         {
            words[i] = word();
            left--;
         }
      }

      take(&before);
      for (i = 0; i < 2; i++)
      {
         if (i)
         {
            take(&slow);
            give(&before);
         }
         if (kind < 3)
            write_words(words, n, i != 0);
         else if (kind < 6)
            read_words(n, i != 0);
         else
            MDEC_Run(clock);
      }
      take(&fast);
      all         += fast.moved - before.moved;
      fast.moved   = slow.moved;
      if (memcmp(&slow, &fast, sizeof(slow)))
      {
         printf("mdec_words: FAIL at step %u, kind %u, %u words\n",
               (unsigned)step, (unsigned)kind, (unsigned)n);
         return 1;
      }
   }
   printf("mdec_words: %u words read many at a time as one by one\n",
         (unsigned)all);
   return all < 100000;
}

static int test_colours(void)
{
   int y, b, r, i;

   for (b = -128; b < 128; b++)
      for (r = -128; r < 128; r++)
      {
         /* every luma, at every place in the row in turn */
         for (y = -128; y < 128; y += 8)
         {
            uint8_t  want24[24], got24[24];
            uint16_t want16[8], got16[8];
            const uint8_t  x24 = (r & 1) ? 0x80 : 0;
            const uint16_t x16 = (uint16_t)(((r & 1) ? 0x8000 : 0)
                  | ((b & 1) ? 0x4210 : 0));
            int8_t   luma[8], cb[4], cr[4];

            for (i = 0; i < 8; i++)
               luma[i] = (int8_t)(y + ((i + b + r) & 7));
            for (i = 0; i < 4; i++)
            {
               cb[i] = (int8_t)(b ^ (i * 85));
               cr[i] = (int8_t)(r ^ (i * 51));
            }
            for (i = 0; i < 8; i++)
            {
               int red, green, blue;
               YCbCr_to_RGB(luma[i], cb[i >> 1], cr[i >> 1],
                     &red, &green, &blue);
               want24[i * 3 + 0] = (uint8_t)(RGB_Halves8(red) ^ x24);
               want24[i * 3 + 1] = (uint8_t)(RGB_Halves8(green) ^ x24);
               want24[i * 3 + 2] = (uint8_t)(RGB_Halves8(blue) ^ x24);
               want16[i] = (uint16_t)(x16 ^ RGB_to_RGB555(red, green, blue));
            }
#if defined(__SSE2__) || defined(MDEC_HAVE_NEON)
            EncodeRow24(luma, cb, cr, x24, got24);
            EncodeRow16(luma, cb, cr, x16, got16);
#else
            memcpy(got24, want24, sizeof(got24));
            memcpy(got16, want16, sizeof(got16));
#endif
            if (memcmp(want24, got24, sizeof(got24))
                  || memcmp(want16, got16, sizeof(got16)))
            {
               printf("mdec_words: FAIL: the colours of y %d, cb %d, cr %d\n",
                     y, b, r);
               return 1;
            }
         }
      }
   printf("mdec_words: colours OK\n");
   return 0;
}

/* The words decoded to @n words of ram, in the order they are shown */
static void decode(uint32_t command, const uint16_t *halves, uint32_t count, uint32_t n)
{
   uint32_t i, at = 0;

   memset(ram, 0, sizeof(ram));
   MDEC_Power();
   Control = 3u << 29;
   MDEC_DMAWrite(2u << 29 | 1);
   MDEC_Run(128);
   for (i = 0; i < 32; i++, MDEC_Run(128))
      MDEC_DMAWrite(console_quant[i * 4] | console_quant[i * 4 + 1] << 8
            | console_quant[i * 4 + 2] << 16 | (uint32_t)console_quant[i * 4 + 3] << 24);
   MDEC_DMAWrite(3u << 29);
   MDEC_Run(128);
   for (i = 0; i < 32; i++, MDEC_Run(128))
      MDEC_DMAWrite(console_scale[i * 2] | (uint32_t)console_scale[i * 2 + 1] << 16);
   MDEC_DMAWrite(1u << 29 | command | count / 2);
   for (i = 0; i < 100000 && at < n; i++)
   {
      MDEC_Run(128);
      if (count && InFIFO.in_count < 8)
      {
         MDEC_DMAWrite(halves[0] | (uint32_t)halves[1] << 16);
         halves += 2;
         count  -= 2;
      }
      if (OutFIFO.in_count)
      {
         uint32_t offs = 0;
         uint32_t v    = MDEC_DMARead(&offs);
         ram[(at + offs) & (RAM_WORDS - 1)] = v;
         at++;
      }
   }
}

static int test_console(void)
{
   int i, wrong = 0, colour = 0;

   decode(1u << 27, console_mono_in,
         sizeof(console_mono_in) / sizeof(console_mono_in[0]), 16);
   for (i = 0; i < 64; i++)
      wrong += ((ram[i / 4] >> (i % 4 * 8)) & 0xFF) != console_mono_out[i];
   printf("mdec_words: %d of 64 pixels are not the console's\n", wrong);

   decode(3u << 27, console_colour_in,
         sizeof(console_colour_in) / sizeof(console_colour_in[0]), 128);
   for (i = 0; i < 256; i++)
      colour += ((ram[i / 2] >> (i % 2 * 16)) & 0xFFFF) != console_colour_out[i];
   printf("mdec_words: %d of 256 pixels in colour are not\n", colour);
   wrong += colour;
   if (wrong)
      printf("mdec_words: FAIL: not what a console decodes\n");
   return wrong != 0;
}

int main(void)
{
   return test_console() | test_colours() | test_words();
}
