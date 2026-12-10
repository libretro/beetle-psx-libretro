/* Geometry Correction's writes for the games that copy a polygon's
 * corners through CPU registers (scus94301/gen_geom.py makes them):
 * Wipeout's and Ridge Racer Revolution's tables, checked on the host
 * for what the core relies on when it puts them in a running game.
 *
 * - The writes are in order, one to a word, in the game's renderer.
 * - Each puts one of a few things in place of one of a few:
 *     a jump into the patch's own code, or a nop, for a sw;
 *     lwc2 for the mtc2 of the same GTE register;
 *     lwc2 or swc2 for a lw or a sw (a copy made through the GTE in
 *       place);
 *     addiu of the same register, base and offset for a lw (where the
 *       vertex is, in place of the vertex).
 * - The code is one piece after the other, each: lui $at; swc2 12 to the
 *   word the patch keeps SXY0 in; a lwc2 12 / swc2 12 for each corner;
 *   a jump back with lwc2 12 from that word in its delay slot.
 * - Every jump of the writes leads to the start of one piece and that
 *   piece comes back two words after it; the corners the piece stores
 *   are those of the sw the writes took out there (the jump's and the
 *   nops' after it): as many, to the same register, at the same offsets.
 *
 * Plain C89: cc -std=c89 -I. tools/patch_manager/geom_writes_test.c */
#include <stdio.h>
#include <stdint.h>

/* as patch_manager.h has it */
typedef struct patch_manager_write
{
   uint32_t address;
   uint32_t value;
   uint32_t original;
} patch_manager_write_t;

#include "patch_manager/scus94301/wo_geom_code.h"
#include "patch_manager/slus00214/rrr_geom_code.h"

#define COUNT(a) ((unsigned)(sizeof(a) / sizeof((a)[0])))

static int geom_test_failures;

static void geom_check(int ok, const char *game, const char *what,
      uint32_t at)
{
   if (!ok)
   {
      printf("FAIL: %s: %s (0x%08lX)\n", game, what, (unsigned long)at);
      geom_test_failures++;
   }
}

#define OP(w)   ((w) >> 26)
#define RS(w)   (((w) >> 21) & 31u)
#define RT(w)   (((w) >> 16) & 31u)
#define RD(w)   (((w) >> 11) & 31u)
#define IMM(w)  ((w) & 0xFFFFu)
#define OP_J    2u
#define OP_ADDIU 9u
#define OP_LUI  15u
#define OP_LW   0x23u
#define OP_SW   0x2Bu
#define OP_LWC2 0x32u
#define OP_SWC2 0x3Au
#define IS_MTC2(w) (((w) & 0xFFE007FFu) == 0x48800000u)
#define JUMP_TO(w) (0x80000000u | (((w) & 0x03FFFFFFu) << 2))

static const patch_manager_write_t *geom_write_at(
      const patch_manager_write_t *writes, unsigned n, uint32_t address)
{
   unsigned i;
   for (i = 0; i < n; i++)
      if (writes[i].address == address)
         return &writes[i];
   return NULL;
}

static void geom_game(const char *game, const uint32_t *code, unsigned ncode,
      uint32_t code_at, uint32_t param_at,
      const patch_manager_write_t *writes, unsigned nwrites,
      uint32_t lo, uint32_t hi)
{
   unsigned i, jumps = 0, pieces = 0;
   uint32_t save = (param_at + 4u) & 0xFFFFu;

   for (i = 0; i < nwrites; i++)
   {
      uint32_t a = writes[i].address, v = writes[i].value;
      uint32_t o = writes[i].original;
      geom_check(!(a & 3u) && a >= lo && a < hi, game,
            "a write is a word of the renderer's", a);
      geom_check(!i || a > writes[i - 1].address, game,
            "the writes are in order, one to a word", a);
      geom_check(v != o, game, "a write changes its word", a);
      if (!v)
         geom_check(OP(o) == OP_SW, game, "a nop takes a sw's place", a);
      else if (OP(v) == OP_J)
      {
         jumps++;
         geom_check(OP(o) == OP_SW, game, "a jump takes a sw's place", a);
         geom_check(JUMP_TO(v) >= code_at
               && JUMP_TO(v) < code_at + 4u * ncode, game,
               "a jump leads into the patch's code", a);
      }
      else if (OP(v) == OP_LWC2 && IS_MTC2(o))
         geom_check(RT(v) == RD(o) && RT(v) >= 12u && RT(v) <= 14u, game,
               "lwc2 loads the register the mtc2 did", a);
      else if (OP(v) == OP_LWC2 || OP(v) == OP_SWC2)
         geom_check((OP(o) == OP_LW || OP(o) == OP_SW)
               && RT(v) >= 12u && RT(v) <= 14u, game,
               "a copy through the GTE takes a lw's or a sw's place", a);
      else if (OP(v) == OP_ADDIU)
         geom_check(OP(o) == OP_LW && RS(v) == RS(o) && RT(v) == RT(o)
               && IMM(v) == IMM(o), game,
               "addiu gives where the lw loaded from", a);
      else
         geom_check(0, game, "a write is of a kind known here", a);
   }

   /* the code, a piece at a time */
   i = 0;
   while (i < ncode)
   {
      uint32_t start = code_at + 4u * i, back, prim = 32u;
      uint32_t offs[4];
      unsigned corners = 0, k, taken = 0;
      const patch_manager_write_t *w;
      if (i + 4 > ncode || code[i] != ((OP_LUI << 26) | (1u << 16)
               | (code_at >> 16))
            || code[i + 1] != ((OP_SWC2 << 26) | (1u << 21) | (12u << 16)
               | save))
      {
         geom_check(0, game, "a piece begins by keeping SXY0", start);
         return;
      }
      i += 2;
      while (i + 1 < ncode && OP(code[i]) == OP_LWC2 && RT(code[i]) == 12u
            && OP(code[i + 1]) == OP_SWC2 && RT(code[i + 1]) == 12u
            && RS(code[i]) != 1u)
      {
         if (corners < 4)
            offs[corners] = IMM(code[i + 1]);
         geom_check(prim == 32u || prim == RS(code[i + 1]), game,
               "a piece's corners go to one polygon", start);
         prim = RS(code[i + 1]);
         corners++;
         i += 2;
      }
      geom_check(corners == 3 || corners == 4, game,
            "a piece copies three or four corners", start);
      if (i + 2 > ncode || OP(code[i]) != OP_J
            || code[i + 1] != ((OP_LWC2 << 26) | (1u << 21) | (12u << 16)
               | save))
      {
         geom_check(0, game, "a piece ends by jumping back, SXY0 as it was",
               start);
         return;
      }
      back = JUMP_TO(code[i]);
      i += 2;
      pieces++;
      w = geom_write_at(writes, nwrites, back - 8u);
      geom_check(w && OP(w->value) == OP_J && JUMP_TO(w->value) == start,
            game, "a piece comes back two words after the jump to it",
            start);
      if (!w || corners > 4)
         continue;
      /* the sw the writes took out there: the jump's, and the nops' in
       * the words after it */
      for (; w < writes + nwrites && w->address < back - 8u + 48u; w++)
      {
         unsigned found = 0;
         if (w->address != back - 8u && w->value)
            continue;
         if (OP(w->original) != OP_SW)
            continue;
         for (k = 0; k < corners; k++)
            if (offs[k] == IMM(w->original) && RS(w->original) == prim)
               found = 1;
         geom_check(found, game,
               "a sw taken out is a corner its piece stores", w->address);
         taken++;
      }
      geom_check(taken == corners, game,
            "a piece stores as many corners as sw were taken out", start);
   }
   geom_check(pieces == jumps, game,
         "there is a piece for every jump and a jump for every piece",
         code_at);
   geom_check(pieces > 0, game, "there are pieces", code_at);
}

int main(void)
{
   geom_game("scus94301", wo_geom_code, COUNT(wo_geom_code),
         WO_GEOM_CODE, WO_GEOM_PARAM,
         scus94301_geometry_writes, COUNT(scus94301_geometry_writes),
         0x80010000u, 0x80015000u);
   geom_game("slus00214", rrr_geom_code, COUNT(rrr_geom_code),
         RRR_GEOM_CODE, RRR_GEOM_PARAM,
         slus00214_geometry_writes, COUNT(slus00214_geometry_writes),
         0x80052000u, 0x80057000u);
   if (geom_test_failures)
   {
      printf("geom_writes: %d failed\n", geom_test_failures);
      return 1;
   }
   printf("geom_writes: ok\n");
   return 0;
}
