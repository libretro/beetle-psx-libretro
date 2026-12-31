/* A value with no precise position is kept as none at all, but where the
 * CPU mode's arithmetic may want it. Random loads, stores and moves of
 * every width run with and without that mode, over the same words, with
 * projected corners among them. The GPU gets the same vertex of every word
 * either way, or without the mode a precise one that is the word's own where
 * the mode has lost it, and a word stored plain has no entry.
 *
 * Then again, without the mode, by what the interpreter calls (pgxp_plain.h
 * and the value on its way to the register), through every segment: every
 * vertex is the first run's.
 *
 * And a corner stored to a device's register: the word has no entry after,
 * nor the register a read of it goes to, but at the GPU's port, where the
 * GPU finds it. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../pgxp/pgxp_cpu.h"
#include "../../pgxp/pgxp_gpu.h"
#include "../../pgxp/pgxp_gte.h"
#include "../../pgxp/pgxp_main.h"
#include "../../pgxp/pgxp_mem.h"
#include "../../pgxp/pgxp_plain.h"
#include "../../pgxp/pgxp_value.h"
#include "../../mednafen/psx/psx_mem.h"

#define MODES (PGXP_MODE_MEMORY | PGXP_MODE_GTE | PGXP_TEXTURE_CORRECTION)
#define BASE  0x80010000u
#define WORDS 24u
#define REGS  6u
#define STEPS 400000u

static uint8_t  bytes[0x200000];
static MultiAccessSizeMem ram;
static uint32_t reg[REGS + 1], sxy[3], seed;
static OGLVertex got[3][STEPS / 4];
static uint32_t words[STEPS / 4];
static unsigned long precise, plain;

static uint32_t rnd(void)
{
   seed ^= seed << 13;
   seed ^= seed >> 17;
   seed ^= seed << 5;
   return seed >> 3;
}

static uint32_t get(uint32_t w)
{
   const uint8_t *p = bytes + (BASE & 0x1FFFFFu) + 4 * w;
   return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
      | ((uint32_t)p[3] << 24);
}

static void put(uint32_t w, uint32_t v)
{
   uint8_t *p = bytes + (BASE & 0x1FFFFFu) + 4 * w;
   p[0] = (uint8_t)v;
   p[1] = (uint8_t)(v >> 8);
   p[2] = (uint8_t)(v >> 16);
   p[3] = (uint8_t)(v >> 24);
}

static void vertex_of(OGLVertex *v, uint32_t word, uint32_t addr)
{
   PGXP_value *p = ReadMem(addr);
   if (p)
      PGXP_WriteFIFO(p, 0);
   else
      PGXP_InvalidateFIFO(0);
   PGXP_WriteCB(PGXP_ReadFIFO(0), 0);
   PGXP_GetVertex(0, &word, v, 0, 0);
   precise += v->valid_w != 0;
}

/* Whether v is the corner of a word with a fraction */
static int is_words(const OGLVertex *v, uint32_t word)
{
   const float x = v->x - (float)(((int32_t)(word << 21)) >> 21);
   const float y = v->y - (float)(((int32_t)(word << 5)) >> 21);
   return x > -1.f && x < 1.f && y > -1.f && y < 1.f;
}

/* The load's delay ends, with the register or without */
static void commit(uint32_t t)
{
   PGXP_CPU_CommitLoad(t, reg[t], 0);
}

static void run(unsigned way)
{
   static const uint32_t segment[3] = { 0x80000000u, 0xA0000000u, 0 };
   uint32_t step;
   PGXP_Init();
   PGXP_SetModes(way == 1 ? MODES | PGXP_MODE_CPU : MODES);
   memset(bytes, 0, sizeof(bytes));
   ram.data8 = bytes;
   ram.size  = sizeof(bytes);
   MainRAM = &ram;
   memset(reg, 0, sizeof(reg));
   memset(sxy, 0, sizeof(sxy));
   seed = 0x1234567u;
   for (step = 0; step < STEPS; step++)
   {
      const uint32_t w = rnd() % WORDS, t = 1 + rnd() % REGS;
      const uint32_t hi = rnd() & 1, rt = t << 16;
      const uint32_t at = (way == 2 ? (BASE & 0x1FFFFFFFu) | segment[step % 3]
            : BASE) + 4 * w;
      const uint32_t sh = 16 * hi;
      switch (rnd() % 13)
      {
      case 0: case 1: /* LW */
         reg[t] = get(w);
         if (way == 2)
         {
            PGXP_LoadWord(0x8C000000u | rt, get(w), at);
            commit(t);
         }
         else
            PGXP_CPU_LW(0x8C000000u | rt, get(w), at);
         break;
      case 2: case 3: /* SW */
         put(w, reg[t]);
         if (way == 2)
            PGXP_StoreWord(0xAC000000u | rt, reg[t], at);
         else
            PGXP_CPU_SW(0xAC000000u | rt, reg[t], at);
         break;
      case 4: /* LH */
         reg[t] = (uint32_t)(int32_t)(int16_t)(get(w) >> sh);
         if (way == 2)
         {
            PGXP_LoadHalf(0x84000000u | rt, reg[t], at + 2 * hi,
                  (reg[t] & 0x8000u) ? -1.f : 0.f);
            commit(t);
         }
         else
            PGXP_CPU_LH(0x84000000u | rt, (uint16_t)reg[t], at + 2 * hi);
         break;
      case 5: /* LHU */
         reg[t] = (get(w) >> sh) & 0xFFFFu;
         if (way == 2)
         {
            PGXP_LoadHalf(0x94000000u | rt, reg[t], at + 2 * hi, 0.f);
            commit(t);
         }
         else
            PGXP_CPU_LHU(0x94000000u | rt, (uint16_t)reg[t], at + 2 * hi);
         break;
      case 6: case 7: /* SH */
         put(w, (get(w) & ~(0xFFFFu << sh)) | ((reg[t] & 0xFFFFu) << sh));
         if (way == 2)
            PGXP_StoreHalf(0xA4000000u | rt, reg[t], at + 2 * hi);
         else
            PGXP_CPU_SH(0xA4000000u | rt, (uint16_t)reg[t], at + 2 * hi);
         break;
      case 8: /* LBU */
         reg[t] = (get(w) >> sh) & 0xFFu;
         if (way == 2)
         {
            PGXP_LoadByte(0x90000000u | rt, reg[t], at + 2 * hi);
            commit(t);
         }
         else
            PGXP_CPU_LBU(0x90000000u | rt, (uint8_t)reg[t], at + 2 * hi);
         break;
      case 9: /* SB */
         put(w, (get(w) & ~(0xFFu << sh)) | ((reg[t] & 0xFFu) << sh));
         if (way == 2)
            PGXP_StoreByte(0xA0000000u | rt, reg[t], at + 2 * hi);
         else
            PGXP_CPU_SB(0xA0000000u | rt, (uint8_t)reg[t], at + 2 * hi);
         break;
      case 10: /* a corner is projected, and stored or read */
      {
         const float x = (float)(rnd() % 6000) / 16.f - 40.f;
         const float y = (float)(rnd() % 4000) / 16.f - 10.f;
         sxy[0] = sxy[1];
         sxy[1] = sxy[2];
         sxy[2] = ((uint32_t)(int32_t)x & 0xFFFFu)
            | ((uint32_t)(int32_t)y << 16);
         PGXP_pushSXYZ2f(x, y, (float)(200 + rnd() % 3000), sxy[2]);
         if (hi)
         {
            put(w, sxy[2]);
            PGXP_GTE_SWC2(0xE8000000u | (14u << 16), sxy[2], at);
         }
         else
         {
            reg[t] = sxy[2];
            PGXP_GTE_MFC2(0x48000000u | rt | (14u << 11), sxy[2], sxy[2]);
         }
         break;
      }
      case 11: /* a number no one projected */
         reg[t] = rnd() ^ (rnd() << 9);
         PGXP_CPU_LBU(0x90000000u | rt, (uint8_t)reg[t], at);
         break;
      default: /* addu rd, rs, $zero */
      {
         const uint32_t d = 1 + rnd() % REGS;
         if (d != t)
         {
            reg[d] = reg[t];
            PGXP_CPU_ADDU_Identity((t << 21) | (d << 11), reg[t], reg[t]);
         }
         break;
      }
      }
      if (step % 4 == 3)
      {
         const uint32_t r = rnd() % WORDS;
         if (!way)
            plain += !ReadMem(BASE + 4 * r);
         words[step / 4] = get(r);
         vertex_of(&got[way][step / 4], get(r), BASE + 4 * r);
      }
   }
}

/* Corners to the devices' registers, by every store of a word or half */
static int devices(void)
{
   static const uint32_t segment[3] = { 0x1F801000u, 0x9F801000u, 0xBF801000u };
   const uint32_t rt = 2u << 16;
   uint32_t at;
   PGXP_Init();
   PGXP_SetModes(MODES);
   for (at = 0; at < 0x2000u; at += 4)
   {
      const uint32_t addr = segment[(at >> 2) % 3] + at;
      const int      port = at == 0x810u;
      unsigned way;
      for (way = 0; way < 6; way++)
      {
         const uint32_t word = 0x00400030u;
         PGXP_pushSXYZ2f(48.25f, 64.5f, 900.f, word);
         PGXP_GTE_MFC2(0x48000000u | rt | (14u << 11), word, word);
         if (way & 1)
            PGXP_CPU_SW(0xAC000000u | rt, word, addr);
         else
            PGXP_StoreWord(0xAC000000u | rt, word, addr);
         if ((ReadMem(addr) != NULL) != port)
            return printf("plain: a word stored at %08lx: FAIL\n",
                  (unsigned long)addr), 1;
         if (way & 4)
            PGXP_LoadDeviceWord(0x8C000000u | rt, word, addr);
         else if (way & 2)
            PGXP_CPU_LW(0x8C000000u | rt, word, addr);
         else
         {
            PGXP_LoadWord(0x8C000000u | rt, word, addr);
            PGXP_CPU_CommitLoad(2, word, 0);
         }
         if ((CPU_reg[2].flags != 0) != port)
            return printf("plain: a word read at %08lx: FAIL\n",
                  (unsigned long)addr), 1;
         PGXP_GTE_MFC2(0x48000000u | rt | (14u << 11), word, word);
         if (way & 1)
            PGXP_CPU_SH(0xA4000000u | rt, (uint16_t)word, addr);
         else
            PGXP_StoreHalf(0xA4000000u | rt, word, addr);
         if (!port && ReadMem(addr))
            return printf("plain: a half stored at %08lx: FAIL\n",
                  (unsigned long)addr), 1;
      }
   }
   return 0;
}

int main(void)
{
   uint32_t i;
   unsigned long worse = 0, better = 0, other = 0;
   run(0);
   run(1);
   run(2);
   if (devices())
      return 1;
   for (i = 0; i < STEPS / 4; i++)
   {
      const OGLVertex *a = &got[0][i], *b = &got[1][i], *c = &got[2][i];
      other += a->x != c->x || a->y != c->y || a->w != c->w
            || a->valid_w != c->valid_w;
      if (a->x == b->x && a->y == b->y && a->w == b->w
            && a->valid_w == b->valid_w)
         continue;
      /* Nothing the mode had is lost: only a place it had not, or the
       * depth of the same place */
      if (is_words(a, words[i]) && (!b->valid_w || !a->valid_w
               || a->w == b->w) && a->valid_w >= b->valid_w
            && (b->x == (float)(((int32_t)(words[i] << 21)) >> 21)
               || a->x == b->x)
            && (b->y == (float)(((int32_t)(words[i] << 5)) >> 21)
               || a->y == b->y))
         better++;
      else
         worse++;
   }
   printf("plain: %lu vertices, %lu precise, %lu words without an entry, "
         "%lu gained, %lu lost, %lu another from the interpreter\n",
         (unsigned long)(STEPS / 4), precise / 3, plain, better, worse, other);
   if (worse || other || precise < STEPS / 40 || plain < STEPS / 40)
   {
      printf("FAIL\n");
      return 1;
   }
   return 0;
}
