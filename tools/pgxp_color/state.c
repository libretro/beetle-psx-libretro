/* PGXP managed savestates: a restore puts the shadows, the FIFOs and the
 * vertex cache back, a state taken in other modes or no longer held is
 * refused, and saving, loading and releasing allocate nothing. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libretro.h>
#include "../../mednafen/psx/gte.h"
#include "../../pgxp/pgxp_cpu.h"
#include "../../pgxp/pgxp_gpu.h"
#include "../../pgxp/pgxp_gte.h"
#include "../../pgxp/pgxp_main.h"
#include "../../pgxp/pgxp_mem.h"
#include "../../pgxp/pgxp_state.h"
#include "../../pgxp/pgxp_value.h"

retro_log_printf_t log_cb;
bool psx_gte_overclock;
uint8_t widescreen_hack;
uint8_t widescreen_hack_aspect_ratio_setting;

int MDFNSS_StateAction(void *st, int load, int data_only,
      SFORMAT *sf, const char *name)
{
   abort();
}

/* Linked with -Wl,--wrap for each: counts every allocation. */
static unsigned long allocations;
void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *p, size_t size);
void *__wrap_malloc(size_t size) { allocations++; return __real_malloc(size); }
void *__wrap_calloc(size_t count, size_t size) { allocations++; return __real_calloc(count, size); }
void *__wrap_realloc(void *p, size_t size) { allocations++; return __real_realloc(p, size); }

#define MODES (PGXP_MODE_MEMORY | PGXP_MODE_GTE | PGXP_TEXTURE_CORRECTION | \
      PGXP_VERTEX_CACHE)

static int failures;

static void check(const char *what, int ok)
{
   if (!ok)
   {
      fprintf(stderr, "FAIL %s\n", what);
      failures++;
   }
}

static void put(uint32_t addr, float x, uint32_t value)
{
   PGXP_value v;
   memset(&v, 0, sizeof(v));
   v.x     = x;
   v.value = value;
   v.flags = VALID_ALL;
   WriteMem(&v, addr);
}

/* RTPS of one vertex x screen pixels right of the origin, 512 deep. */
static uint32_t project(int x)
{
   GTE_WriteDR(0, (uint16_t)x);
   GTE_WriteDR(1, 512);
   GTE_Instruction((1u << 19) | 0x01);
   return GTE_ReadDR(14);
}

/* What the vertex cache answers for word: w is the cached depth on a hit,
 * 0 on a miss. */
static float cached_w(uint32_t word)
{
   static PGXP_value miss;
   OGLVertex v = {0};
   PGXP_WriteCB(&miss, 0);
   PGXP_GetVertex(0, &word, &v, 0, 0);
   return v.w;
}

static void store_packed_vertex(uint32_t addr, float x)
{
   const uint32_t word = 0x005effebu;
   const uint32_t packed = (word << 5) + 12;

   PGXP_pushSXYZ2f(x, 94.322784423828125f, 2048.f, word);
   PGXP_GTE_MFC2((1u << 16) | (14u << 11), word, word);
   PGXP_CPU_SLL((1u << 16) | (2u << 11) | (5u << 6), word << 5, word);
   PGXP_CPU_ADDI((2u << 21) | (2u << 16) | 12, packed, word << 5);
   PGXP_CPU_SW(2u << 16, packed, addr);
}

static OGLVertex read_packed_vertex(uint32_t addr)
{
   const uint32_t word = 0x005effebu;
   const uint32_t packed = (word << 5) + 12;
   OGLVertex vertex;

   PGXP_CPU_LW(3u << 16, packed, addr);
   PGXP_CPU_SRA((3u << 16) | (4u << 11) | (5u << 6), word, packed);
   PGXP_CPU_SW(4u << 16, word, addr + 4);
   /* (as GPU_WriteCB does: a word with no value of its own has none) */
   if (ReadMem(addr + 4))
      PGXP_WriteFIFO(ReadMem(addr + 4), 0);
   else
      PGXP_InvalidateFIFO(0);
   PGXP_WriteCB(PGXP_ReadFIFO(0), 0);
   PGXP_GetVertex(0, &word, &vertex, 0, 0);
   return vertex;
}

static void packed_vertex_restore(void)
{
   const uint32_t addr = 0x80006000;
   const float first = -20.07098388671875f;
   const float second = -20.5f;
   uint32_t slot, gen;
   OGLVertex vertex;

   store_packed_vertex(addr, first);
   if (!PGXP_StateSave(&slot, &gen))
   {
      check("save packed projected position", 0);
      return;
   }
   store_packed_vertex(addr, second);
   vertex = read_packed_vertex(addr);
   check("replacement at the same native word", vertex.x == second && vertex.w == 2048.f);
   if (PGXP_StatePrepare(slot, gen))
   {
      PGXP_StateLoad(slot, gen);
      vertex = read_packed_vertex(addr);
      check("restored projected position reaches the GPU", vertex.x == first &&
            vertex.y == 94.322784423828125f && vertex.w == 2048.f && vertex.valid_w);
   }
   else
      check("prepare packed projected position", 0);

   PGXP_StateRelease(slot, gen);
   PGXP_InvalidateRAM(addr, 1, 0);
   vertex = read_packed_vertex(addr);
   check("invalidated packed position falls back at the GPU",
         vertex.x == -21.f && vertex.y == 94.f && !vertex.valid_w);
}

int main(void)
{
   uint32_t slot, gen, slots[17], gens[17], a_word, b_word;
   unsigned long before;
   unsigned i;

   GTE_Init();
   PGXP_Init();
   GTE_Power();
   GTE_WriteCR(0, 4096);
   GTE_WriteCR(2, 4096);
   GTE_WriteCR(4, 4096);
   GTE_WriteCR(26, 512);
   PGXP_SetModes(MODES);
   PGXP_StateEnable(true);

   /* A: a shadow in RAM, one in scratchpad, a vertex in SXY2 and the
    * cache. */
   put(0x80001000, 1.5f, 0x11);
   put(0x1F800010, 2.5f, 0x22);
   a_word = project(10);
   check("save A", PGXP_StateSave(&slot, &gen));

   /* B: everything changed. */
   put(0x80001000, 9.5f, 0x99);
   put(0x1F800010, 8.5f, 0x88);
   put(0x80100000, 7.5f, 0x77);
   /* Three pushes: every slot of the SXY ring is overwritten. */
   b_word = project(20);
   b_word = project(30);
   b_word = project(40);
   check("B cache hit before load", cached_w(b_word) == 512.f);

   check("prepare A", PGXP_StatePrepare(slot, gen));
   PGXP_StateLoad(slot, gen);
   check("RAM shadow restored", ReadMem(0x80001000)->x == 1.5f &&
         ReadMem(0x80001000)->value == 0x11);
   check("scratchpad shadow restored", ReadMem(0x1F800010)->x == 2.5f);
   check("later write undone", ReadMem(0x80100000) == NULL);
   check("SXY2 restored", PGXP_GTE_DataReg(14)->value == a_word &&
         PGXP_GTE_DataReg(14)->x == 10.f);
   check("A vertex cached after load", cached_w(a_word) == 512.f);
   check("B vertex not cached after load", cached_w(b_word) == 1.f);
   PGXP_StateRelease(slot, gen);
   check("released state refused", !PGXP_StatePrepare(slot, gen));

   /* An entry absent in Z and present in A reads back after loading Z
    * then A: its written bit comes back with its page. */
   {
      uint32_t z_slot, z_gen, a_slot, a_gen;
      PGXP_value got;
      check("save Z", PGXP_StateSave(&z_slot, &z_gen));
      put(0x80003000, 4.5f, 0x44);
      check("save A2", PGXP_StateSave(&a_slot, &a_gen));
      PGXP_StateLoad(z_slot, z_gen);
      ValidateAndCopyMem(&got, 0x80003000, 0x44);
      check("absent in Z", got.flags == 0);
      PGXP_StateLoad(a_slot, a_gen);
      ValidateAndCopyMem(&got, 0x80003000, 0x44);
      check("written bit restored", got.x == 4.5f && got.flags != 0);
      PGXP_StateRelease(z_slot, z_gen);
      PGXP_StateRelease(a_slot, a_gen);
   }

   /* The page is already present. Only a halfword store distinguishes
    * the two versions, and the native bits are identical. */
   {
      const uint32_t addr = 0x80003000, word = 0x0022000c;
      uint32_t other, other_gen;
      PGXP_value half = PGXP_value_zero;
      OGLVertex v;
      PGXP_pushSXYZ2f(12.5f, 34.25f, 512.f, word);
      PGXP_GTE_SWC2(14u << 16, word, addr);
      check("save before SH", PGXP_StateSave(&slot, &gen));
      SetValue(&half, 12);
      WriteMem16(&half, addr);
      check("save after SH", PGXP_StateSave(&other, &other_gen));
      PGXP_StateLoad(slot, gen);
      PGXP_WriteCB(ReadMem(addr), 0);
      PGXP_GetVertex(0, &word, &v, 0, 0);
      check("old half restored", v.x == 12.5f && v.y == 34.25f &&
            v.valid_w && v.w == 512.f);
      PGXP_StateLoad(other, other_gen);
      PGXP_WriteCB(ReadMem(addr), 0);
      PGXP_GetVertex(0, &word, &v, 0, 0);
      check("new half restored", v.x == 12.f && v.y == 34.25f && !v.valid_w);
      PGXP_StateRelease(slot, gen);
      PGXP_StateRelease(other, other_gen);
   }

   /* Saving, loading and releasing allocate nothing. */
   before = allocations;
   for (i = 0; i < 1000; i++)
   {
      put(0x80000000 + (i % 4096) * 512, (float)i, i);
      project((int)(i % 200));
      if (!PGXP_StateSave(&slot, &gen))
         break;
      PGXP_StateLoad(slot, gen);
      PGXP_StateRelease(slot, gen);
   }
   check("1000 save, load and release cycles", i == 1000);
   check("no allocation while saving and loading", allocations == before);

   /* Sixteen held states fill the slots; a seventeenth is refused. */
   for (i = 0; i < 17; i++)
   {
      put(0x80002000, (float)i, i);
      if (!PGXP_StateSave(&slots[i], &gens[i]))
         break;
   }
   check("sixteen held states", i == 16);
   check("no allocation filling the slots", allocations == before);
   for (i = 0; i < 16; i++)
      PGXP_StateRelease(slots[i], gens[i]);

   /* A state taken in other modes is refused, not loaded. */
   check("save before mode change", PGXP_StateSave(&slot, &gen));
   PGXP_SetModes(MODES & ~PGXP_VERTEX_CACHE);
   check("other modes refused", !PGXP_StatePrepare(slot, gen));
   PGXP_SetModes(MODES);
   check("same modes again accepted", PGXP_StatePrepare(slot, gen));

   /* Disabling drops every state. */
   PGXP_StateEnable(false);
   check("disabled refuses", !PGXP_StatePrepare(slot, gen) &&
         !PGXP_StateSave(&slot, &gen));

   PGXP_SetModes(MODES & ~PGXP_VERTEX_CACHE);
   PGXP_StateEnable(true);
   packed_vertex_restore();
   PGXP_Shutdown();
   if (!failures)
      printf("PGXP state: PASS\n");
   return failures != 0;
}
