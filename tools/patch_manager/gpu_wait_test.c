/* The patch's own code in the library's wait for the GPU (wo_gpuwait,
 * patch_manager/wipeout/wo_stubs.S), its R3000 words run on the host: it
 * lets the time to the console's next event pass once a call
 * (PATCH_MANAGER_IDLE_PORT), leaves the count of vertical blanks in the
 * game's fields, and writes nothing else. The call is the one the patch's
 * table puts there, and the call that sets when to give up is not one that
 * waits.
 *
 * usage: cc -std=c89 -pedantic -Wall -o gpu_wait_test gpu_wait_test.c \
 *           ../../patch_manager/patch_manager.c && ./gpu_wait_test */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "../../patch_manager/patch_manager.h"

#define WAIT_SITE  0x8006A2D4u
#define LIMIT_SITE 0x8006A29Cu
#define VCOUNT_AT  0x8007D04Cu
#define MAX_STEPS  64

static int failures;

static void check(int ok, const char *what)
{
   if (!ok)
   {
      printf("FAIL: %s\n", what);
      failures++;
   }
}

static const patch_manager_write_t *write_at(const patch_manager_patch_t *p,
      uint32_t address)
{
   unsigned i;
   for (i = 0; i < p->num_writes; i++)
      if (p->writes[i].address == address)
         return &p->writes[i];
   return NULL;
}

/* The routine at pc run with n in the patch's state and the count of
 * vertical blanks: its $v0, and how often it waited. 0 where it does what
 * it may not: a load's value used in the load's delay slot, another
 * address, a register the caller keeps */
static int run(const patch_manager_patch_t *p, uint32_t pc, uint32_t n,
      uint32_t vcount, uint32_t *v0, unsigned *waits)
{
   uint32_t r[32], lo = 0, next, load_value = 0;
   unsigned i, load = 0, steps;

   for (i = 0; i < 32; i++)
      r[i] = 0xD0000000u + i;
   r[0]   = 0;
   r[4]   = 0xFFFFFFFFu;
   r[31]  = 0x80001000u;
   *waits = 0;
   next   = pc + 4;
   for (steps = 0; steps < MAX_STEPS && pc != 0x80001000u; steps++)
   {
      const uint32_t at    = (pc - p->code_address) >> 2;
      const uint32_t old   = load_value;
      const unsigned was   = load;
      uint32_t w, rs, rt, imm, target = next + 4;
      unsigned s, t;
      if (at >= p->code_words)
         return 0;
      w    = p->code[at];
      s    = (w >> 21) & 31;
      t    = (w >> 16) & 31;
      imm  = (uint32_t)(int32_t)(int16_t)w;
      rs   = r[s];
      rt   = r[t];
      load = 0;
      if (was && (s == was || (t == was && ((w >> 26) == 0 || (w >> 26) == 5
                     || (w >> 26) == 0x2B))) && w)
         return 0;
      if (was)
         r[was] = old;
      switch (w >> 26)
      {
         case 0x00:
            switch (w & 63)
            {
               case 0x00: r[(w >> 11) & 31] = rt << ((w >> 6) & 31); break;
               case 0x08: target = rs; break;
               case 0x12: r[(w >> 11) & 31] = lo; break;
               case 0x1B:
                  if (!rt)
                     return 0;
                  lo = rs / rt;
                  break;
               default: return 0;
            }
            break;
         case 0x05: if (rs != rt) target = next + (imm << 2); break;
         case 0x0B: r[t] = rs < imm; break;
         case 0x0F: r[t] = w << 16; break;
         case 0x23:
            load = t;
            if (rs + imm == p->state_address)
               load_value = n;
            else if (rs + imm == VCOUNT_AT)
               load_value = vcount;
            else
               return 0;
            break;
         case 0x2B:
            if (rs + imm != PATCH_MANAGER_IDLE_PORT)
               return 0;
            ++*waits;
            break;
         default: return 0;
      }
      r[0] = 0;
      pc   = next;
      next = target;
   }
   for (i = 16; i < 31; i++)
      if (r[i] != 0xD0000000u + i)
         return 0;
   *v0 = r[2];
   return pc == 0x80001000u;
}

int main(void)
{
   static const uint32_t counts[] = {0, 1, 2, 3, 0x23E7u, 0x7FFFFFu};
   const patch_manager_game_t *game = patch_manager_find("SCUS-94301");
   const patch_manager_patch_t *p   = game ? &game->patches[0] : NULL;
   const patch_manager_write_t *w   = p ? write_at(p, WAIT_SITE) : NULL;
   const patch_manager_write_t *l   = p ? write_at(p, LIMIT_SITE) : NULL;

   check(w && l, "the wait for the GPU and its limit are in the table");
   if (w && l)
   {
      const uint32_t pc = 0x80000000u | ((w->value & 0x03FFFFFFu) << 2);
      unsigned i;
      uint32_t n;
      check((w->value >> 26) == 3, "the wait calls the patch's code");
      check(w->value != l->value, "setting the limit does not wait");
      for (n = 0; n <= 4; n++)
         for (i = 0; i < sizeof(counts) / sizeof(counts[0]); i++)
         {
            uint32_t v0    = 0;
            unsigned waits = 0;
            check(run(p, pc, n, counts[i], &v0, &waits),
                  "the wait's turn does nothing it may not");
            check(waits == 1, "a turn lets the time to one event pass");
            check(v0 == (n < 2 ? counts[i] : (counts[i] << 1) / n),
                  "and has the count the limit is set by");
         }
   }
   if (!failures)
      printf("gpu_wait: ok\n");
   return failures != 0;
}
