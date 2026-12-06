/******************************************************************************/
/* Mednafen Sony PS1 Emulation Module                                         */
/******************************************************************************/
/* cpu.c:
**  Copyright (C) 2011-2016 Mednafen Team
**
** This program is free software; you can redistribute it and/or
** modify it under the terms of the GNU General Public License
** as published by the Free Software Foundation; either version 2
** of the License, or (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program; if not, write to the Free Software Foundation, Inc.,
** 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("unroll-loops")
#endif

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>

#include "psx.h"
#include "cpu.h"
#include "psx_mem.h"

#include "../state_helpers.h"
#include "../math_ops.h"
#include "../mednafen.h"
#include "../../osd_message.h"

/* PGXP */
#include "../pgxp/pgxp_cpu.h"
#include "../pgxp/pgxp_gte.h"
#include "../pgxp/pgxp_main.h"
int pgxpMode;

#ifdef HAVE_LIGHTREC
#include <unistd.h>
#include <signal.h>

extern enum DYNAREC psx_dynarec;
enum DYNAREC prev_dynarec;
bool         prev_invalidate;
bool         prev_spgp_opt;
extern bool  psx_dynarec_invalidate;
extern uint8_t psx_dynarec_op_cycles;
extern bool  psx_dynarec_spgp_opt;
extern uint8_t psx_mmap;
extern uint8_t *lightrec_codebuffer;
static struct lightrec_state *lightrec_state;
uint8_t next_interpreter;
static struct lightrec_registers *lightrec_regs;
#endif

extern bool psx_gte_overclock;

/* CP0 named-register indices.  Used inside the per-instruction switch
 * in lightrec's MTC0/CTC0 path; kept TU-local since nothing outside
 * cpu.c speaks of them by name. */
enum
{
   CP0REG_BPC   = 3,        /* PC breakpoint address. */
   CP0REG_BDA   = 5,        /* Data load/store breakpoint address. */
   CP0REG_TAR   = 6,        /* Target address(???) */
   CP0REG_DCIC  = 7,        /* Cache control */
   CP0REG_BADA  = 8,
   CP0REG_BDAM  = 9,        /* Data load/store address mask. */
   CP0REG_BPCM  = 11,       /* PC breakpoint address mask. */
   CP0REG_SR    = 12,
   CP0REG_CAUSE = 13,
   CP0REG_EPC   = 14,
   CP0REG_PRID  = 15        /* Product ID */
};

enum
{
   EXCEPTION_INT     = 0,
   EXCEPTION_MOD     = 1,
   EXCEPTION_TLBL    = 2,
   EXCEPTION_TLBS    = 3,
   EXCEPTION_ADEL    = 4,   /* Address error on load */
   EXCEPTION_ADES    = 5,   /* Address error on store */
   EXCEPTION_IBE     = 6,   /* Instruction bus error */
   EXCEPTION_DBE     = 7,   /* Data bus error */
   EXCEPTION_SYSCALL = 8,   /* System call */
   EXCEPTION_BP      = 9,   /* Breakpoint */
   EXCEPTION_RI      = 10,  /* Reserved instruction */
   EXCEPTION_COPU    = 11,  /* Coprocessor unusable */
   EXCEPTION_OV      = 12   /* Arithmetic overflow */
};

/* The class-static members of PS_CPU live at file scope here; the
 * per-instance members live in s_cpu (BSS).  libretro.cpp still
 * expresses ownership through PSX_CPU, which always points at
 * &s_cpu.  Heap allocation is gone - the storage is BSS, init runs
 * in CPU_New. */
static PS_CPU            s_cpu;
PS_CPU                  *PSX_CPU = &s_cpu;

/* Interpreter dispatch replication (computed-goto builds only): each
 * opcode handler ends with its own fetch/decode/indirect-jump instead
 * of funnelling through one central dispatch site, giving the branch
 * predictor per-opcode successor context.  Costs ~30 instructions of
 * .text per handler.  Define to 0 to A/B against the classic central
 * dispatch; the switch-based (non-GNU) build always uses central
 * dispatch regardless. */
#ifndef PSX_DISPATCH_REPLICATE
#define PSX_DISPATCH_REPLICATE 1
#endif

int32_t                  cpu_next_event_ts;
static uint32_t          cpu_IPCache;
static uint32_t          cpu_BIU;
static bool              cpu_Halted;
/* The program asked for the time to the next event to pass (CPU_Idle) */
static bool              cpu_Idle;
/* Timestamp at the interpreter's last event check (see CPU_LastEventCheckTS). */
static int32_t           cpu_last_check_ts;
static CPU_CP0           cpu_CP0;
#ifdef HAVE_LIGHTREC
/* The COP0 file in use: Beetle's, or lightrec's while lightrec runs the
 * CPU, lent as the GTE lends its bank, so neither side copies it. */
static CPU_CP0          *cpu_CP0p = &cpu_CP0;
#else
#define cpu_CP0p        (&cpu_CP0)
#endif
#ifdef HAVE_LIGHTREC
/* cache_buf shadows the first 64KB of MainRAM while the cache-isolated
 * (CP0 SR bit 16) bit is set, so reads return from the cache snapshot
 * and writes are confined.  Only the lightrec dispatcher honours this
 * MIPS-quirk - the interpreter doesn't model cache isolation - so the
 * shadow only exists when HAVE_LIGHTREC is on. */
static char              cpu_cache_buf[64 * 1024];
#endif

/* Aliases for every PS_CPU instance field used inside this file.
 * Lets the body of methods reference fields by their original bare
 * names (GPR, BACKED_PC, ICache, FastMap, ...) without sprinkling
 * self-> through 3000+ lines of dispatch.  s_cpu is the singleton
 * PSX_CPU points at, so resolution is identical to the original
 * implicit `this` access. */
#define GPR             s_cpu.GPR_full
#define LO              s_cpu.GPR_full[32]
#define HI              s_cpu.GPR_full[33]
#define BACKED_PC       s_cpu.BACKED_PC
#define BACKED_new_PC   s_cpu.BACKED_new_PC
#define BDBT            s_cpu.BDBT
#define ReadAbsorb      s_cpu.ReadAbsorb
#define ReadAbsorbWhich s_cpu.ReadAbsorbWhich
#define ReadFudge       s_cpu.ReadFudge
#define BACKED_LDWhich  s_cpu.BACKED_LDWhich
#define BACKED_LDValue  s_cpu.BACKED_LDValue
#define LDAbsorb        s_cpu.LDAbsorb
#define gte_ts_done     s_cpu.gte_ts_done
#define muldiv_ts_done  s_cpu.muldiv_ts_done
#define addr_mask       s_cpu.addr_mask
#define ICache          s_cpu.ic.ICache
#define ICache_Bulk     s_cpu.ic.ICache_Bulk
#define FastMap         s_cpu.FastMap
#define DummyPage       s_cpu.DummyPage

/* Aliases for the file-scope statics (former class-static members)
 * so the body's bare-name references continue to work. */
#define Halted          cpu_Halted
#define CP0             cpu_CP0p->n
#define BIU             cpu_BIU
#define next_event_ts   cpu_next_event_ts
#define IPCache         cpu_IPCache
#define cache_buf       cpu_cache_buf
#define MULT_Tab24      cpu_MULT_Tab24

/* FAST_MAP_SHIFT / FAST_MAP_PSIZE survived from the old class enum;
 * they're now plain macros in cpu.h.  Local aliases for the
 * unprefixed names used in this TU. */
#define FAST_MAP_SHIFT  CPU_FAST_MAP_SHIFT
#define FAST_MAP_PSIZE  CPU_FAST_MAP_PSIZE

/* MULT_Tab24: per-instance precomputed table in the original
 * constructor; the loop computed `v = 7 + (i<12 ? 4 : 0) + (i<21 ? 3 : 0)`,
 * which is a function of the index alone and constant across
 * runs.  Baked at compile time, dropped from the struct. */
static const uint8_t cpu_MULT_Tab24[24] =
{
   /* i = 0..11: v = 7 + 4 + 3 = 14 */
   14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14,
   /* i = 12..20: v = 7 + 0 + 3 = 10 */
   10, 10, 10, 10, 10, 10, 10, 10, 10,
   /* i = 21..23: v = 7 + 0 + 0 = 7 */
   7,  7,  7
};

#define BIU_ENABLE_ICACHE_S1   0x00000800  /* Enable I-cache, set 1 */
#define BIU_ICACHE_FSIZE_MASK  0x00000300  /* I-cache fill size mask */
#define BIU_ENABLE_DCACHE      0x00000080  /* Enable D-cache */
#define BIU_DCACHE_SCRATCHPAD  0x00000008  /* Enable scratchpad RAM mode of D-cache */
#define BIU_TAG_TEST_MODE      0x00000004  /* Enable TAG test mode */
#define BIU_INVALIDATE_MODE    0x00000002  /* Enable Invalidate mode */
#define BIU_LOCK_MODE          0x00000001  /* Enable Lock mode */

/* Forward decls for methods called before they're defined. */
static uint32_t CPU_Exception(uint32_t code, uint32_t PC, const uint32_t NP, const uint32_t instr);
static int32_t CPU_RunReal(PS_CPU *self, int32_t timestamp_in);
static int32_t CPU_RunRealFree(PS_CPU *self, int32_t timestamp_in);
static int32_t CPU_RunGame(PS_CPU *self, int32_t timestamp_in);
static int32_t CPU_RunFree(PS_CPU *self, int32_t timestamp_in);

/* Code the program's time does not pass in: see CPU_SetFreeRanges and
 * CPU_FreeSection */
static uint32_t cpu_free_lo[CPU_FREE_RANGES];
static uint32_t cpu_free_len[CPU_FREE_RANGES];
static unsigned cpu_free_n;
/* A free section is open (CPU_FreeSection) */
static bool     cpu_free_section;
/* Anything to look at: ranges, a section, or free code being run */
static bool     cpu_free_watch;
/* The instruction being run is free; the timestamp before it */
static bool     cpu_free_on;
static int32_t  cpu_free_ts;
/* A section that keeps the processor's own state: the GTE's registers
 * and the scratchpad as they were when it was opened, put back as it
 * closes */
static bool     cpu_keep;
static uint32_t cpu_keep_gte[65];
static uint8_t  cpu_keep_scratch[1024];
/* The console's RAM as it was when a section opened with 2: storage the
 * frontend side gives with a disc that has patches (CPU_SetKeepRAM) */
static uint8_t *cpu_keep_ram;
/* Which of its pages cpu_keep_ram holds while the section's writes are
 * followed (the interpreter sees every one: a page is kept as the first
 * write to it comes, and only those are looked at when the section
 * closes); not followed, it holds them all. Armed: followed from the
 * section's first instruction, after which no time passes for a device to
 * write in */
static uint32_t cpu_keep_map[0x200000 / 0x1000 / 32];
static bool     cpu_keep_track;
static bool     cpu_keep_arm;
static void     cpu_keep_complete(void);
/* A disc that has patches: the run loop that knows free code (cpu.h) */
bool cpu_free_capable;
/* The time a section was opened at: its time, on either CPU core */
static int32_t  cpu_free_section_ts;
#ifdef HAVE_LIGHTREC
/* lightrec: free code is being run (a free range's block, or a section),
 * and the time it is run at */

#endif
/* The pipeline as it was when a free range was entered */
static uint8_t  cpu_free_absorb[35];
static uint8_t  cpu_free_absorb_which;
static uint32_t cpu_free_fudge;
static int32_t  cpu_free_gte;
static int32_t  cpu_free_muldiv;

void CPU_SetFreeRanges(const uint32_t *lo, const uint32_t *len, unsigned n)
{
   unsigned i;
   if (n > CPU_FREE_RANGES)
      n = CPU_FREE_RANGES;
   for (i = 0; i < n; i++)
   {
      cpu_free_lo[i]  = lo[i];
      cpu_free_len[i] = len[i];
   }
   cpu_free_n     = n;
   cpu_free_watch = n || cpu_free_section || cpu_free_on;
#ifdef HAVE_LIGHTREC
   if (lightrec_state)
      lightrec_set_free_ranges(lightrec_state, lo, len, n);
#endif
}

static INLINE bool cpu_is_free(uint32_t pc)
{
   unsigned i;
   for (i = 0; i < cpu_free_n; i++)
      if (pc - cpu_free_lo[i] < cpu_free_len[i])
         return true;
   return false;
}
#ifdef HAVE_LIGHTREC
static int     lightrec_plugin_init(PS_CPU *self);

/* Lends lightrec @regs as the COP0 file (NULL: Beetle's own back), the
 * current values carried over. */
static void CPU_SwitchCP0(uint32_t *regs)
{
   CPU_CP0 *bank = regs ? (CPU_CP0 *)regs : &cpu_CP0;

   if (cpu_CP0p != bank)
      memcpy(bank, cpu_CP0p, sizeof(*bank));
   cpu_CP0p = bank;
}
static int32_t lightrec_plugin_execute(PS_CPU *self, int32_t timestamp);
static int32_t lightrec_plugin_execute_free(PS_CPU *self, int32_t timestamp);
static void    lightrec_plugin_shutdown(void);
#endif

/* Local typedef so the body matches the pre-conversion code. */
typedef CPU_ICache __ICache;

PS_CPU *CPU_New(void)
{
   PS_CPU  *self = &s_cpu;
   uint64_t a;

   memset(self, 0, sizeof(*self));

   addr_mask[0] = 0xFFFFFFFF;
   addr_mask[1] = 0xFFFFFFFF;
   addr_mask[2] = 0xFFFFFFFF;
   addr_mask[3] = 0xFFFFFFFF;
   addr_mask[4] = 0x7FFFFFFF;
   addr_mask[5] = 0x1FFFFFFF;
   addr_mask[6] = 0xFFFFFFFF;
   addr_mask[7] = 0xFFFFFFFF;

   Halted = false;

   /* FastMap zeroed by the memset above. */
   memset(DummyPage, 0xFF, sizeof(DummyPage));

   for (a = 0x00000000; a < (1ULL << 32); a += CPU_FAST_MAP_PSIZE)
      CPU_SetFastMap(self, DummyPage, (uint32_t)a, CPU_FAST_MAP_PSIZE);

   GTE_Init();

   pgxpMode = PGXP_GetModes();

   return self;
}

void CPU_Destroy(PS_CPU *self)
{
   (void)self;
#ifdef HAVE_LIGHTREC
   if (lightrec_state)
      lightrec_plugin_shutdown();
#endif
}

void CPU_SetFastMap(PS_CPU *self, void *region_mem, uint32_t region_address, uint32_t region_size)
{
   uint64_t A;
   (void)self;
   for (A = region_address; A < (uint64_t)region_address + region_size; A += CPU_FAST_MAP_PSIZE)
      FastMap[A >> CPU_FAST_MAP_SHIFT] = ((uintptr_t)region_mem - region_address);
}

static INLINE void CPU_RecalcIPCache(void)
{
   IPCache = 0;

   if ((CP0.SR & CP0.CAUSE & 0xFF00) && (CP0.SR & 1))
      IPCache = 0x80;

   if (Halted || cpu_Idle)
      IPCache = 0x80;
}

void CPU_Idle(void)
{
   /* time passes, and devices may write */
   if (cpu_keep)
      cpu_keep_complete();
   cpu_Idle = true;
#ifdef HAVE_LIGHTREC
   if (lightrec_state && psx_dynarec != DYNAREC_DISABLED)
      lightrec_set_exit_flags(lightrec_state, LIGHTREC_EXIT_CHECK_INTERRUPT);
#endif
   CPU_RecalcIPCache();
}

void CPU_SetKeepRAM(uint8_t *ram)
{
   const bool capable = ram != NULL;
   cpu_keep_ram = ram;
   if (capable == cpu_free_capable)
      return;
   /* everything that looks at free code is chosen here, once: without a
    * disc that has patches the console's own paths run, with no test */
   cpu_free_capable = capable;
   CPU_Run          = capable ? CPU_RunFree : CPU_RunGame;
   GPU_SetFreeCapable(capable);
   DMA_SetFreeCapable(capable);
#ifdef HAVE_LIGHTREC
   /* the dynarec's device handlers and loop are chosen as it is made */
   if (lightrec_state)
      lightrec_plugin_init(NULL);
#endif
}

/* The section's writes are followed from here */
static void cpu_keep_begin(void)
{
   memset(cpu_keep_map, 0, sizeof(cpu_keep_map));
   cpu_keep_track = true;
   cpu_keep_arm   = false;
}

/* A write to the console's RAM while they are: its page is kept first */
static NO_INLINE void cpu_keep_page(uint32_t address)
{
   const uint32_t page = (address & 0x1FFFFF) >> 12;
   if (!(cpu_keep_map[page >> 5] & (1u << (page & 31))))
   {
      cpu_keep_map[page >> 5] |= 1u << (page & 31);
      memcpy(cpu_keep_ram + (page << 12), MainRAM->data8 + (page << 12),
            0x1000);
   }
}

/* A store of the processor's, by its address */
#define CPU_KEEP_STORE(address) \
   do { \
      if (MDFN_UNLIKELY(cpu_keep_track)) \
      { \
         const uint32_t a_ = (address) & addr_mask[(address) >> 29]; \
         if (a_ < 0x00800000) \
            cpu_keep_page(a_); \
      } \
   } while (0)

void CPU_KeepRAMWrite(uint32_t address)
{
   if (cpu_keep_track)
      cpu_keep_page(address);
}

/* Something is about to write that is not followed (a device as time
 * passes, the frontend between runs), or all of the RAM is wanted (a
 * state): every page not kept yet is, and the section's close looks at
 * them all */
static void cpu_keep_complete(void)
{
   uint32_t page;
   if (cpu_keep_arm)
      cpu_keep_begin();
   if (!cpu_keep_track)
      return;
   for (page = 0; page < 0x200; page++)
      if (!(cpu_keep_map[page >> 5] & (1u << (page & 31))))
         memcpy(cpu_keep_ram + (page << 12), MainRAM->data8 + (page << 12),
               0x1000);
   cpu_keep_track = false;
}

/* The console's RAM back as it was at the section's opening: only the
 * pages the section changed are written, and code the processor may have
 * read from them is told of (the recompiler's blocks, the cache) */
static void cpu_put_back_ram(bool close)
{
   uint32_t page;
   const bool all = !cpu_keep_track;
   if (cpu_keep_arm)
   {
      /* nothing of the section's ran */
      if (close)
         cpu_keep_arm = false;
      return;
   }
   for (page = 0; page < 0x200; page++)
   {
      const uint32_t a = page << 12;
      if (!all && !(cpu_keep_map[page >> 5] & (1u << (page & 31))))
         continue;
      if (memcmp(MainRAM->data8 + a, cpu_keep_ram + a, 0x1000))
      {
         memcpy(MainRAM->data8 + a, cpu_keep_ram + a, 0x1000);
         CPU_CodeWritten(0x80000000u | a, 0x1000 / 4);
      }
   }
   /* (left open, the pages kept stay kept: they are as at the opening) */
   if (close)
      cpu_keep_track = false;
}

void CPU_FreeSection(unsigned mode, int32_t timestamp)
{
   const bool on = mode != 0;
   if (mode == 3)
   {
      /* all a section opened with 2 keeps, back now, the section left
       * open: its time stands, an interrupt still waits */
      if (cpu_free_section && cpu_keep)
      {
         GTE_PutBack(cpu_keep_gte);
         memcpy(ScratchRAM->data8, cpu_keep_scratch, sizeof(cpu_keep_scratch));
         if (cpu_keep_ram)
            cpu_put_back_ram(false);
      }
      return;
   }
   if (on == cpu_free_section)
      return;
   if (on && mode == 2)
   {
      GTE_Keep(cpu_keep_gte);
      memcpy(cpu_keep_scratch, ScratchRAM->data8, sizeof(cpu_keep_scratch));
      if (cpu_keep_ram)
      {
         cpu_keep_track = false;
         cpu_keep_arm   = false;
#ifdef HAVE_LIGHTREC
         /* recompiled code writes where nothing sees it: all of it now */
         if (lightrec_state && psx_dynarec != DYNAREC_DISABLED)
            memcpy(cpu_keep_ram, MainRAM->data8, 0x200000);
         else
#endif
         if (cpu_free_on)
            cpu_keep_begin();
         else
            cpu_keep_arm = true;
      }
      cpu_keep = true;
   }
   else if (!on && cpu_keep)
   {
      GTE_PutBack(cpu_keep_gte);
      memcpy(ScratchRAM->data8, cpu_keep_scratch, sizeof(cpu_keep_scratch));
      if (cpu_keep_ram)
         cpu_put_back_ram(true);
      cpu_keep = false;
   }
   if (on)
      cpu_free_section_ts = timestamp;
   cpu_free_section = on;
   cpu_free_watch   = cpu_free_n || on || cpu_free_on;
#ifdef HAVE_LIGHTREC
   if (lightrec_state && psx_dynarec != DYNAREC_DISABLED)
   {
      /* the section's time is the time it was opened at: the cycles the
       * code in it counted are taken back as it closes */
      if (!on)
         lightrec_reset_free_cycle_count(lightrec_state, cpu_free_section_ts);
      /* an interrupt held back by the section can come in now */
      lightrec_set_exit_flags(lightrec_state, LIGHTREC_EXIT_CHECK_INTERRUPT);
   }
#endif
   CPU_RecalcIPCache();
}

bool CPU_InFree(void)
{
#ifdef HAVE_LIGHTREC
   if (lightrec_state && psx_dynarec != DYNAREC_DISABLED)
      return cpu_free_section || lightrec_in_free_block(lightrec_state, NULL);
#endif
   return cpu_free_on;
}

void CPU_SetHalt_method(PS_CPU *self, bool status)
{
   (void)self;
   Halted = status;
#ifdef HAVE_LIGHTREC
   if(status && lightrec_state && psx_dynarec != DYNAREC_DISABLED)
      lightrec_set_exit_flags(lightrec_state, LIGHTREC_EXIT_CHECK_INTERRUPT);
#endif
   CPU_RecalcIPCache();
}

void CPU_AssertIRQ_method(PS_CPU *self, unsigned which, bool asserted)
{
   (void)self;
   assert(which <= 5);

#ifdef HAVE_LIGHTREC
   if(psx_dynarec != DYNAREC_DISABLED)
      lightrec_set_exit_flags(lightrec_state, LIGHTREC_EXIT_CHECK_INTERRUPT);
#endif

   CP0.CAUSE &= ~(1 << (10 + which));

   if (asserted)
      CP0.CAUSE |= 1 << (10 + which);

   CPU_RecalcIPCache();
}

void CPU_AssertIRQ(unsigned which, bool asserted)
{
   CPU_AssertIRQ_method(PSX_CPU, which, asserted);
}

void CPU_SetHalt(bool status)
{
   CPU_SetHalt_method(PSX_CPU, status);
}

void CPU_CodeWritten(uint32_t address, uint32_t words)
{
   uint32_t i;

   for (i = 0; i < words; i++)
   {
      uint32_t   a  = address + 4 * i;
      __ICache *ic = &ICache[(a & 0xFFC) >> 2];

      /* a line that holds the word: the new word in it, the line as it
       * was otherwise, so the cache's timing is the program's own (a
       * patch's word stands where the game's was; dropping the line would
       * make the next fetch of its neighbours a miss the console never
       * had) */
      if (!((ic->TV ^ a) & 0x1FFFFFFC) && !(ic->TV & 0x2))
      {
         const uint8_t *p = (const uint8_t *)(FastMap[a >> FAST_MAP_SHIFT] + a);
         ic->Data = (uint32_t)p[0] | ((uint32_t)p[1] << 8)
            | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
      }
   }
#ifdef HAVE_LIGHTREC
   if (lightrec_state)
      lightrec_invalidate(lightrec_state, address, words * 4);
#endif
}

#ifdef HAVE_LIGHTREC
void CPU_LightrecClear(uint32_t addr, uint32_t size)
{
   CPU_LightrecClear_method(PSX_CPU, addr, size);
}
#endif

const uint8_t *PSX_LoadExpansion1(void);

/* The ICache union's two arms cover the same bytes. Spelled with the
 * underlying types: ICache and ICache_Bulk are macros over s_cpu. */
typedef char cpu_icache_arms_cover_the_same_bytes
      [(sizeof(CPU_ICache[1024]) == sizeof(uint32_t[2048])) ? 1 : -1];

void CPU_Power(PS_CPU *self)
{
   unsigned i;

   (void)self;


   memset(GPR, 0, 32 * sizeof(uint32_t));
   memset(cpu_CP0p, 0, sizeof(*cpu_CP0p));
   LO = 0;
   HI = 0;

   gte_ts_done    = 0;
   muldiv_ts_done = 0;

   BACKED_PC      = 0xBFC00000;
   BACKED_new_PC  = BACKED_PC + 4;
   BDBT           = 0;

   BACKED_LDWhich = 0x22;
   BACKED_LDValue = 0;
   LDAbsorb       = 0;
   memset(ReadAbsorb, 0, sizeof(ReadAbsorb));
   ReadAbsorbWhich = 0;
   ReadFudge       = 0;

   cpu_free_on      = false;
   cpu_free_section = false;
   cpu_keep         = false;
   cpu_keep_track   = false;
   cpu_keep_arm     = false;
   cpu_free_watch   = cpu_free_n != 0;

   CP0.SR |= (1 << 22); /* BEV */
   CP0.SR |= (1 << 21); /* TS  */

   CP0.PRID = 0x2;

   CPU_RecalcIPCache();

   BIU = 0;

   memset(ScratchRAM->data8, 0, 1024);

   PGXP_Init();

   /* Not quite sure about these poweron/reset values: */
   for (i = 0; i < 1024; i++)
   {
      ICache[i].TV   = 0x2 | ((BIU & 0x800) ? 0x0 : 0x1);
      ICache[i].Data = 0;
   }

   GTE_Power();

#ifdef HAVE_LIGHTREC
   next_interpreter = 0;
   prev_dynarec     = psx_dynarec;
   prev_invalidate  = psx_dynarec_invalidate;
   prev_spgp_opt = psx_dynarec_spgp_opt;
   pgxpMode         = PGXP_GetModes();
   if (psx_dynarec != DYNAREC_DISABLED)
      lightrec_plugin_init(self);
#endif
}

/* Free code being run (nearly always, in a patch's wait) or a free
 * section, the pipeline as it was when free code was entered, and what a
 * section puts back at its close. One section of the state for both CPU
 * cores, written only when there is something in it; called only with a
 * disc that has patches, so a state made without them is as it was */
int CPU_FreeStateAction(StateMem *sm, const unsigned load, const bool data_only)
{
   int ret = 1;
   SFORMAT FreeRegs[] =
   {
      SFVAR(cpu_free_on),
      SFVAR(cpu_free_section),
      SFVAR(cpu_free_section_ts),
      SFARRAY(cpu_free_absorb, sizeof(cpu_free_absorb)),
      SFVAR(cpu_free_absorb_which),
      SFVAR(cpu_free_fudge),
      SFVAR(cpu_free_gte),
      SFVAR(cpu_free_muldiv),
      SFVAR(cpu_keep),
      SFARRAY32(cpu_keep_gte, 65),
      SFARRAY(cpu_keep_scratch, sizeof(cpu_keep_scratch)),
      SFEND
   };
   SFORMAT KeepRAM[] =
   {
      SFARRAY(cpu_keep_ram, 0x200000),
      SFEND
   };
   if (!cpu_free_capable)
      return 1;
   if (load)
   {
      cpu_free_on      = false;
      cpu_free_section = false;
      cpu_keep         = false;
      cpu_keep_track   = false;
      cpu_keep_arm     = false;
      ret &= MDFNSS_StateActionOptional(sm, load, data_only, FreeRegs,
            "CPUFREE");
      if (cpu_keep && cpu_keep_ram)
         ret &= MDFNSS_StateActionOptional(sm, load, data_only, KeepRAM,
               "CPUKEEPR");
      else
         cpu_keep = false;
      cpu_free_watch = cpu_free_n || cpu_free_section || cpu_free_on;
   }
   else if (cpu_free_on || cpu_free_section)
   {
      ret &= MDFNSS_StateAction(sm, load, data_only, FreeRegs, "CPUFREE");
      if (cpu_keep && cpu_keep_ram)
      {
         /* all of it, as a state has it */
         cpu_keep_complete();
         ret &= MDFNSS_StateAction(sm, load, data_only, KeepRAM,
               "CPUKEEPR");
      }
   }
   return ret;
}

int CPU_StateAction(PS_CPU *self, StateMem *sm, const unsigned load, const bool data_only)
{
   SFORMAT StateRegs[] =
   {
      SFARRAY32(GPR, 32),
      SFVAR(LO),
      SFVAR(HI),
      SFVAR(BACKED_PC),
      SFVAR(BACKED_new_PC),
      SFVAR(BDBT),

      SFVAR(IPCache),
      SFVAR(Halted),

      SFVAR(BACKED_LDWhich),
      SFVAR(BACKED_LDValue),
      SFVAR(LDAbsorb),

      SFVAR(next_event_ts),
      SFVAR(gte_ts_done),
      SFVAR(muldiv_ts_done),

      SFVAR(BIU),
      SFVAR(ICache_Bulk),

      SFVARN(cpu_CP0p->Regs, "cpu_CP0.Regs"),

      SFARRAY(ReadAbsorb, 0x20),
      SFVARN(ReadAbsorb[0x20], "ReadAbsorbDummy"),
      SFVAR(ReadAbsorbWhich),
      SFVAR(ReadFudge),

      SFARRAYN(ScratchRAM->data8, 1024, "ScratchRAM.data8"),

      SFEND
   };
   int ret = MDFNSS_StateAction(sm, load, data_only, StateRegs, "CPU");

   ret &= GTE_StateAction(sm, load, data_only);

   if (load)
   {
#ifdef HAVE_LIGHTREC
      if (psx_dynarec != DYNAREC_DISABLED)
      {
         if (lightrec_state)
         {
            /* Hack to prevent Dynarec + Runahead from causing a crash by
             * switching to lightrec interpreter after load state in bios */
            if (psx_dynarec != DYNAREC_RUN_INTERPRETER &&
                BACKED_PC >= 0xBFC00000 && BACKED_PC <= 0xBFC80000)
            {
               if (next_interpreter == 0)
               {
                  log_cb(RETRO_LOG_INFO, "PC 0x%08x Dynarec using interpreter for a few "
                                         "frames, avoid crash due to Runahead\n", BACKED_PC);
                  /* All code goes, as a new lightrec would start: in
                   * place, so a state load allocates nothing. */
                  lightrec_free_all_code(lightrec_state);
               }
               /* run lightrec's interpreter for a few frames
                * 76 for NTSC, 93 for PAL seems to prevent crash at max runahead */
               next_interpreter = 93;
            }
            else
               lightrec_invalidate_all(lightrec_state);
         }
         else
            lightrec_plugin_init(self);
      }
#endif
      ReadAbsorbWhich &= 0x1F;
      /* BACKED_LDWhich must be a valid GPR index (0..31) or the dummy
       * slot (0x22). Any other value (including 0x20, the dummy slot
       * from previous save-state versions) is sanitized to the new
       * dummy index. */
      if (BACKED_LDWhich > 31)
         BACKED_LDWhich = 0x22;
   }
   return ret;
}

void CPU_SetBIU(PS_CPU *self, uint32_t val)
{
   const uint32_t old_BIU = BIU;
   (void)self;

   BIU = val & ~(0x440);

   if ((BIU ^ old_BIU) & 0x800)
   {
      unsigned i;
      if (BIU & 0x800) /* ICache enabled */
      {
         for (i = 0; i < 1024; i++)
            ICache[i].TV &= ~0x1;
      }
      else             /* ICache disabled */
      {
         for (i = 0; i < 1024; i++)
            ICache[i].TV |= 0x1;
      }
   }
}

uint32_t CPU_GetBIU(PS_CPU *self)
{
   (void)self;
   return BIU;
}

/* ReadMemory_u{8,16,32} - the templated PS_CPU::ReadMemory<T> body
 * collapsed into three explicit functions.  The original branched
 * on sizeof(T); now the size is implicit in the function name and
 * the dead branches are removed.  DS24 and LWC_timing only ever
 * apply to the 32-bit path - the 8 and 16 variants drop those
 * arguments. */

static INLINE uint8_t ReadMemory_u8(int32_t *timestamp, uint32_t address)
{
   uint8_t ret;
   int32_t lts;

   ReadAbsorb[ReadAbsorbWhich] = 0;
   ReadAbsorbWhich             = 0;

   address &= addr_mask[address >> 29];

   if (address >= 0x1F800000 && address <= 0x1F8003FF)
   {
      LDAbsorb = 0;
      return MASMEM_ReadU8(ScratchRAM, address & 0x3FF);
   }

   *timestamp += (ReadFudge >> 4) & 2;

   lts        = *timestamp;
   ret        = PSX_MemRead8(&lts, address);
   lts       += 2;

   LDAbsorb   = (lts - *timestamp);
   *timestamp = lts;

   return ret;
}

static INLINE uint16_t ReadMemory_u16(int32_t *timestamp, uint32_t address)
{
   uint16_t ret;
   int32_t lts;

   ReadAbsorb[ReadAbsorbWhich] = 0;
   ReadAbsorbWhich             = 0;

   address &= addr_mask[address >> 29];

   if (address >= 0x1F800000 && address <= 0x1F8003FF)
   {
      LDAbsorb = 0;
      return MASMEM_ReadU16(ScratchRAM, address & 0x3FF);
   }

   *timestamp += (ReadFudge >> 4) & 2;

   lts        = *timestamp;
   ret        = PSX_MemRead16(&lts, address);
   lts       += 2;

   LDAbsorb   = (lts - *timestamp);
   *timestamp = lts;

   return ret;
}

static INLINE uint32_t ReadMemory_u32(int32_t *timestamp, uint32_t address, bool DS24, bool LWC_timing)
{
   uint32_t ret;
   int32_t lts;

   ReadAbsorb[ReadAbsorbWhich] = 0;
   ReadAbsorbWhich             = 0;

   address &= addr_mask[address >> 29];

   if (address >= 0x1F800000 && address <= 0x1F8003FF)
   {
      LDAbsorb = 0;
      if (DS24)
         return MASMEM_ReadU24(ScratchRAM, address & 0x3FF);
      return MASMEM_ReadU32(ScratchRAM, address & 0x3FF);
   }

   *timestamp += (ReadFudge >> 4) & 2;

   lts = *timestamp;
   if (DS24)
      ret = PSX_MemRead24(&lts, address) & 0xFFFFFF;
   else
      ret = PSX_MemRead32(&lts, address);

   if (LWC_timing)
      lts += 1;
   else
      lts += 2;

   LDAbsorb   = (lts - *timestamp);
   *timestamp = lts;

   return ret;
}

/* WriteMemory_u{8,16,32} - mirror of ReadMemory_u{8,16,32}.  The
 * IsC (CP0.SR & 0x10000) "isolate cache" path is shared since it's
 * width-agnostic except for the scratchpad write at the end.
 *
 * Performance note: the original function was a single template
 * with size-branching scattered through both the normal and IsC
 * paths.  Splitting by width strips dead branches at compile time
 * - the u8 and u16 paths drop the DS24 flag entirely, since
 * 24-bit writes only happen on the 32-bit path. */

static INLINE void WriteMemory_IsC_misc(uint32_t address, uint32_t value)
{
   if (BIU & BIU_ENABLE_ICACHE_S1)
   {
      if (BIU & (BIU_TAG_TEST_MODE | BIU_INVALIDATE_MODE | BIU_LOCK_MODE))
      {
         const uint8_t valid_bits = (BIU & BIU_TAG_TEST_MODE)
            ? ((value << ((address & 0x3) * 8)) & 0x0F) : 0x00;
         __ICache *ICI = &ICache[((address & 0xFF0) >> 2)];
         unsigned i;

         for (i = 0; i < 4; i++)
            ICI[i].TV = ((valid_bits & (1U << i)) ? 0x00 : 0x02)
                      | (address & 0xFFFFFFF0) | (i << 2);
      }
      else
         ICache[(address & 0xFFC) >> 2].Data = value << ((address & 0x3) * 8);
   }
}

static INLINE void WriteMemory_u8(int32_t *timestamp, uint32_t address, uint32_t value)
{
   if (MDFN_LIKELY(!(CP0.SR & 0x10000)))
   {
      address &= addr_mask[address >> 29];

      if (address >= 0x1F800000 && address <= 0x1F8003FF)
      {
         MASMEM_WriteU8(ScratchRAM, address & 0x3FF, value);
         return;
      }
      PSX_MemWrite8(*timestamp, address, value);
      return;
   }

   WriteMemory_IsC_misc(address, value);

   if ((BIU & 0x081) == 0x080)
      MASMEM_WriteU8(ScratchRAM, address & 0x3FF, value);
}

static INLINE void WriteMemory_u16(int32_t *timestamp, uint32_t address, uint32_t value)
{
   if (MDFN_LIKELY(!(CP0.SR & 0x10000)))
   {
      address &= addr_mask[address >> 29];

      if (address >= 0x1F800000 && address <= 0x1F8003FF)
      {
         MASMEM_WriteU16(ScratchRAM, address & 0x3FF, value);
         return;
      }
      PSX_MemWrite16(*timestamp, address, value);
      return;
   }

   WriteMemory_IsC_misc(address, value);

   if ((BIU & 0x081) == 0x080)
      MASMEM_WriteU16(ScratchRAM, address & 0x3FF, value);
}

static INLINE void WriteMemory_u32(int32_t *timestamp, uint32_t address, uint32_t value, bool DS24)
{
   if (MDFN_LIKELY(!(CP0.SR & 0x10000)))
   {
      address &= addr_mask[address >> 29];

      if (address >= 0x1F800000 && address <= 0x1F8003FF)
      {
         if (DS24)
            MASMEM_WriteU24(ScratchRAM, address & 0x3FF, value);
         else
            MASMEM_WriteU32(ScratchRAM, address & 0x3FF, value);
         return;
      }

      if (DS24)
         PSX_MemWrite24(*timestamp, address, value);
      else
         PSX_MemWrite32(*timestamp, address, value);
      return;
   }

   WriteMemory_IsC_misc(address, value);

   if ((BIU & 0x081) == 0x080)
   {
      if (DS24)
         MASMEM_WriteU24(ScratchRAM, address & 0x3FF, value);
      else
         MASMEM_WriteU32(ScratchRAM, address & 0x3FF, value);
   }
}

//
// ICache emulation here is not very accurate.  More accurate emulation had about a 6% performance penalty for simple
// code that just looped infinitely, with no tangible known benefit for commercially-released games.
//
// We do emulate the tag test mode functionality in regards to loading custom tag, valid bits, and instruction word data, as it could
// hypothetically be useful for homebrew.  However, due to inaccuracies, it's possible to load a tag for an address in the non-cached
// 0xA0000000-0xBFFFFFFF range, jump to the address, and have it execute out of instruction cache, which is wrong and not possible on a PS1.
//
// The other major inaccuracy here is how the region 0x80000000-0x9FFFFFFF is handled.  On a PS1, when fetching instruction word data
// from this region, the upper bit is forced to 0 before the tag compare(though the tag compare IS a full 20 bit compare),
// and this address with the upper bit set to 0 is also written to the tag on cache miss.  We don't do the address masking here,
// so in addition to the tag test mode implications, a program that jumps from somewhere in 0x00000000-0x1FFFFFFF to the corresponding
// location in 0x80000000-0x9FFFFFFF will always cause a cache miss in Mednafen.
//
// On a PS1, icache miss fill size can be programmed to 2, 4, 8, or 16 words(though 4 words is the nominally-correct setting).  We always emulate the cache
// miss fill size as 4-words.  Fill size of 8-words and 16-words are buggy on a PS1, and will write the wrong instruction data values(or read from the wrong
// addresses?) to cache when a cache miss occurs on an address that isn't aligned to a 4-word boundary.
// Fill size of 2-words seems to work on a PS1, and even behaves as if the line size is 2 words in regards to clearing
// the valid bits(when the tag matches, of course), but is obviously not very efficient unless running code that's just endless branching.
//
static INLINE uint32_t ReadInstruction(int32_t *timestamp, uint32_t address)
{
   uint32_t instr;

   instr = ICache[(address & 0xFFC) >> 2].Data;

   if (ICache[(address & 0xFFC) >> 2].TV != address)
   {
      ReadAbsorb[ReadAbsorbWhich] = 0;
      ReadAbsorbWhich             = 0;

      if (address >= 0xA0000000 || !(BIU & 0x800))
      {
         const uint8_t *_p = (const uint8_t *)(FastMap[address >> FAST_MAP_SHIFT] + address);
#ifdef MSB_FIRST
         instr = (uint32_t)_p[0]
               | ((uint32_t)_p[1] << 8)
               | ((uint32_t)_p[2] << 16)
               | ((uint32_t)_p[3] << 24);
#else
         memcpy(&instr, _p, 4);
#endif

         if (!psx_gte_overclock)
            *timestamp += 4; /* Approximate best-case cache-disabled time. */
      }
      else
      {
         __ICache    *ICI = &ICache[((address & 0xFF0) >> 2)];
         const uint8_t *FMP = (uint8_t *)(FastMap[(address & 0xFFFFFFF0) >> FAST_MAP_SHIFT] + (address & 0xFFFFFFF0));

         /* | 0x2 to simulate (in)validity bits. */
         ICI[0x00].TV = (address & 0xFFFFFFF0) | 0x0 | 0x2;
         ICI[0x01].TV = (address & 0xFFFFFFF0) | 0x4 | 0x2;
         ICI[0x02].TV = (address & 0xFFFFFFF0) | 0x8 | 0x2;
         ICI[0x03].TV = (address & 0xFFFFFFF0) | 0xC | 0x2;

         if (!psx_gte_overclock)
            *timestamp += 3;

         switch (address & 0xC)
         {
            case 0x0:
               if (!psx_gte_overclock)
                  (*timestamp)++;
               ICI[0x00].TV  &= ~0x2;
#ifdef MSB_FIRST
               ICI[0x00].Data = (uint32_t)FMP[0x0]
                              | ((uint32_t)FMP[0x1] << 8)
                              | ((uint32_t)FMP[0x2] << 16)
                              | ((uint32_t)FMP[0x3] << 24);
#else
               memcpy(&ICI[0x00].Data, &FMP[0x0], 4);
#endif
            case 0x4:
               if (!psx_gte_overclock)
                  (*timestamp)++;
               ICI[0x01].TV  &= ~0x2;
#ifdef MSB_FIRST
               ICI[0x01].Data = (uint32_t)FMP[0x4]
                              | ((uint32_t)FMP[0x5] << 8)
                              | ((uint32_t)FMP[0x6] << 16)
                              | ((uint32_t)FMP[0x7] << 24);
#else
               memcpy(&ICI[0x01].Data, &FMP[0x4], 4);
#endif
            case 0x8:
               if (!psx_gte_overclock)
                  (*timestamp)++;
               ICI[0x02].TV  &= ~0x2;
#ifdef MSB_FIRST
               ICI[0x02].Data = (uint32_t)FMP[0x8]
                              | ((uint32_t)FMP[0x9] << 8)
                              | ((uint32_t)FMP[0xA] << 16)
                              | ((uint32_t)FMP[0xB] << 24);
#else
               memcpy(&ICI[0x02].Data, &FMP[0x8], 4);
#endif
            case 0xC:
               if (!psx_gte_overclock)
                  (*timestamp)++;
               ICI[0x03].TV  &= ~0x2;
#ifdef MSB_FIRST
               ICI[0x03].Data = (uint32_t)FMP[0xC]
                              | ((uint32_t)FMP[0xD] << 8)
                              | ((uint32_t)FMP[0xE] << 16)
                              | ((uint32_t)FMP[0xF] << 24);
#else
               memcpy(&ICI[0x03].Data, &FMP[0xC], 4);
#endif
               break;
         }
         instr = ICache[(address & 0xFFC) >> 2].Data;
      }
   }

   return instr;
}

/* The same, inlined at every place of the run loop without free code */
#if defined(__GNUC__)
static inline __attribute__((always_inline)) uint32_t ReadInstructionInline(
      int32_t *timestamp, uint32_t address)
#else
static INLINE uint32_t ReadInstructionInline(int32_t *timestamp, uint32_t address)
#endif
{
   uint32_t instr;

   instr = ICache[(address & 0xFFC) >> 2].Data;

   if (ICache[(address & 0xFFC) >> 2].TV != address)
   {
      ReadAbsorb[ReadAbsorbWhich] = 0;
      ReadAbsorbWhich             = 0;

      if (address >= 0xA0000000 || !(BIU & 0x800))
      {
         const uint8_t *_p = (const uint8_t *)(FastMap[address >> FAST_MAP_SHIFT] + address);
#ifdef MSB_FIRST
         instr = (uint32_t)_p[0]
               | ((uint32_t)_p[1] << 8)
               | ((uint32_t)_p[2] << 16)
               | ((uint32_t)_p[3] << 24);
#else
         memcpy(&instr, _p, 4);
#endif

         if (!psx_gte_overclock)
            *timestamp += 4; /* Approximate best-case cache-disabled time. */
      }
      else
      {
         __ICache    *ICI = &ICache[((address & 0xFF0) >> 2)];
         const uint8_t *FMP = (uint8_t *)(FastMap[(address & 0xFFFFFFF0) >> FAST_MAP_SHIFT] + (address & 0xFFFFFFF0));

         /* | 0x2 to simulate (in)validity bits. */
         ICI[0x00].TV = (address & 0xFFFFFFF0) | 0x0 | 0x2;
         ICI[0x01].TV = (address & 0xFFFFFFF0) | 0x4 | 0x2;
         ICI[0x02].TV = (address & 0xFFFFFFF0) | 0x8 | 0x2;
         ICI[0x03].TV = (address & 0xFFFFFFF0) | 0xC | 0x2;

         if (!psx_gte_overclock)
            *timestamp += 3;

         switch (address & 0xC)
         {
            case 0x0:
               if (!psx_gte_overclock)
                  (*timestamp)++;
               ICI[0x00].TV  &= ~0x2;
#ifdef MSB_FIRST
               ICI[0x00].Data = (uint32_t)FMP[0x0]
                              | ((uint32_t)FMP[0x1] << 8)
                              | ((uint32_t)FMP[0x2] << 16)
                              | ((uint32_t)FMP[0x3] << 24);
#else
               memcpy(&ICI[0x00].Data, &FMP[0x0], 4);
#endif
            case 0x4:
               if (!psx_gte_overclock)
                  (*timestamp)++;
               ICI[0x01].TV  &= ~0x2;
#ifdef MSB_FIRST
               ICI[0x01].Data = (uint32_t)FMP[0x4]
                              | ((uint32_t)FMP[0x5] << 8)
                              | ((uint32_t)FMP[0x6] << 16)
                              | ((uint32_t)FMP[0x7] << 24);
#else
               memcpy(&ICI[0x01].Data, &FMP[0x4], 4);
#endif
            case 0x8:
               if (!psx_gte_overclock)
                  (*timestamp)++;
               ICI[0x02].TV  &= ~0x2;
#ifdef MSB_FIRST
               ICI[0x02].Data = (uint32_t)FMP[0x8]
                              | ((uint32_t)FMP[0x9] << 8)
                              | ((uint32_t)FMP[0xA] << 16)
                              | ((uint32_t)FMP[0xB] << 24);
#else
               memcpy(&ICI[0x02].Data, &FMP[0x8], 4);
#endif
            case 0xC:
               if (!psx_gte_overclock)
                  (*timestamp)++;
               ICI[0x03].TV  &= ~0x2;
#ifdef MSB_FIRST
               ICI[0x03].Data = (uint32_t)FMP[0xC]
                              | ((uint32_t)FMP[0xD] << 8)
                              | ((uint32_t)FMP[0xE] << 16)
                              | ((uint32_t)FMP[0xF] << 24);
#else
               memcpy(&ICI[0x03].Data, &FMP[0xC], 4);
#endif
               break;
         }
         instr = ICache[(address & 0xFFC) >> 2].Data;
      }
   }

   return instr;
}

static uint32_t NO_INLINE CPU_Exception(uint32_t code, uint32_t PC, const uint32_t NP, const uint32_t instr)
{
   uint32_t handler = 0x80000080;

   assert(code < 16);

   if (CP0.SR & (1 << 22)) /* BEV */
      handler = 0xBFC00180;

   CP0.EPC = PC;
   if (BDBT & 2)
   {
      CP0.EPC -= 4;
      CP0.TAR  = NP;
   }

   /* "Push" IEc and KUc (so that the new IEc and KUc are 0) */
   CP0.SR = (CP0.SR & ~0x3F) | ((CP0.SR << 2) & 0x3F);

   /* Setup cause register */
   CP0.CAUSE &= 0x0000FF00;
   CP0.CAUSE |= code << 2;

   CP0.CAUSE |= BDBT << 30;
   CP0.CAUSE |= (instr << 2) & (0x3 << 28); /* CE */

   CPU_RecalcIPCache();

   BDBT = 0;

   return handler;
}

#define BACKING_TO_ACTIVE			\
	PC = BACKED_PC;				\
	new_PC = BACKED_new_PC;			\
	LDWhich = BACKED_LDWhich;		\
	LDValue = BACKED_LDValue;

#define ACTIVE_TO_BACKING			\
	BACKED_PC = PC;				\
	BACKED_new_PC = new_PC;			\
	BACKED_LDWhich = LDWhich;		\
	BACKED_LDValue = LDValue;

//
//
#define GPR_DEPRES_BEGIN { uint8_t back = ReadAbsorb[0];
#define GPR_DEP(n) { unsigned tn = (n); ReadAbsorb[tn] = 0; }
#define GPR_RES(n) { unsigned tn = (n); ReadAbsorb[tn] = 0; }
#define GPR_DEPRES_END ReadAbsorb[0] = back; }

/* The run loop without free code: the console's, as it always was */
#define CPU_RUN_NAME CPU_RunReal
#define CPU_RUN_FREE 0
#define CPU_FREE_FETCH() do { instr = ReadInstructionInline(&timestamp, PC); } while (0)
#define CPU_FREE_END() do { } while (0)
#include "cpu_run.h"
#undef CPU_RUN_NAME
#undef CPU_RUN_FREE
#undef CPU_FREE_FETCH
#undef CPU_FREE_END

/* And with it, for a disc that has patches (CPU_SetKeepRAM) */
#define CPU_RUN_NAME CPU_RunRealFree
#define CPU_RUN_FREE 1
   /* A free range's instruction: fetched as memory is read, at no cost
    * and not through the cache; the pipeline kept as it was on the way in
    * and put back on the way out (CPU_SetFreeRanges) */
#define CPU_FREE_FETCH() \
   do { \
      if (MDFN_UNLIKELY(cpu_free_watch)) \
      { \
         const bool free_ = cpu_free_section || cpu_is_free(PC); \
         /* no interrupt is taken in a section (it waits for the close) */ \
         if (cpu_free_section && !Halted && !cpu_Idle) \
            IPCache = 0; \
         if (free_ && !cpu_free_on) \
         { \
            if (cpu_keep_arm) \
               cpu_keep_begin(); \
            memcpy(cpu_free_absorb, ReadAbsorb, sizeof(cpu_free_absorb)); \
            cpu_free_absorb_which = ReadAbsorbWhich; \
            cpu_free_fudge        = ReadFudge; \
            cpu_free_gte          = gte_ts_done - timestamp; \
            cpu_free_muldiv       = muldiv_ts_done - timestamp; \
         } \
         else if (!free_ && cpu_free_on) \
         { \
            memcpy(ReadAbsorb, cpu_free_absorb, sizeof(cpu_free_absorb)); \
            ReadAbsorbWhich = cpu_free_absorb_which; \
            ReadFudge       = cpu_free_fudge; \
            gte_ts_done     = timestamp + cpu_free_gte; \
            muldiv_ts_done  = timestamp + cpu_free_muldiv; \
         } \
         cpu_free_on    = free_; \
         cpu_free_watch = cpu_free_n || cpu_free_section || free_; \
         if (free_) \
         { \
            const uint8_t *p_ = (const uint8_t *)(FastMap[PC >> FAST_MAP_SHIFT] + PC); \
            cpu_free_ts = timestamp; \
            instr = (uint32_t)p_[0] | ((uint32_t)p_[1] << 8) \
               | ((uint32_t)p_[2] << 16) | ((uint32_t)p_[3] << 24); \
            break; \
         } \
      } \
      instr = ReadInstruction(&timestamp, PC); \
   } while (0)
   /* The end of a free range's instruction: its cycles taken back */
#define CPU_FREE_END() \
   do { if (MDFN_UNLIKELY(cpu_free_on)) timestamp = cpu_free_ts; } while (0)
#include "cpu_run.h"
#undef CPU_RUN_NAME
#undef CPU_RUN_FREE
#undef CPU_FREE_FETCH
#undef CPU_FREE_END

/* What every run begins with: the dynarec's options followed */
static INLINE void cpu_run_begin(PS_CPU *self)
{
#ifdef HAVE_LIGHTREC
   /* Track options changing. */
   /* Cycle-cost changes are handled by lightrec itself (it invalidates
    * and frees all compiled blocks); no re-init needed. */
   if (lightrec_state && psx_dynarec != DYNAREC_DISABLED)
   {
      lightrec_set_cycles_per_opcode(lightrec_state, psx_dynarec_op_cycles);
      lightrec_set_mem_cycle_penalty(lightrec_state,
                                     (psx_dynarec_op_cycles == 1) ? 1 : 0);
   }

   if (MDFN_UNLIKELY(psx_dynarec != prev_dynarec || pgxpMode != PGXP_GetModes()) ||
       prev_invalidate != psx_dynarec_invalidate || prev_spgp_opt != psx_dynarec_spgp_opt)
   {
      /* Init lightrec when changing dynarec, invalidate, or PGXP option;
       * cleans entire state if already running. */
      if (psx_dynarec == DYNAREC_DISABLED)
      {
         /* Switching to (or already on) the interpreter. Only copy the GTE
          * register bank back out of lightrec if lightrec was actually
          * running - otherwise lightrec_regs is NULL (it's only set up by
          * lightrec_plugin_init), and an option toggle while the interpreter
          * has been the backend since boot would dereference NULL here (#968). */
         if (lightrec_state)
         {
            GTE_SwitchRegisters(false,lightrec_regs->cp2d);
            CPU_SwitchCP0(NULL);
         }
      }
      else
         lightrec_plugin_init(self);
      prev_dynarec    = psx_dynarec;
      pgxpMode        = PGXP_GetModes();
      prev_invalidate = psx_dynarec_invalidate;
      prev_spgp_opt = psx_dynarec_spgp_opt;
   }

   if (next_interpreter > 0)
      next_interpreter--;

#endif
}

static int32_t CPU_RunGame(PS_CPU *self, int32_t timestamp_in)
{
   cpu_run_begin(self);
#ifdef HAVE_LIGHTREC
   if (psx_dynarec != DYNAREC_DISABLED)
      return lightrec_plugin_execute(self, timestamp_in);
#endif
   return CPU_RunReal(self, timestamp_in);
}

/* With a disc that has patches: the loops that know free code */
static int32_t CPU_RunFree(PS_CPU *self, int32_t timestamp_in)
{
   cpu_run_begin(self);
#ifdef HAVE_LIGHTREC
   if (psx_dynarec != DYNAREC_DISABLED)
      return lightrec_plugin_execute_free(self, timestamp_in);
#endif
   return CPU_RunRealFree(self, timestamp_in);
}

/* The console's own, or with a disc that has patches (CPU_SetKeepRAM) the
 * one whose loops know free code: chosen once, so that without such a
 * disc nothing looks */
int32_t (*CPU_Run)(PS_CPU *self, int32_t timestamp_in) = CPU_RunGame;

#undef BEGIN_OPF
#undef END_OPF
#undef MK_OPF

#define MK_OPF(op, funct)	((op) ? (0x40 | (op)) : (funct))
#define BEGIN_OPF(op, funct) case MK_OPF(op, funct): {
#define END_OPF } break;

#ifdef HAVE_LIGHTREC
#define ARRAY_SIZE(x) (sizeof(x) ? sizeof(x) / sizeof((x)[0]) : 0)

#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#	define LE32TOH(x)	__builtin_bswap32(x)
#	define HTOLE32(x)	__builtin_bswap32(x)
#	define LE16TOH(x)	__builtin_bswap16(x)
#	define HTOLE16(x)	__builtin_bswap16(x)
#else
#	define LE32TOH(x)	(x)
#	define HTOLE32(x)	(x)
#	define LE16TOH(x)	(x)
#	define HTOLE16(x)	(x)
#endif

enum opcodes {
        OP_SPECIAL              = 0x00,
        OP_REGIMM               = 0x01,
        OP_J                    = 0x02,
        OP_JAL                  = 0x03,
        OP_BEQ                  = 0x04,
        OP_BNE                  = 0x05,
        OP_BLEZ                 = 0x06,
        OP_BGTZ                 = 0x07,
        OP_ADDI                 = 0x08,
        OP_ADDIU                = 0x09,
        OP_SLTI                 = 0x0a,
        OP_SLTIU                = 0x0b,
        OP_ANDI                 = 0x0c,
        OP_ORI                  = 0x0d,
        OP_XORI                 = 0x0e,
        OP_LUI                  = 0x0f,
        OP_CP0                  = 0x10,
        OP_CP2                  = 0x12,
        OP_LB                   = 0x20,
        OP_LH                   = 0x21,
        OP_LWL                  = 0x22,
        OP_LW                   = 0x23,
        OP_LBU                  = 0x24,
        OP_LHU                  = 0x25,
        OP_LWR                  = 0x26,
        OP_SB                   = 0x28,
        OP_SH                   = 0x29,
        OP_SWL                  = 0x2a,
        OP_SW                   = 0x2b,
        OP_SWR                  = 0x2e,
        OP_LWC2                 = 0x32,
        OP_SWC2                 = 0x3a,
};

/* R3: was `static char *name = (char*) "beetle_psx_libretro"`,
 * a const-cast lie (the literal lives in .rodata).  Switching to a
 * writable char array mirrors what lightrec_init's `char *` arg
 * expects without the const cast. */
static char name[] = "beetle_psx_libretro";

#ifdef LIGHTREC_DEBUG
uint32_t lightrec_begin_cycles = 0;

uint32_t hash_calculate(const void *buffer, uint32_t count)
{
	unsigned int i;
	uint32_t *data = (uint32_t *) buffer;
	uint32_t hash = 0xffffffff;

	count /= 4;
	for(i = 0; i < count; ++i) {
		hash += data[i];
		hash += (hash << 10);
		hash ^= (hash >> 6);
	}

	hash += (hash << 3);
	hash ^= (hash >> 11);
	hash += (hash << 15);
	return hash;
}

static void print_for_big_ass_debugger(int32_t timestamp, uint32_t PC)
{
	uint8_t *psxM = (uint8_t *) MainRAM->data8;
	uint8_t *psxR = (uint8_t *) BIOSROM->data8;
	uint8_t *psxH = (uint8_t *) ScratchRAM->data8;

	uint8_t i;

	log_cb(RETRO_LOG_DEBUG, "CYCLE 0x%08x PC 0x%08x", timestamp, PC);

#ifdef LIGHTREC_VERY_DEBUG
	log_cb(RETRO_LOG_DEBUG, " RAM 0x%08x SCRATCH 0x%08x",
		hash_calculate(psxM, 0x200000),
		hash_calculate(psxH, 0x400));
#endif

	log_cb(RETRO_LOG_DEBUG, " CP0 0x%08x",
		hash_calculate(&cpu_CP0p->Regs,
			sizeof(cpu_CP0p->Regs)));

#ifdef LIGHTREC_VERY_DEBUG
	for (i = 0; i < 32; i++)
		log_cb(RETRO_LOG_DEBUG, " GPR[%i] 0x%08x", i, GPR[i]);
	log_cb(RETRO_LOG_DEBUG, " LO 0x%08x", LO);
	log_cb(RETRO_LOG_DEBUG, " HI 0x%08x", HI);
#else
	log_cb(RETRO_LOG_DEBUG, " GPR 0x%08x", hash_calculate(&GPR, 32*sizeof(uint32_t)));
#endif
	log_cb(RETRO_LOG_DEBUG, "\n");
}
#endif /* LIGHTREC_DEBUG */

static void pgxp_cop2_notify(struct lightrec_state *state, uint32_t op, uint32_t data)
{
	if((op >> 26) == OP_CP2) {
		switch ((op >> 21) & 0x1F) {
			case 0x00: PGXP_GTE_MFC2(op, data, data); break;
			case 0x02: PGXP_GTE_CFC2(op, data, data); break;
			case 0x04: PGXP_GTE_MTC2(op, data, data); break;
			case 0x06: PGXP_GTE_CTC2(op, data, data); break;
		}
	}
}

/* PGXP CPU-mode tracking hook for the lightrec recompiler.  Installed in
 * pgxp_ops.pgxp_cpu only while PGXP_MODE_CPU is active.  lightrec calls
 * this before each tracked non-memory op with the pre-op source values and
 * the result it is about to produce, which is exactly what the
 * interpreter's per-instruction hooks pass; route them to the unified
 * PGXP_CPU dispatcher.  Loads and stores arrive through the memory-map
 * ops (pgxp_nonhw_regs_ops / pgxp_hw_regs_ops) as in Memory Only mode. */
static void pgxp_cpu_track(struct lightrec_state *state, uint32_t instr,
                           uint32_t rd, uint32_t rs, uint32_t rt,
                           uint32_t hi, uint32_t lo, uint32_t addr)
{
	(void)state;
	PGXP_CPU_Dispatch(instr, rd, rs, rt, hi, lo, addr);
}

static void pgxp_addu_identity_track(struct lightrec_state *state,
		uint32_t instr, uint32_t value)
{
	(void)state;
	PGXP_CPU_ADDU_Identity(instr, value, value);
}

static bool cp2_ops[0x40] = {0,1,0,0,0,0,1,0,0,0,0,0,1,0,0,0,
                             1,1,1,1,1,0,1,0,0,0,0,1,1,0,1,0,
                             1,0,0,0,0,0,0,0,1,1,1,0,0,1,1,0,
                             1,0,0,0,0,0,0,0,0,0,0,0,0,1,1,1};

static void reset_target_cycle_count(struct lightrec_state *state, int32_t timestamp)
{
	if (timestamp >= next_event_ts)
		lightrec_set_exit_flags(state, LIGHTREC_EXIT_CHECK_INTERRUPT);
}

static void pgxp_nonhw_write_byte(struct lightrec_state *state,
		uint32_t opcode, void *host,	uint32_t mem, uint32_t val)
{
	*(uint8_t *)host = val;
	PGXP_CPU_SB(opcode, val, mem);

	/* Same skip condition as lightrec_default_sb(): in DMA-only
	 * invalidation mode, stores that patch cached code must still
	 * invalidate. */
	if (!psx_dynarec_invalidate || lightrec_store_hits_code(state, mem))
		lightrec_invalidate(state, mem, 1);
}

static void pgxp_nonhw_write_half(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem, uint32_t val)
{
	*(uint16_t *)host = HTOLE16(val);
	PGXP_CPU_SH(opcode, val, mem);

	if (!psx_dynarec_invalidate || lightrec_store_hits_code(state, mem))
		lightrec_invalidate(state, mem, 2);
}

static void pgxp_nonhw_write_word(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem, uint32_t val)
{
	*(uint32_t *)host = HTOLE32(val);

	switch (opcode >> 26){
		case 0x2A:
			PGXP_CPU_SWL(opcode, val, mem + (opcode & 0x3));
			break;
		case 0x2B:
			PGXP_CPU_SW(opcode, val, mem);
			break;
		case 0x2E:
			PGXP_CPU_SWR(opcode, val, mem + (opcode & 0x3));
			break;
		case 0x3A:
			PGXP_GTE_SWC2(opcode, val, mem);
			break;
		default:
			break;
	}

	if (!psx_dynarec_invalidate || lightrec_store_hits_code(state, mem))
		lightrec_invalidate(state, mem, 4);
}

static void pgxp_nonhw_write_word_unsigned(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem, uint32_t val)
{
	*(uint32_t *)host = HTOLE32(val);

	PGXP_CPU_SW(opcode, val, mem);

	/* Unaligned store: may span two words. Match
	 * lightrec_default_swu(): check both words and invalidate the
	 * full 8-byte window. */
	if (!psx_dynarec_invalidate ||
	    lightrec_store_hits_code(state, mem) ||
	    lightrec_store_hits_code(state, mem + 4))
		lightrec_invalidate(state, mem & ~0x3, 8);
}

static uint8_t pgxp_nonhw_read_byte(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem)
{
	uint8_t val = *(uint8_t *)host;

	if((opcode >> 26) == OP_LB)
		PGXP_CPU_LB(opcode, val, mem);
	else
		PGXP_CPU_LBU(opcode, val, mem);

	return val;
}

static uint16_t pgxp_nonhw_read_half(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem)
{
	uint16_t val = LE16TOH(*(uint16_t *)host);

	if((opcode >> 26) == OP_LH)
		PGXP_CPU_LH(opcode, val, mem);
	else
		PGXP_CPU_LHU(opcode, val, mem);

	return val;
}

static uint32_t pgxp_nonhw_read_word(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem)
{
	uint32_t val = LE32TOH(*(uint32_t *)host);

	switch (opcode >> 26){
		case OP_LWL:
			//TODO: OR with masked register
			PGXP_CPU_LWL(opcode, val << (24-(opcode & 0x3)*8), mem + (opcode & 0x3));
			break;
		case OP_LW:
			PGXP_CPU_LW(opcode, val, mem);
			break;
		case OP_LWR:
			//TODO: OR with masked register
			PGXP_CPU_LWR(opcode, val >> ((opcode & 0x3)*8), mem + (opcode & 0x3));
			break;
		case OP_LWC2:
			PGXP_GTE_LWC2(opcode, val, mem);
			break;
		default:
			break;
	}

	return val;
}

static uint32_t pgxp_nonhw_read_word_unsigned(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem)
{
	uint32_t val = LE32TOH(*(uint32_t *)host);

	PGXP_CPU_LW(opcode, val, mem);

	return val;
}

static struct lightrec_mem_map_ops pgxp_nonhw_regs_ops = {
	.sb = pgxp_nonhw_write_byte,
	.sh = pgxp_nonhw_write_half,
	.sw = pgxp_nonhw_write_word,
	.lb = pgxp_nonhw_read_byte,
	.lh = pgxp_nonhw_read_half,
	.lw = pgxp_nonhw_read_word,
	.lwu = pgxp_nonhw_read_word_unsigned,
	.swu = pgxp_nonhw_write_word_unsigned,
};

/* The console's own: the time is the dynarec's count */
#define LR_NAME(n) n
#define LR_FREE 0
#define LR_NOW(state) ((int32_t)lightrec_current_cycle_count(state))
#define LR_SET(ts) lightrec_reset_cycle_count(lightrec_state, (ts))
#include "cpu_lightrec.h"
#undef LR_NAME
#undef LR_FREE
#undef LR_NOW
#undef LR_SET

/* The time a device access is made at: free code's is the time it is run
 * at, and what the access adds to it is not kept */
static INLINE int32_t lr_now(struct lightrec_state *state)
{
   uint32_t c;
   if (MDFN_LIKELY(!cpu_free_watch))
      return (int32_t)lightrec_current_cycle_count(state);
   if (cpu_free_section)
      return cpu_free_section_ts;
   if (lightrec_in_free_block(state, &c))
      return (int32_t)c;
   return (int32_t)lightrec_current_cycle_count(state);
}

static INLINE void lr_set(int32_t timestamp)
{
   if (MDFN_LIKELY(!cpu_free_watch)
         || (!cpu_free_section && !lightrec_in_free_block(lightrec_state, NULL)))
      lightrec_reset_cycle_count(lightrec_state, timestamp);
}

/* And with free code, for a disc that has patches (CPU_SetKeepRAM) */
#define LR_NAME(n) n##_free
#define LR_FREE 1
#define LR_NOW(state) lr_now(state)
#define LR_SET(ts) lr_set(ts)
#include "cpu_lightrec.h"
#undef LR_NAME
#undef LR_FREE
#undef LR_NOW
#undef LR_SET

static uint32_t cache_ctrl_read_word(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem)
{
	if (PGXP_GetModes() & PGXP_MODE_MEMORY)
		PGXP_CPU_LW(opcode, BIU, mem);

	return BIU;
}

static void cache_ctrl_write_word(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem, uint32_t val)
{
	BIU = val;

	if (PGXP_GetModes() & PGXP_MODE_MEMORY)
		PGXP_CPU_SW(opcode, BIU, mem);
}

static struct lightrec_mem_map_ops cache_ctrl_ops = {
	.sb = NULL,
	.sh = NULL,
	.sw = cache_ctrl_write_word,
	.lb = NULL,
	.lh = NULL,
	.lw = cache_ctrl_read_word,
};

static struct lightrec_mem_map lightrec_map[] = {
	[PSX_MAP_KERNEL_USER_RAM] = {
		/* Kernel and user memory */
		.pc = 0x00000000,
		.length = 0x200000,
	},
	[PSX_MAP_BIOS] = {
		/* BIOS */
		.pc = 0x1fc00000,
		.length = 0x80000,
	},
	[PSX_MAP_SCRATCH_PAD] = {
		/* Scratch pad */
		.pc = 0x1f800000,
		.length = 0x400,
	},
	[PSX_MAP_PARALLEL_PORT] = {
		/* Parallel port */
		.pc = 0x1f000000,
		.length = 0x800000,
	},
	[PSX_MAP_HW_REGISTERS] = {
		/* Hardware registers */
		.pc = 0x1f801000,
		.length = 0x2000,
	},
	[PSX_MAP_CACHE_CONTROL] = {
		/* Cache control */
		.pc = 0x5ffe0130,
		.length = 4,
		.address = NULL,
		.ops = &cache_ctrl_ops,
	},

	/* Mirrors of the kernel/user memory */
	[PSX_MAP_MIRROR1] = {
		.pc = 0x00200000,
		.length = 0x200000,
		.address = NULL,
		.ops = NULL,
		.mirror_of = &lightrec_map[PSX_MAP_KERNEL_USER_RAM],
	},
	[PSX_MAP_MIRROR2] = {
		.pc = 0x00400000,
		.length = 0x200000,
		.address = NULL,
		.ops = NULL,
		.mirror_of = &lightrec_map[PSX_MAP_KERNEL_USER_RAM],
	},
	[PSX_MAP_MIRROR3] = {
		.pc = 0x00600000,
		.length = 0x200000,
		.address = NULL,
		.ops = NULL,
		.mirror_of = &lightrec_map[PSX_MAP_KERNEL_USER_RAM],
	},
	/* Mirror of the parallel port. Only used by the PS2/PS3 BIOS */
	[PSX_MAP_PPORT_MIRROR] = {
		.pc = 0x1fa00000,
		.length = 0x10000,
		.address = NULL,
		.ops = NULL,
		.mirror_of = &lightrec_map[PSX_MAP_PARALLEL_PORT],
	},
	[PSX_MAP_CODE_BUFFER] = {
	},
	/* Patch memory: no length (not mapped) until CPU_SetPatchMemory() */
	[PSX_MAP_PATCH] = {
		.pc = 0x00800000,
		.length = 0,
		.address = NULL,
		.ops = NULL,
	},

};

static void enable_ram(struct lightrec_state *state, _Bool enable)
{
	if (enable) {
		memcpy(MainRAM->data8, cache_buf, sizeof(cache_buf));
	} else {
		memcpy(cache_buf, MainRAM->data8, sizeof(cache_buf));
	}
}

static struct lightrec_ops ops = {
	.cop2_op = cop2_op,
	.enable_ram = enable_ram,
};

static struct lightrec_ops pgxp_ops = {
	.cop2_notify = pgxp_cop2_notify,
	.cop2_op = cop2_op,
	.enable_ram = enable_ram,
};

static int lightrec_plugin_init(PS_CPU *self)
{
   struct lightrec_ops *cop_ops;
   uint8_t *psxM = (uint8_t *) MainRAM->data8;
   uint8_t *psxR = (uint8_t *) BIOSROM->data8;
   uint8_t *psxH = (uint8_t *) ScratchRAM->data8;
   uint8_t *psxP = (uint8_t *) PSX_LoadExpansion1();

   (void)self;

   if (lightrec_state)
   {
      GTE_SwitchRegisters(false,lightrec_regs->cp2d);
      CPU_SwitchCP0(NULL);
      lightrec_destroy(lightrec_state);
   }
   else
   {
      log_cb(RETRO_LOG_INFO, "Lightrec map addresses: M=0x%lx, P=0x%lx, R=0x%lx, H=0x%lx\n",
            (uintptr_t) psxM,
            (uintptr_t) psxP,
            (uintptr_t) psxR,
            (uintptr_t) psxH);

      if(lightrec_codebuffer)
      {
         log_cb(RETRO_LOG_INFO, "Lightrec codebuffer address: 0x%lx, size: %uMB (0x%08x)\n",
                lightrec_codebuffer, LIGHTREC_CODEBUFFER_SIZE/(1024*1024),
                LIGHTREC_CODEBUFFER_SIZE);
      }
   }

   lightrec_map[PSX_MAP_KERNEL_USER_RAM].address = psxM;

   if (psx_mmap == 4)
   {
      lightrec_map[PSX_MAP_MIRROR1].address = psxM + 0x200000;
      lightrec_map[PSX_MAP_MIRROR2].address = psxM + 0x400000;
      lightrec_map[PSX_MAP_MIRROR3].address = psxM + 0x600000;
   }

   lightrec_map[PSX_MAP_BIOS].address          = psxR;
   lightrec_map[PSX_MAP_SCRATCH_PAD].address   = psxH;
   lightrec_map[PSX_MAP_PARALLEL_PORT].address = psxP;

   if(lightrec_codebuffer)
   {
      lightrec_map[PSX_MAP_CODE_BUFFER].address = lightrec_codebuffer;
      lightrec_map[PSX_MAP_CODE_BUFFER].length = LIGHTREC_CODEBUFFER_SIZE;
   }

   if (PGXP_GetModes() & (PGXP_MODE_MEMORY | PGXP_MODE_GTE))
   {
      lightrec_map[PSX_MAP_HW_REGISTERS].ops    = cpu_free_capable
         ? &pgxp_hw_regs_ops_free : &pgxp_hw_regs_ops;
      lightrec_map[PSX_MAP_KERNEL_USER_RAM].ops = &pgxp_nonhw_regs_ops;
      lightrec_map[PSX_MAP_BIOS].ops            = &pgxp_nonhw_regs_ops;
      lightrec_map[PSX_MAP_SCRATCH_PAD].ops     = &pgxp_nonhw_regs_ops;

      /* Drive PGXP CPU-mode tracking from recompiled code only when CPU
       * mode is actually selected.  pgxp_ops is static and reused across
       * re-inits, so clear the hook when CPU mode is off to keep the fast
       * path after a mode change. */
      pgxp_ops.pgxp_cpu = (PGXP_GetModes() & PGXP_MODE_CPU)
                          ? pgxp_cpu_track : NULL;
      pgxp_ops.pgxp_addu_identity =
            (PGXP_GetModes() & PGXP_MODE_MEMORY) &&
            !(PGXP_GetModes() & PGXP_MODE_CPU)
            ? pgxp_addu_identity_track : NULL;

      cop_ops = &pgxp_ops;
   }
   else
   {
      lightrec_map[PSX_MAP_HW_REGISTERS].ops    = cpu_free_capable
         ? &hw_regs_ops_free : &hw_regs_ops;
      lightrec_map[PSX_MAP_KERNEL_USER_RAM].ops = NULL;
      lightrec_map[PSX_MAP_BIOS].ops            = NULL;
      lightrec_map[PSX_MAP_SCRATCH_PAD].ops     = NULL;

      cop_ops = &ops;
   }

   /* with a disc that has patches, the handlers that know free code */
   cop_ops->cop2_op = cpu_free_capable ? cop2_op_free : cop2_op;

   /* patch memory's entry, the last, only while it is mapped: without it
    * lightrec is as it was */
   lightrec_state = lightrec_init(name, lightrec_map,
         lightrec_map[PSX_MAP_PATCH].length ? ARRAY_SIZE(lightrec_map)
         : PSX_MAP_PATCH, cop_ops);

   lightrec_regs = lightrec_get_registers(lightrec_state);

   lightrec_set_unsafe_opt_flags(lightrec_state,
         (psx_dynarec_invalidate ? LIGHTREC_OPT_INV_DMA_ONLY : 0) |
         (psx_dynarec_spgp_opt ? LIGHTREC_OPT_SP_GP_HIT_RAM : 0));

   /* At 2 cycles per instruction the emulated CPU appears half-speed
    * compared to the interpreter (and to real hardware, for cached
    * code) to games that pace themselves against it - e.g. Parasite
    * Eve 2's CD streaming, which then times out and hangs on the
    * publisher screen and needs the option set to 1.
    *
    * The accurate setting charges one cycle per instruction plus a
    * one-cycle penalty on loads and stores, approximating the real
    * machine's memory access cost instead of undercounting it. */
   lightrec_set_cycles_per_opcode(lightrec_state, psx_dynarec_op_cycles);
   lightrec_set_mem_cycle_penalty(lightrec_state,
                                  (psx_dynarec_op_cycles == 1) ? 1 : 0);

   GTE_SwitchRegisters(true,lightrec_regs->cp2d);
   CPU_SwitchCP0(lightrec_regs->cp0);

   /* the free ranges as the interpreter has them */
   lightrec_set_free_ranges(lightrec_state, cpu_free_lo, cpu_free_len,
         cpu_free_n);

   return 0;
}


void CPU_LightrecClear_method(PS_CPU *self, uint32_t addr, uint32_t size)
{
   (void)self;
   if (lightrec_state)  /* size * 4: uses DMA units */
      lightrec_invalidate(lightrec_state, addr, size * 4);
}

static void lightrec_plugin_shutdown(void)
{
   /* The GTE runs on lightrec's register bank: take it back first */
   GTE_SwitchRegisters(false, lightrec_regs->cp2d);
   CPU_SwitchCP0(NULL);
   lightrec_destroy(lightrec_state);
   lightrec_state = NULL;
   lightrec_regs  = NULL;
}

#endif

/* The timestamp at which the running CPU core last compared its cycle
 * budget against the next event: the interpreter checks before every
 * instruction, lightrec at block entries and loop back-edges. Up to this
 * point every event the regular cadence would have fired has been
 * processed; past it, a device skipping its events must not catch up. */
int32_t CPU_LastEventCheckTS(void)
{
#ifdef HAVE_LIGHTREC
   if (psx_dynarec != DYNAREC_DISABLED && lightrec_state)
      return (int32_t)lightrec_last_check_cycle_count(lightrec_state);
#endif
   return cpu_last_check_ts;
}

/* Patch memory (libretro.c): mem, or NULL to unmap it. Fetches go through
 * the fast map at 0x00800000 and its KSEG0/KSEG1 mirrors, the dynarec's
 * through its map entry; code compiled from what was there is dropped */
void CPU_SetPatchMemory(PS_CPU *self, void *mem, uint32_t size)
{
   static const uint32_t seg[3] = { 0x00000000, 0x80000000, 0xA0000000 };
   unsigned i;
   uint32_t a;

   for (i = 0; i < 3; i++)
      for (a = 0; a < size; a += CPU_FAST_MAP_PSIZE)
      {
         if (mem)
            CPU_SetFastMap(self, (uint8_t *)mem + a,
                  seg[i] + 0x00800000 + a, CPU_FAST_MAP_PSIZE);
         else
            CPU_SetFastMap(self, DummyPage, seg[i] + 0x00800000 + a,
                  CPU_FAST_MAP_PSIZE);
      }
   for (i = 0; i < 1024; i++)
      if ((ICache[i].TV & 0x1FF00000) == 0x00800000)
         ICache[i].TV |= 0x2;
#ifdef HAVE_LIGHTREC
   lightrec_map[PSX_MAP_PATCH].address = mem;
   lightrec_map[PSX_MAP_PATCH].length  = mem ? size : 0;
   /* lightrec has patch memory's entry, code slots and checks only in a
    * state made while it is mapped: a new one (as an option change
    * makes), else the next run's makes it */
   if (lightrec_state)
      lightrec_plugin_init(self);
#endif
}
