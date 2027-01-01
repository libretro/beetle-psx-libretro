/* The linked-list work PATCH_MANAGER_CHAIN_PORT does
 * (patch_manager/patch_manager_chain.c), on the host, on lists built in
 * a stand-in for the console's memory:
 *  - MOVE: a run's nodes put into another list in order, each past the
 *    nodes that come before it (a stop span, a bound in the ordered
 *    range), their length bytes kept; a kept place taken without a walk
 *    where its bound matches and walked to where it does not;
 *  - DROP: the nodes in the ranges taken out, the changes listed with
 *    their length bytes, and counted when there is no room for them;
 *  - MARK: the nodes outside the ranges as bits of a map or listed, those
 *    in a span left out;
 *  - HEADS: the words of tables that lead into a range, by their index
 *    over the tables, whatever lies between the nodes there (a run with
 *    words that are no node's); a list with no room is not whole;
 *  - CLEAR: a table linked either way, its last word and the words about it
 *    as they were;
 *  - SPLICE: on tables and lists made at random, twice over with what it
 *    kept the first time, all of memory as a MOVE for each word leaves it;
 *  - an op there is not does nothing;
 *  - all of it the same with part of the memory lent, which is then read
 *    where it lies and not asked for, and with the rest lent as patch
 *    memory is, which is written there too.
 *
 *   cc -std=c89 -Wall -I../../libretro-common/include -o pm_chain_test pm_chain_test.c \
 *      ../../patch_manager/patch_manager_chain.c
 *   ./pm_chain_test */
#include <stdio.h>
#include <string.h>
#include "../../patch_manager/patch_manager.h"
#include "../../patch_manager/patch_manager_chain.h"

#define MEM_WORDS 0x10000u   /* 256 KiB */
#define END 0xFFFFFFu
#define REQ 0x30000u

static uint32_t mem[MEM_WORDS];
static int failures;
static pm_chain_mem_t m;

static void check(int ok, const char *what)
{
   if (!ok)
   {
      printf("FAIL: %s\n", what);
      failures++;
   }
}

static uint32_t rd(void *user, uint32_t a)
{
   (void)user;
   if ((m.ram && a < m.ram_end) || (m.patch && a >= m.patch_base
            && a / 4u < MEM_WORDS))
   {
      printf("FAIL: a word that is lent was asked for\n");
      failures++;
   }
   return a / 4u < MEM_WORDS ? mem[a / 4u] : END;
}

static void wr(void *user, uint32_t a, uint32_t v)
{
   (void)user;
   if (m.patch && a >= m.patch_base && a / 4u < MEM_WORDS)
   {
      printf("FAIL: a word that is lent was handed over\n");
      failures++;
   }
   if (a / 4u < MEM_WORDS)
      mem[a / 4u] = v;
}

#define W(a) mem[(a) / 4u]

/* a node of len words after its first, leading to next */
static void node(uint32_t a, uint32_t len, uint32_t next)
{
   W(a) = (len << 24) | next;
}

static void req(const uint32_t *w, unsigned n)
{
   unsigned i;
   memset(&W(REQ), 0, 20 * 4);
   for (i = 0; i < n; i++)
      W(REQ + 4u * i) = w[i];
}

#define R(i) W(REQ + 4u * (i))

static void test_heads(void)
{
   uint32_t w[7];
   memset(mem, 0, sizeof(mem));
   /* two tables, 3 and 2 words: their links as cleared, but for words 1
    * and 4 (the second table's last), which lead into the run */
   W(0x3000) = 0x3004; W(0x3004) = 0x1008; W(0x3008) = 0x300C;
   W(0x3100) = 0x3104; W(0x3104) = 0x1000;
   /* the run: two nodes with three words between them that are no node's
    * (they would read as lengths and links) */
   node(0x1000, 1, 0x3104);
   W(0x1008 - 4) = 0x00750033;
   node(0x1008, 2, 0x3000);
   W(0x20100) = 0x3000; W(0x20104) = 3;
   W(0x20108) = 0x3100; W(0x2010C) = 2;
   w[0] = PATCH_MANAGER_CHAIN_HEADS; w[1] = 0x1000; w[2] = 0x1020;
   w[3] = 0x20100; w[4] = 2; w[5] = 0x20000; w[6] = 8;
   req(w, 7);
   check(pm_chain_run(&m, REQ) == PATCH_MANAGER_CHAIN_HEADS, "heads: run");
   check(R(7) == 2 && W(0x20000) == 1 && W(0x20004) == 4 && R(8) == 1,
         "heads: the words that lead into the run, by index over the tables");

   w[6] = 1;
   req(w, 7);
   pm_chain_run(&m, REQ);
   check(R(8) == 0 && R(7) == 1, "heads: no room is not whole");
}

static void test_move(void)
{
   uint32_t w[15];
   memset(mem, 0, sizeof(mem));
   /* the target: 0x2000 -> 0x2100 -> 0x2200 -> 0x2300 (stop) -> end */
   node(0x2000, 0, 0x2100);
   node(0x2100, 3, 0x2200);
   node(0x2200, 0, 0x2300);
   node(0x2300, 0, END);
   /* the run: 0x1000 -> 0x1010 -> out of the run */
   node(0x1000, 2, 0x1010);
   node(0x1010, 1, 0x7000);
   /* a bound from the start 0x0800: 0x2100 is not below it, 0x2200 is
    * outside the ordered range, 0x2300 is the stop */
   W(0x9000) = 0x0800; W(0x9100) = 0x2100;
   w[0] = PATCH_MANAGER_CHAIN_MOVE; w[1] = 0x1000; w[2] = 0x1000;
   w[3] = 0x1020; w[4] = 0x2000; w[5] = 0x2300; w[6] = 4;
   w[7] = 0x2000; w[8] = 0x2180; w[9] = 0x9000; w[10] = 0x9100; w[11] = 1;
   w[12] = 0; w[13] = 0; w[14] = 0;
   req(w, 15);
   check(pm_chain_run(&m, REQ) == PATCH_MANAGER_CHAIN_MOVE, "move: run");
   check(R(17) == 2, "move: both nodes moved");
   check(R(18) == 1 && R(15) == 0x2100 && R(16) == 0x2200,
         "move: the first place walked to, its bound");
   check((W(0x2200) & END) == 0x1000 && (W(0x1000) & END) == 0x1010
         && (W(0x1010) & END) == 0x2300, "move: in order before the stop");
   check(W(0x1000) >> 24 == 2 && W(0x1010) >> 24 == 1
         && W(0x2200) >> 24 == 0, "move: length bytes kept");

   /* a bound past 0x2100: the walk stops before it */
   node(0x2000, 0, 0x2100);
   node(0x2100, 3, 0x2200);
   node(0x2200, 0, 0x2300);
   node(0x1000, 2, 0x1010);
   node(0x1010, 1, 0x7000);
   W(0x9100) = 0x2150;
   req(w, 15);
   pm_chain_run(&m, REQ);
   check((W(0x2000) & END) == 0x1000 && (W(0x1010) & END) == 0x2100,
         "move: stops at a node below the bound");

   /* a kept place with the same bound: taken, no walk */
   node(0x2000, 0, 0x2100);
   node(0x2100, 3, 0x2200);
   node(0x2200, 0, 0x2300);
   node(0x1000, 2, 0x1010);
   node(0x1010, 1, 0x7000);
   w[12] = 0x2150; w[13] = 0x2200; w[14] = 1;
   req(w, 15);
   pm_chain_run(&m, REQ);
   check(R(18) == 0 && (W(0x2200) & END) == 0x1000
         && (W(0x1010) & END) == 0x2300, "move: a kept place taken");

   /* kept for another bound: walked to */
   node(0x2000, 0, 0x2100);
   node(0x2100, 3, 0x2200);
   node(0x2200, 0, 0x2300);
   node(0x1000, 2, 0x1010);
   node(0x1010, 1, 0x7000);
   w[12] = 0x2160;
   req(w, 15);
   pm_chain_run(&m, REQ);
   check(R(18) == 1 && R(16) == 0x2000 && (W(0x2000) & END) == 0x1000,
         "move: a place kept for another bound is walked to");

   /* the start looked for no further back than for the node before: the
    * second node, past the second start, keeps the first one's bound */
   memset(mem, 0, sizeof(mem));
   node(0x2000, 0, 0x2140);
   node(0x2140, 0, END);
   node(0x1000, 0, 0x1030);
   node(0x1030, 0, 0x7000);
   W(0x9000) = 0x0F00; W(0x9004) = 0x1020;
   W(0x9100) = 0x2200; W(0x9104) = 0x2120;
   w[1] = 0x1000; w[2] = 0x1000; w[3] = 0x1040; w[11] = 2;
   w[12] = 0; w[13] = 0; w[14] = 0;
   req(w, 15);
   pm_chain_run(&m, REQ);
   check(R(15) == 0x2200 && (W(0x2000) & END) == 0x1000
         && (W(0x1000) & END) == 0x1030 && (W(0x1030) & END) == 0x2140,
         "move: the second node's bound looked for from the first's");
   node(0x2000, 0, 0x2140);
   node(0x2110, 0, END);
   node(0x2140, 0, 0x2110);
   node(0x1030, 0, 0x7000);
   w[1] = 0x1030;
   req(w, 15);
   pm_chain_run(&m, REQ);
   check(R(15) == 0x2120 && (W(0x2140) & END) == 0x1030
         && (W(0x1030) & END) == 0x2110, "move: the last start's bound");
}

static uint32_t seed = 1;
static uint32_t rnd(uint32_t n)
{
   seed ^= seed << 13;
   seed ^= seed >> 17;
   seed ^= seed << 5;
   return (seed >> 8) % n;
}

/* Two structs of two tables each, 0x2000 and 0x4000 (the same way apart as
 * their tables), the frame's packets at 0x6000 .. 0x7000 hung in the one and
 * the new ones, 0x7000 .. 0x7800, in the other */
#define SP_ENTRIES 24u
#define SP_ENTRY(s, g) ((s) + ((g) < 16 ? 4 * (g) : 0x100 + 4 * ((g) - 16)))
static void splice_lists(uint32_t at, uint32_t from, uint32_t n)
{
   uint32_t i, g;
   for (g = 0; g < SP_ENTRIES; g++)
      W(SP_ENTRY(at, g)) = g + 1 < SP_ENTRIES ? SP_ENTRY(at, g + 1) : END;
   for (i = 0; i < n; i++)
   {
      const uint32_t e = SP_ENTRY(at, rnd(SP_ENTRIES)), a = from + 16 * i;
      node(a, 3, W(e) & END);
      W(e) = (W(e) & 0xFF000000u) | a;
   }
}

static void test_splice(void)
{
   static uint32_t was[MEM_WORDS], want[MEM_WORDS];
   uint32_t w[19], round, pass, i, n, moved, all = 0, kept = 0;
   for (round = 0; round < 200; round++)
   {
      memset(mem, 0, sizeof(mem));
      W(0x8800) = 0x2000; W(0x8804) = 16;
      W(0x8808) = 0x2100; W(0x880C) = 8;
      /* the draws' new packets, and how far the frame's own had come */
      n = 1 + rnd(4);
      for (i = 0; i < n; i++)
      {
         W(0x8900 + 4 * i) = 0x7000 + 0x800 / n * i;
         W(0x8940 + 4 * i) = 0x6000 + 16 * rnd(0x100);
      }
      for (pass = 0; pass < 2; pass++)
      {
         splice_lists(0x4000, 0x6000, 1 + rnd(0x100));
         splice_lists(0x2000, 0x7000, 1 + rnd(0x80));
         /* (the first places stand for the same lists only) */
         if (pass)
         {
            memcpy(mem + 0x4000 / 4, was + 0x4000 / 4, 0x3000);
            /* some of them another place, which is then the one taken */
            for (i = 0; i < SP_ENTRIES; i++)
               if (W(0x8A00 + 4 * i) == round + 7 && rnd(2))
               {
                  W(0x8C00 + 4 * i) = SP_ENTRY(0x4000, i);
                  kept = 1;
               }
         }
         else
            memcpy(was, mem, sizeof(mem));
         w[0] = PATCH_MANAGER_CHAIN_HEADS; w[1] = 0x7000; w[2] = 0x7800;
         w[3] = 0x8800; w[4] = 2; w[5] = 0x8980; w[6] = SP_ENTRIES;
         req(w, 7);
         pm_chain_run(&m, REQ);
         n = R(7);
         {
            uint32_t k[19];
            k[0] = PATCH_MANAGER_CHAIN_SPLICE; k[1] = 0x8980; k[2] = n;
            k[3] = 0x8800; k[4] = 2; k[5] = 0x2000;
            k[6] = 0x7000; k[7] = 0x7800; k[8] = 0x4000; k[9] = 0x200;
            k[10] = 0x6000; k[11] = 0x7000; k[12] = 0x8900; k[13] = 0x8940;
            k[14] = 4; k[15] = 0x8A00; k[16] = 0x8B00; k[17] = 0x8C00;
            k[18] = round + 7;
            while (k[14] > 1 && !W(0x8900 + 4 * (k[14] - 1)))
               k[14]--;
            /* a MOVE each */
            memcpy(want, mem, sizeof(mem));
            moved = 0;
            for (i = 0; i < n; i++)
            {
               const uint32_t g = W(0x8980 + 4 * i);
               w[0] = PATCH_MANAGER_CHAIN_MOVE;
               w[1] = W(SP_ENTRY(0x2000, g)) & END;
               w[2] = k[6]; w[3] = k[7]; w[4] = SP_ENTRY(0x4000, g);
               w[5] = k[8]; w[6] = k[9]; w[7] = k[10]; w[8] = k[11];
               w[9] = k[12]; w[10] = k[13]; w[11] = k[14];
               w[12] = W(0x8B00 + 4 * g); w[13] = W(0x8C00 + 4 * g);
               w[14] = W(0x8A00 + 4 * g) == k[18];
               req(w, 15);
               pm_chain_run(&m, REQ);
               moved += R(17);
               if (R(18))
               {
                  W(0x8A00 + 4 * g) = k[18];
                  W(0x8B00 + 4 * g) = R(15);
                  W(0x8C00 + 4 * g) = R(16);
               }
            }
            {
               static uint32_t t[MEM_WORDS];
               memcpy(t, mem, sizeof(mem));
               memcpy(mem, want, sizeof(mem));
               memcpy(want, t, sizeof(mem));
            }
            req(k, 19);
            check(pm_chain_run(&m, REQ) == PATCH_MANAGER_CHAIN_SPLICE,
                  "splice: run");
         }
         check(R(19) == moved, "splice: as many moved as by a MOVE each");
         all += moved;
         check(!memcmp(mem, want, REQ), "splice: the lists as by a MOVE each");
      }
   }
   check(all > 10000 && kept, "splice: lists were spliced");
}

static void test_drop(void)
{
   uint32_t w[8];
   memset(mem, 0, sizeof(mem));
   node(0x3000, 0, 0x3100);           /* head */
   node(0x3100, 5, 0x3200);           /* kept */
   node(0x3200, 1, 0x3300);           /* in a range */
   node(0x3300, 1, 0x3400);           /* in a range */
   node(0x3400, 7, 0x3500);           /* kept */
   node(0x3500, 0, 0x3600);           /* in the second range */
   node(0x3600, 0, END);
   W(0x8000) = 0x3200; W(0x8004) = 0x3500;   /* lo */
   W(0x8100) = 0x3400; W(0x8104) = 0x3504;   /* hi */
   w[0] = PATCH_MANAGER_CHAIN_DROP; w[1] = 0x3000; w[2] = 2; w[3] = 0x8000;
   w[4] = 0x8100; w[5] = 0x8200; w[6] = 8; w[7] = 0;
   req(w, 8);
   check(pm_chain_run(&m, REQ) == PATCH_MANAGER_CHAIN_DROP, "drop: run");
   check((W(0x3100) & END) == 0x3400 && (W(0x3400) & END) == 0x3600,
         "drop: the nodes in the ranges taken out");
   check(W(0x3100) >> 24 == 5 && W(0x3400) >> 24 == 7,
         "drop: length bytes kept");
   check(R(9) == 2 && W(0x8200) == 0x3100 && W(0x8204) == W(0x3100)
         && W(0x8208) == 0x3400 && W(0x820C) == W(0x3400),
         "drop: the changes listed");
   check(R(8) == 3 && R(10) == 0, "drop: nodes walked");

   node(0x3100, 5, 0x3200);
   node(0x3400, 7, 0x3500);
   w[6] = 1;
   req(w, 8);
   pm_chain_run(&m, REQ);
   check(R(9) == 1 && R(10) == 1 && (W(0x3400) & END) == 0x3600,
         "drop: a change with no room counted, still made");
}

static void test_mark(void)
{
   uint32_t w[16];
   memset(mem, 0, sizeof(mem));
   node(0x4000, 0, 0x5008);   /* head */
   node(0x5008, 0, 0x5040);   /* in the window: bit 2 */
   node(0x5040, 0, 0x5080);   /* in the window and a range: neither */
   node(0x5080, 0, 0x6000);   /* in the window: bit 32 */
   node(0x6000, 0, 0x7000);   /* outside: listed */
   node(0x7000, 0, 0x7800);   /* in the first span: not listed */
   node(0x7800, 0, END);      /* in the second span */
   W(0x8000) = 0x5040; W(0x8100) = 0x5044;
   W(0xA000) = 0xFFFFFFFFu; W(0xA004) = 0xFFFFFFFFu; W(0xA008) = 0xFFFFFFFFu;
   w[0] = PATCH_MANAGER_CHAIN_MARK; w[1] = 0x4000; w[2] = 0x5000;
   w[3] = 0x5100; w[4] = 0xA000; w[5] = 3; w[6] = 1; w[7] = 0x8000;
   w[8] = 0x8100; w[9] = 0x7000; w[10] = 0x10; w[11] = 0x7800; w[12] = 4;
   w[13] = 0xB000; w[14] = 4; w[15] = 0;
   req(w, 16);
   check(pm_chain_run(&m, REQ) == PATCH_MANAGER_CHAIN_MARK, "mark: run");
   check(W(0xA000) == 4u && W(0xA004) == 1u && W(0xA008) == 0,
         "mark: the window's nodes as bits, the map cleared first");
   check(R(16) == 1 && W(0xB000) == 0x6000, "mark: the rest listed");
   check(R(17) == 6, "mark: nodes walked");
}

static void test_clear(void)
{
   uint32_t w[4], i;
   for (i = 0; i < 6; i++)
      W(0x100 + 4 * i) = 0x05123450u + i;
   w[0] = PATCH_MANAGER_CHAIN_CLEAR; w[1] = 0x104; w[2] = 4; w[3] = 0;
   req(w, 4);
   check(pm_chain_run(&m, REQ) == PATCH_MANAGER_CHAIN_CLEAR, "clear: run");
   check(W(0x104) == 0x05000108u && W(0x108) == 0x0500010Cu
         && W(0x10C) == 0x05000110u, "clear: each word to the next");
   check(W(0x100) == 0x05123450u && W(0x110) == 0x05123454u
         && W(0x114) == 0x05123455u, "clear: no other word");
   W(0x104) = 0x07AAAAACu;
   w[3] = 1;
   req(w, 4);
   pm_chain_run(&m, REQ);
   check(W(0x104) == 0x07AAAAACu && W(0x108) == 0x05000104u
         && W(0x10C) == 0x05000108u && W(0x110) == 0x0500010Cu
         && W(0x114) == 0x05123455u, "clear: backwards");
   w[2] = 0;
   req(w, 4);
   pm_chain_run(&m, REQ);
   check(W(0x104) == 0x07AAAAACu && W(0x100) == 0x05123450u,
         "clear: no words");
}

static void test_all(void)
{
   uint32_t w[1];
   memset(mem, 0, sizeof(mem));
   test_heads();
   test_move();
   test_splice();
   test_drop();
   test_mark();
   test_clear();
   memset(mem, 0, sizeof(mem));
   w[0] = 99;
   req(w, 1);
   check(pm_chain_run(&m, REQ) == 0 && R(5) == 0 && R(8) == 0,
         "an op there is not does nothing");
   check(pm_chain_ops() == 0xFCu, "the ops there are");
}

int main(void)
{
   m.read32   = rd;
   m.write32  = wr;
   test_all();
   /* the nodes lent, the request and more of the tables not */
   m.ram      = (const uint8_t*)mem;
   m.ram_end  = 0x9000;
   m.ram_mask = 0xFFFF;
   test_all();
   /* and all of those too */
   m.patch       = (uint8_t*)mem + 0x9000;
   m.patch_base  = 0x9000;
   m.patch_bytes = sizeof(mem) - 0x9000;
   test_all();
   if (failures)
   {
      printf("pm_chain: %d failures\n", failures);
      return 1;
   }
   printf("pm_chain: ok\n");
   return 0;
}
