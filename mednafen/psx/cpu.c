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
#include "frontio.h"
#include "../../patch_manager/patch_manager.h"

#include "../state_helpers.h"
#include "../math_ops.h"
#include "../mednafen.h"
#include "../../osd_message.h"
#include "../../switch_code.h"

/* PGXP */
#include "../pgxp/pgxp_cpu.h"
#include "../pgxp/pgxp_plain.h"
#include "../pgxp/pgxp_gte.h"
#include "../pgxp/pgxp_main.h"
#include "../../pgxp/pgxp_mem.h"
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
/* lightrec's count of cycles, lent */
static const uint32_t *lightrec_cycles;
/* and whether it runs a free block */
static const uint8_t *lightrec_free;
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
#ifdef HAVE_LIGHTREC
/* Event catch-up follows the engine actually executing during a handoff. */
static bool cpu_interpreter_active = true;
#endif
/* Timestamp at the interpreter's last event check (see CPU_LastEventCheckTS). */
static int32_t           cpu_last_check_ts;
/* A listed polling loop is being watched (see CPU_PollStep) */
static bool              cpu_poll_armed;
/* The slice ends where an event already run was due (see CPU_PollStep) */
static bool              cpu_poll_fake;
static CPU_CP0           cpu_CP0;
#ifdef HAVE_LIGHTREC
/* The COP0 file in use: Beetle's, or lightrec's while lightrec runs the
 * CPU, lent as the GTE lends its bank, so neither side copies it. */
static CPU_CP0          *cpu_CP0p = &cpu_CP0;
#else
#define cpu_CP0p        (&cpu_CP0)
#endif

/* ---- Polling loops (Patch Manager, "Code Optimizations") ---------------
 *
 * A loop of the game's that only waits - reads a word until an interrupt
 * changes it, counting its turns down to a give-up - is not run turn by
 * turn: its turns are passed at once, and the console is left exactly as
 * running them would have left it.
 *
 * Nothing is taken on trust about a listed loop but where it lies. While
 * the processor is in one, every instruction comes through the
 * interpreter's slow path (IPCache forced, as for a halt), where the
 * loop is watched from head to head:
 *  - turn 1 finds the words it loads and stores;
 *  - turns 2 and 3 are recorded (each instruction, the values it reads,
 *    the time it starts at) and compared. They must take the same path
 *    in the same time, leave the interpreter's own timing state as it
 *    was, and change registers and the words they store by the same
 *    amount each; any other word they load must not change; every
 *    instruction that reads a changing value must be one that carries
 *    the change along (addiu, addu, subu, lw, sw) or a compare or branch,
 *    for which the turn it would go the other way is worked out; and
 *    every instruction must come from the instruction cache.
 * From then a turn's outcome is known from the state at its head, so at
 * each head with that state as foretold the turns before any compare
 * changes are passed: time, the registers and the stored words go on by
 * so many turns' worth. An event on the way is run for the time at which
 * the turn it falls in would have stopped for it; where it changed
 * nothing the loop can see the passing goes on, and where it did that
 * turn is run as ever from its head and stops where it would have
 * (CPU_PollStep). The turn that sees what was waited for and the give-up
 * turn run as ever. A loop that reads a device's register is left to
 * run: what it reads can change at any event, so its turns could only be
 * passed up to the next one, and the watching costs more than that
 * saves.
 *
 * None of this is state: it is dropped at the end of each run and found
 * again. Lightrec checks the library VSync loop separately. */

#define POLL_TRACE_MAX 96
#define POLL_MEM_MAX   12
#define POLL_FOREVER   0x7FFFFFFF

enum
{
   POLL_REJECT = 0,
   POLL_PURE,     /* result depends on its inputs any way: none may change */
   POLL_LIN,      /* carries a change along */
   POLL_LOAD,     /* part of a word */
   POLL_LW,
   POLL_SW,
   POLL_BEQ,      /* and BNE */
   POLL_LTZ,      /* BLTZ, BGEZ: against 0 */
   POLL_LEZ,      /* BLEZ, BGTZ: against 1 */
   POLL_SLT,
   POLL_SLTU,
   POLL_SLTI,
   POLL_SLTIU
};

#define POLL_RS 1
#define POLL_RT 2

typedef struct
{
   uint32_t pc;
   uint32_t instr;
   uint32_t next_pc;
   uint32_t a;          /* GPR[rs], GPR[rt] where read */
   uint32_t b;
   uint32_t address;    /* of a load or store */
   int32_t  ts;         /* from the head */
   int32_t  chk;        /* the event check before its fetch, from the head */
   uint8_t  kind;
   uint8_t  uses;
   uint8_t  fudge;      /* a load's, as ReadMemory times it */
   uint8_t  timed;      /* a load that takes time */
} poll_ins_t;

typedef struct
{
   uint32_t gpr[34];    /* with LO and HI */
   uint32_t ldvalue;
   uint32_t mem[POLL_MEM_MAX];
   /* what must be the same at every head */
   uint32_t new_pc;
   uint32_t ldwhich;
   uint32_t ldabsorb;
   uint32_t sr;
   uint32_t cause;
   uint32_t steal;      /* what DMA adds to a read of RAM */
   uint8_t  readabsorb[35];
   uint8_t  readabsorbwhich;
   uint8_t  readfudge;
   uint8_t  bdbt;
   int32_t  ts;
} poll_head_t;

typedef struct
{
   uint32_t address;    /* physical, of the word */
   uint8_t *host;
   uint8_t  stored;
   uint8_t  partial;    /* part of it is loaded */
} poll_mem_t;

static struct
{
   const patch_manager_loop_t *loops;
   const patch_manager_loop_t *cur;
   unsigned      num;
   uint32_t      first;       /* the stretch of memory the loops lie in */
   uint32_t      span;
   /* The libetc VSync loop Lightrec may batch, found once per list */
   const patch_manager_loop_t *vsync;
   uint32_t      vsync_count; /* the vertical blank counter's address */
   uint32_t      vsync_test;  /* where its test of the counter begins */
   unsigned      phase;       /* 0 none, 1..3 turns watched, 4 known */
   unsigned      n;           /* instructions in the turn so far */
   unsigned      n_ref;
   unsigned      num_mem;
   unsigned      fails;
   unsigned      rest;        /* slices to leave a loop that fails alone */
   uint32_t      idx;         /* turns since ref */
   uint32_t      turns_left;  /* at ref */
   int32_t       period;
   int32_t       turn_ts;     /* the turn's head */
   int32_t       next_chk;    /* the check after the last instruction */
   int32_t       end_chk[2];  /* the check before the next head */
   int32_t       real_next;   /* next_event_ts, while it is faked */
   uint32_t      ldvalue;     /* out of CPU_PollStep */
   poll_mem_t    mem[POLL_MEM_MAX];
   poll_head_t   head[3];
   poll_head_t   ref;
   poll_head_t   delta;       /* gpr, ldvalue, mem */
   poll_ins_t    trace[2][POLL_TRACE_MAX];
   unsigned long turns_passed;
   unsigned long passes;
} cpu_poll;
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
static int32_t CPU_RunReal(PS_CPU *self, int32_t timestamp_in, bool *pipeline_ready);
static int32_t CPU_RunRealFree(PS_CPU *self, int32_t timestamp_in, bool *pipeline_ready);
static int32_t CPU_RunGame(PS_CPU *self, int32_t timestamp_in);
static int32_t CPU_RunFree(PS_CPU *self, int32_t timestamp_in);
bool CPU_RunLeft;

/* Code the program's time does not pass in: see CPU_SetFreeRanges and
 * CPU_FreeSection */
static uint32_t cpu_free_lo[CPU_FREE_RANGES];
static uint32_t cpu_free_len[CPU_FREE_RANGES];
static unsigned cpu_free_n;
/* A free section is open (CPU_FreeSection) */
static bool     cpu_free_section;
/* Sections opened while one was open: closes that only count down */
static uint32_t cpu_free_depth;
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
 * followed (the interpreter sees every one, and the dynarec tells of the
 * first to a page, lightrec_watch_ram: a page is kept as the first write
 * to it comes, and only those are looked at when the section closes); not
 * followed, it holds them all. Armed: followed from the section's first
 * instruction, after which no time passes for a device to write in */
static uint32_t cpu_keep_map[PSX_RAM_WINDOW_SIZE / 0x1000 / 32];
static bool     cpu_keep_track;
static bool     cpu_keep_arm;
static void     cpu_keep_complete(void);
static void     cpu_keep_end(void);
/* A disc that has patches: the run loop that knows free code (cpu.h) */
bool cpu_free_capable;
/* The time a section was opened at: its time, on either CPU core */
static int32_t  cpu_free_section_ts;
/* Free work at presents to come (CPU_Later): its routine, 0 for none;
 * whether this present's is yet to run; and while it does, what the
 * program's own code had */
static uint32_t cpu_later;
static bool     cpu_later_due;
static bool     cpu_later_on;
static bool     cpu_later_over;
static uint32_t cpu_later_pc;
static uint32_t cpu_later_regs[34];
/* and the interpreter's pipeline: where the code goes next, the branch and
 * the load half done */
static uint32_t cpu_later_new_pc;
static uint32_t cpu_later_ldvalue;
static uint8_t  cpu_later_bdbt;
static bool     cpu_later_ld;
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
/* No interrupt is taken at a free range's instruction until time passes
 * in it (CPU_Idle, the bus the DMA's): one that came due as the game's
 * code led into it is taken at the game's instruction after it, where the
 * console without the patch takes it */
static bool     cpu_free_hold;
/* The game's load in flight as free code was entered: its register and its
 * cycles, the pipeline's as it goes on */
static uint32_t cpu_free_ldwhich = 0x22;
static uint32_t cpu_free_ldabsorb;
/* The game's own word where a patch's word is (CPU_SetGameWord) */
static uint32_t (*cpu_game_word)(uint32_t address, uint32_t word);

void CPU_SetGameWord(uint32_t (*game_word)(uint32_t address, uint32_t word))
{
   cpu_game_word = game_word;
}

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
#ifdef HAVE_LIGHTREC
   cpu_interpreter_active = true;
#endif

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

   if (Halted || cpu_Idle || cpu_poll_armed || cpu_later_over)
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

void CPU_Later(uint32_t v)
{
   if (!cpu_later_on)
   {
      if (CPU_InFree())
         cpu_later = v & ~3u;
      return;
   }
   if (!v)
      cpu_later = 0;
   cpu_later_over = true;
#ifdef HAVE_LIGHTREC
   if (lightrec_state && psx_dynarec != DYNAREC_DISABLED)
      lightrec_set_exit_flags(lightrec_state, LIGHTREC_EXIT_CHECK_INTERRUPT);
#endif
   CPU_RecalcIPCache();
}

void CPU_LaterPresent(void)
{
   cpu_later_due = cpu_later != 0;
}

static void cpu_later_drop(void)
{
   cpu_later      = 0;
   cpu_later_due  = false;
   cpu_later_on   = false;
   cpu_later_over = false;
   cpu_later_ld   = false;
}

void CPU_SetKeepRAM(uint8_t *ram)
{
   if (!ram)
   {
      /* a section may be open as the game is closed: it keeps nothing */
      cpu_keep_end();
      cpu_keep_arm = false;
      cpu_keep     = false;
   }
   cpu_keep_ram = ram;
   if (!ram)
      CPU_SetFreeCapable(false);
}

bool CPU_FreeBusy(void)
{
   return cpu_free_on || cpu_free_section || cpu_keep;
}

void CPU_SetFreeCapable(bool capable)
{
   if (capable == cpu_free_capable)
      return;
   /* everything that looks at free code is chosen here: without a patch
    * in the console's own paths run, with no test */
   cpu_free_capable = capable;
   if (!capable)
      cpu_later_drop();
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
   const uint32_t page = (address & PSX_RAMMask()) >> 12;
   if (!(cpu_keep_map[page >> 5] & (1u << (page & 31))))
   {
      cpu_keep_map[page >> 5] |= 1u << (page & 31);
      memcpy(cpu_keep_ram + (page << 12), MainRAM->data8 + (page << 12),
            0x1000);
#ifdef HAVE_LIGHTREC
      if (lightrec_state)
         lightrec_unwatch_ram(lightrec_state, page << 12);
#endif
   }
}

/* The section's writes are not followed any more */
static void cpu_keep_end(void)
{
   cpu_keep_track = false;
#ifdef HAVE_LIGHTREC
   if (lightrec_state)
      lightrec_unwatch_ram_all(lightrec_state);
#endif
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

void CPU_ReplaceKeptRAM(uint32_t address, uint32_t match,
      uint32_t replacement, unsigned length, bool replace_live)
{
   uint8_t *saved[4];
   unsigned i;
   bool has_saved = false;
   bool matches = true;

   if (!cpu_keep || !cpu_keep_ram || cpu_keep_arm || length > sizeof(saved) / sizeof(saved[0]))
      return;

   for (i = 0; i < length; i++)
   {
      uint32_t a = address + i;
      uint32_t offset = a & PSX_RAMMask();
      uint32_t page = offset >> 12;
      uint8_t value;

      saved[i] = NULL;
      if (a < PSX_RAM_WINDOW_SIZE &&
          (!cpu_keep_track || (cpu_keep_map[page >> 5] & (1u << (page & 31)))))
      {
         saved[i] = cpu_keep_ram + offset;
         has_saved = true;
      }
      value = saved[i] ? *saved[i] : PSX_MemPeek8(a);
      if (value != (uint8_t)(match >> (8 * i)))
         matches = false;
   }

   if (!has_saved || (!matches && !replace_live))
      return;
   for (i = 0; i < length; i++)
   {
      uint32_t a = address + i;
      if (a < PSX_RAM_WINDOW_SIZE)
      {
         /* An untouched page also contributes to this value. Keep its
          * old bytes before an external write can split the kept value. */
         if (!saved[i])
            cpu_keep_page(a);
         if (matches)
            cpu_keep_ram[a & PSX_RAMMask()] = (uint8_t)(replacement >> (8 * i));
      }
   }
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
   for (page = 0; page < (MainRAM->size >> 12); page++)
      if (!(cpu_keep_map[page >> 5] & (1u << (page & 31))))
         memcpy(cpu_keep_ram + (page << 12), MainRAM->data8 + (page << 12),
               0x1000);
   cpu_keep_end();
}

static void cpu_refresh_cached_word(uint32_t address, const uint8_t *data)
{
   __ICache *ic = &ICache[(address & 0xFFC) >> 2];
   uint32_t pa = address & 0x1FFFFFFC;
   uint32_t cached_pa = ic->TV & 0x1FFFFFFC;
   bool same_word = pa == cached_pa;

   if (!same_word && pa < PSX_RAM_WINDOW_SIZE &&
       cached_pa < PSX_RAM_WINDOW_SIZE)
      same_word = ((pa ^ cached_pa) & PSX_RAMMask()) == 0;

   /* Preserve the tag and timing of the other words in the cache line. */
   if (same_word && !(ic->TV & 0x2))
      ic->Data = (uint32_t)data[0] | ((uint32_t)data[1] << 8)
         | ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

/* Whether the 64 bytes at a and b differ */
static INLINE bool cpu_ram_differs(const uint8_t *a, const uint8_t *b)
{
   uint64_t x, y, d = 0;
   unsigned i;
   for (i = 0; i < 64; i += 8)
   {
      memcpy(&x, a + i, sizeof(x));
      memcpy(&y, b + i, sizeof(y));
      d |= x ^ y;
   }
   return d != 0;
}

/* The instructions the cache holds of the words about to be put back: each
 * that differs is the one kept, its tag and the rest of its line as they
 * are */
static void cpu_put_back_cache(void)
{
   const bool all = !cpu_keep_track;
   unsigned i;
   for (i = 0; i < 1024; i++)
   {
      const uint32_t tv = ICache[i].TV;
      const uint32_t pa = tv & 0x1FFFFFFC;
      uint32_t a, live, kept;
      if ((tv & 0x2) || pa >= PSX_RAM_WINDOW_SIZE)
         continue;
      a = pa & PSX_RAMMask();
      if (!all && !(cpu_keep_map[a >> 17] & (1u << ((a >> 12) & 31))))
         continue;
      memcpy(&live, MainRAM->data8 + a, sizeof(live));
      memcpy(&kept, cpu_keep_ram + a, sizeof(kept));
      if (live != kept)
      {
         const uint8_t *p = cpu_keep_ram + a;
         ICache[i].Data = (uint32_t)p[0] | ((uint32_t)p[1] << 8)
            | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
      }
   }
}

/* The page at a put back, a run of 64 byte blocks that differ at a time:
 * from its first word that does to its last is code to compile again */
static void cpu_put_back_page(uint32_t a)
{
   uint8_t *live       = MainRAM->data8 + a;
   const uint8_t *kept = cpu_keep_ram + a;
   uint32_t lo, hi = 0;
   for (;;)
   {
      for (lo = hi; lo < 0x1000; lo += 64)
         if (cpu_ram_differs(live + lo, kept + lo))
            break;
      if (lo == 0x1000)
         return;
      for (hi = lo + 64; hi < 0x1000; hi += 64)
         if (!cpu_ram_differs(live + hi, kept + hi))
            break;
#ifdef HAVE_LIGHTREC
      if (lightrec_state)
      {
         uint32_t first = lo, last = hi - 4;
         while (!memcmp(live + first, kept + first, 4))
            first += 4;
         while (!memcmp(live + last, kept + last, 4))
            last -= 4;
         memcpy(live + lo, kept + lo, hi - lo);
         lightrec_invalidate(lightrec_state, 0x80000000u | (a + first),
               last + 4 - first);
         continue;
      }
#endif
      memcpy(live + lo, kept + lo, hi - lo);
   }
}

/* The pages kept are again as they were at the section's opening */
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
   cpu_put_back_cache();
   for (page = 0; page < (MainRAM->size >> 12); page++)
   {
      if (!all && !(page & 31) && !cpu_keep_map[page >> 5])
      {
         page += 31;
         continue;
      }
      if (all || (cpu_keep_map[page >> 5] & (1u << (page & 31))))
         cpu_put_back_page(page << 12);
   }
   /* (left open, the pages kept stay kept: they are as at the opening) */
   if (close)
      cpu_keep_end();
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
   /* a section opened inside one (a patch's code reached from the game's
    * routines another patch's section calls) is part of it: the close
    * that matches it ends nothing */
   if (on && cpu_free_section)
   {
      cpu_free_depth++;
      return;
   }
   if (!on && cpu_free_depth)
   {
      cpu_free_depth--;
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
         cpu_keep_end();
         cpu_keep_arm   = false;
#ifdef HAVE_LIGHTREC
         if (lightrec_state && psx_dynarec != DYNAREC_DISABLED)
         {
            /* recompiled code tells of a page's first store; where it
             * cannot, all of it is kept now */
            if (lightrec_watch_ram(lightrec_state, cpu_keep_page))
               cpu_keep_begin();
            else
               memcpy(cpu_keep_ram, MainRAM->data8, MainRAM->size);
         }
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
      uint32_t a = address + 4 * i;
      const uint8_t *p = (const uint8_t *)(FastMap[a >> FAST_MAP_SHIFT] + a);
      cpu_refresh_cached_word(a, p);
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
   cpu_last_check_ts = 0;
#ifdef HAVE_LIGHTREC
   cpu_interpreter_active = true;
#endif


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
   cpu_free_depth   = 0;
   cpu_free_hold    = false;
   cpu_free_ldwhich  = 0x22;
   cpu_free_ldabsorb = 0;
   cpu_keep         = false;
   cpu_keep_end();
   cpu_keep_arm     = false;
   cpu_later_drop();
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
   prev_invalidate  = psx_dynarec_invalidate;
   prev_spgp_opt = psx_dynarec_spgp_opt;
   pgxpMode         = PGXP_GetModes();
   if (psx_dynarec != DYNAREC_DISABLED)
      lightrec_plugin_init(self);
   prev_dynarec = psx_dynarec;
#endif
}

/* What a state has of cpu_keep_ram: the pages that are not as RAM has them
 * now, a bit each and then the pages. A patch's sections write to some 60 at
 * the most; room is kept for KEEP_PAGES, as a frontend's buffers have all the
 * room there is in every state. Of more, a state has all of the RAM, if the
 * buffer has room. */
#define KEEP_PAGES 256

static int cpu_keep_state(StateMem *sm, const unsigned load,
      const bool data_only)
{
   static uint32_t map[PSX_RAM_WINDOW_SIZE / 0x1000 / 32];
   static SFORMAT  page_data[KEEP_PAGES + 1];
   static char     page_name[KEEP_PAGES][4];
   static const char digits[] = "0123456789abcdef";
   const uint32_t pages = (uint32_t)(MainRAM->size >> 12);
   SFORMAT KeepMap[] =
   {
      SFARRAY32N(map, sizeof(map) / sizeof(map[0]), "map"),
      SFEND
   };
   SFORMAT KeepRAM[] =
   {
      SFARRAY(cpu_keep_ram, MainRAM->size),
      SFEND
   };
   uint32_t page, n = 0;
   int ret = 1;

   if (load)
   {
      if (!MDFNSS_HasSection(sm, "CPUKEEPM"))
         return MDFNSS_StateActionOptional(sm, load, data_only, KeepRAM,
               "CPUKEEPR");
      memcpy(cpu_keep_ram, MainRAM->data8, MainRAM->size);
   }
   else
   {
      memset(map, 0, sizeof(map));
      for (page = 0; page < pages && !sm->sizing; page++)
         if (memcmp(cpu_keep_ram + (page << 12), MainRAM->data8
                  + (page << 12), 0x1000))
         {
            map[page >> 5] |= 1u << (page & 31);
            n++;
         }
      if (n > KEEP_PAGES)
         return MDFNSS_StateAction(sm, load, data_only, KeepRAM,
               "CPUKEEPR");
   }
   ret &= MDFNSS_StateAction(sm, load, data_only, KeepMap, "CPUKEEPM");

   for (page = 0, n = 0; page < pages && n < KEEP_PAGES; page++)
      if (sm->sizing || (map[page >> 5] & (1u << (page & 31))))
      {
         page_name[n][0]    = digits[page >> 8];
         page_name[n][1]    = digits[(page >> 4) & 15];
         page_name[n][2]    = digits[page & 15];
         page_name[n][3]    = 0;
         page_data[n].v     = cpu_keep_ram + (page << 12);
         page_data[n].size  = 0x1000;
         page_data[n].flags = 0;
         page_data[n].name  = page_name[n];
         n++;
      }
   memset(&page_data[n], 0, sizeof(page_data[n]));
   if (n)
      ret &= MDFNSS_StateAction(sm, load, data_only, page_data, "CPUKEEPP");
   return ret;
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
      SFVAR(cpu_free_depth),
      SFARRAY(cpu_free_absorb, sizeof(cpu_free_absorb)),
      SFVAR(cpu_free_absorb_which),
      SFVAR(cpu_free_fudge),
      SFVAR(cpu_free_gte),
      SFVAR(cpu_free_muldiv),
      SFVAR(cpu_keep),
      SFARRAY32(cpu_keep_gte, 65),
      SFARRAY(cpu_keep_scratch, sizeof(cpu_keep_scratch)),
      SFVAR(cpu_free_hold),
      SFVAR(cpu_free_ldwhich),
      SFVAR(cpu_free_ldabsorb),
      SFEND
   };
   SFORMAT LaterRegs[] =
   {
      SFVAR(cpu_later),
      SFEND
   };
   /* (a patch may yet be switched on) */
   if (!cpu_free_capable && !sm->sizing)
      return 1;
   if (load)
   {
      cpu_free_on      = false;
      cpu_free_section = false;
      cpu_free_depth   = 0;
      cpu_free_hold    = false;
      cpu_free_ldwhich  = 0x22;
      cpu_free_ldabsorb = 0;
      cpu_keep         = false;
      cpu_keep_end();
      cpu_keep_arm     = false;
      ret &= MDFNSS_StateActionOptional(sm, load, data_only, FreeRegs,
            "CPUFREE");
      if (cpu_keep && cpu_keep_ram)
         ret &= cpu_keep_state(sm, load, data_only);
      else
         cpu_keep = false;
      cpu_later_drop();
      ret &= MDFNSS_StateActionOptional(sm, load, data_only, LaterRegs,
            "CPULATER");
      cpu_free_watch = cpu_free_n || cpu_free_section || cpu_free_on;
      return ret;
   }
   if (cpu_later || sm->sizing)
      ret &= MDFNSS_StateAction(sm, load, data_only, LaterRegs, "CPULATER");
   if (cpu_free_on || cpu_free_section || sm->sizing)
   {
      ret &= MDFNSS_StateAction(sm, load, data_only, FreeRegs, "CPUFREE");
      if (cpu_keep_ram && (cpu_keep || sm->sizing))
      {
         /* all of it, as a state has it */
         if (!sm->sizing)
            cpu_keep_complete();
         ret &= cpu_keep_state(sm, load, data_only);
      }
   }
   return ret;
}

static bool cpu_state_keeps_code;

void CPU_SetStateKeepsCode(bool keeps)
{
   cpu_state_keeps_code = keeps;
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
   const int32_t stop = next_event_ts;
   int ret;

   if (!load)
      next_event_ts = PSX_StateStopTS();
   ret = MDFNSS_StateAction(sm, load, data_only, StateRegs, "CPU");
   if (!load)
      next_event_ts = stop;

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
            else if (cpu_state_keeps_code)
               lightrec_forget_wait(lightrec_state);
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

static INLINE uint32_t PGXP_StoreAddress(uint32_t address)
{
   if(MDFN_LIKELY(!(CP0.SR & 0x10000)))
      return address;
   if((BIU & 0x081) == 0x080)
      return 0x1F800000 | (address & 0x3FF);
   /* Instruction-cache writes do not change a tracked data-memory owner. */
   return UINT32_MAX;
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

   /* A fault in a free section (an address or bus error, a bad
    * instruction, a break): the patch's work can not go on, and with the
    * section open no time would pass in the handler the console runs
    * then, which never returns (the BIOS's fatal error waits for ever).
    * The section closes, what it kept back in place, and the console's
    * time goes on with the exception */
   if (cpu_free_section && code != EXCEPTION_INT && code != EXCEPTION_SYSCALL)
   {
      cpu_later_drop();
      CPU_FreeSection(0, 0);
   }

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

/* libetc VSync: a countdown in the stack frame, then a signed test of
 * the vertical blank counter. The listed words are constant, so their
 * shape is checked once here rather than on every dynarec return. The
 * test is the 20th word in most libraries; one earlier (RR30's) loads
 * printf's string in its jal's delay slot, and the test is the 19th.
 * Returns the test's word, or 0 for no such loop. */
static unsigned poll_vsync_test(const patch_manager_loop_t *loop)
{
   const uint32_t *w = loop->words;
   unsigned k;
   if (loop->num_words < 24 || loop->num_words > 25)
      return 0;
   k = loop->num_words - 6;
   return w[0] == 0x8FA20010u && !w[1] && w[2] == 0x2442FFFFu
      && w[3] == 0xAFA20010u && w[4] == w[0] && !w[5]
      && w[6] == (0x14430000u | (k - 7)) && !w[7]
      && w[k] >> 16 == 0x3C02u && w[k + 1] >> 16 == 0x8C42u
      && !w[k + 2] && w[k + 3] == 0x0044102Au
      && w[k + 4] == (0x14400000u | ((0x10000u - (k + 5)) & 0xFFFFu))
      && !w[k + 5] ? k : 0;
}

void CPU_SetPollLoops(const patch_manager_loop_t *loops, unsigned num)
{
   if (cpu_poll.loops == loops && cpu_poll.num == num)
      return;
   cpu_poll.loops = loops;
   cpu_poll.num   = loops ? num : 0;
   cpu_poll.first = 0;
   cpu_poll.span  = 0;
   cpu_poll.vsync = NULL;
   cpu_poll.vsync_count = 0;
   cpu_poll.vsync_test  = 0;
   {
      uint32_t last = 0;
      unsigned i;

      for (i = 0; i < cpu_poll.num; i++)
      {
         unsigned k = cpu_poll.vsync ? 0 : poll_vsync_test(&loops[i]);
         if (k)
         {
            cpu_poll.vsync       = &loops[i];
            cpu_poll.vsync_test  = loops[i].head + 4 * k;
            cpu_poll.vsync_count = (loops[i].words[k] << 16)
               + (uint32_t)(int32_t)(int16_t)loops[i].words[k + 1];
         }
         if (!i || loops[i].head < cpu_poll.first)
            cpu_poll.first = loops[i].head;
         if (loops[i].head + 4 * loops[i].num_words > last)
            last = loops[i].head + 4 * loops[i].num_words;
      }
      cpu_poll.span = last - cpu_poll.first;
   }
   cpu_poll.phase = 0;
   cpu_poll.rest  = 0;
   cpu_poll.fails = 0;
   if (cpu_poll_armed)
   {
      cpu_poll_armed = false;
      CPU_RecalcIPCache();
   }
   /* (never while a slice runs: cpu_poll_fake is off) */
}

void CPU_PollLoopsPassed(unsigned long *turns, unsigned long *passes)
{
   *turns  = cpu_poll.turns_passed;
   *passes = cpu_poll.passes;
   cpu_poll.turns_passed = 0;
   cpu_poll.passes       = 0;
}

/* None of this is inlined, and what the interpreter calls of it is
 * marked as rarely run: the compiler weighs what to inline into the
 * interpreter by the time it reckons the whole of it takes, and must
 * reckon as it does without any of this */
#if defined(__GNUC__)
#define POLL_COLD __attribute__((cold)) NO_INLINE
#else
#define POLL_COLD NO_INLINE
#endif
#define poll_rd32(p) ((uint32_t)(p)[0] | ((uint32_t)(p)[1] << 8) \
      | ((uint32_t)(p)[2] << 16) | ((uint32_t)(p)[3] << 24))

static void NO_INLINE poll_wr32(uint8_t *p, uint32_t v)
{
   p[0] = (uint8_t)v;
   p[1] = (uint8_t)(v >> 8);
   p[2] = (uint8_t)(v >> 16);
   p[3] = (uint8_t)(v >> 24);
}

static void NO_INLINE poll_disarm(void)
{
   cpu_poll_armed = false;
   cpu_poll.phase = 0;
   CPU_RecalcIPCache();
}

/* A slice of the interpreter ended where an event already run was due:
 * on from it */
static void POLL_COLD CPU_PollSliceEnd(void)
{
   cpu_poll_fake = false;
   next_event_ts = cpu_poll.real_next;
}

/* The interpreter's run ends: IPCache is part of a savestate */
static void POLL_COLD CPU_PollRunEnd(void)
{
   poll_disarm();
}

/* The watch failed on this loop: again from the next head, and after a
 * few in a row the loop is left alone for a while */
static void NO_INLINE poll_fail(void)
{
   cpu_poll.phase = 0;
   cpu_poll.n     = 0;
   if (++cpu_poll.fails >= 4)
   {
      cpu_poll.fails = 0;
      cpu_poll.rest  = 256;
      poll_disarm();
   }
}

/* A game may have replaced a listed routine with another overlay. */
static bool poll_words_match(const patch_manager_loop_t *loop)
{
   uint32_t offset = loop->head - 0x80000000u;
   const uint8_t *p;
#ifdef MSB_FIRST
   unsigned i;
#endif
   if ((offset & 3) || offset >= 0x200000u ||
         loop->num_words > (0x200000u - offset) / 4)
      return false;
   p = MainRAM->data8 + offset;
#ifdef MSB_FIRST
   for (i = 0; i < loop->num_words; i++)
      if (poll_rd32(p + 4 * i) != loop->words[i])
         return false;
   return true;
#else
   return !memcmp(p, loop->words, loop->num_words * 4);
#endif
}

/* Called as each slice of the interpreter begins: is the processor in a
 * listed loop, with the loop's words there? */
static void POLL_COLD CPU_PollArm(uint32_t pc)
{
   unsigned i;

   /* not in a patch's own code or a free section, which take no time */
   if (cpu_free_on || cpu_free_section)
      return;
   if (cpu_poll.rest)
   {
      cpu_poll.rest--;
      return;
   }
   for (i = 0; i < cpu_poll.num; i++)
   {
      const patch_manager_loop_t *l = &cpu_poll.loops[i];
      if (pc - l->head >= 4 * l->num_words || !poll_words_match(l))
         continue;
      if (cpu_poll.cur != l || cpu_poll.phase != 4)
         cpu_poll.phase = 0;
      cpu_poll.cur   = l;
      cpu_poll.n     = 0;
      cpu_poll_armed = true;
      CPU_RecalcIPCache();
      return;
   }
}

static unsigned NO_INLINE poll_decode(uint32_t instr, unsigned *uses)
{
   const unsigned op = instr >> 26;
   const unsigned rs = (instr >> 21) & 0x1F;
   const unsigned rt = (instr >> 16) & 0x1F;

   *uses = 0;
   switch (op)
   {
      case 0x00:
         switch (instr & 0x3F)
         {
            case 0x00: case 0x02: case 0x03:
               *uses = POLL_RT;
               return POLL_PURE;
            case 0x04: case 0x06: case 0x07:
            case 0x24: case 0x26: case 0x27:
               *uses = POLL_RS | POLL_RT;
               return POLL_PURE;
            case 0x08: case 0x09:
               *uses = POLL_RS;
               return POLL_PURE;
            case 0x21: case 0x23:
               *uses = POLL_RS | POLL_RT;
               return POLL_LIN;
            case 0x25:
               *uses = POLL_RS | POLL_RT;
               return (!rs || !rt) ? POLL_LIN : POLL_PURE;
            case 0x2A:
               *uses = POLL_RS | POLL_RT;
               return POLL_SLT;
            case 0x2B:
               *uses = POLL_RS | POLL_RT;
               return POLL_SLTU;
         }
         return POLL_REJECT;
      case 0x01:
         if (rt > 1)
            return POLL_REJECT;
         *uses = POLL_RS;
         return POLL_LTZ;
      case 0x02: case 0x03: case 0x0F:
         return POLL_PURE;
      case 0x04: case 0x05:
         *uses = POLL_RS | POLL_RT;
         return POLL_BEQ;
      case 0x06: case 0x07:
         *uses = POLL_RS;
         return POLL_LEZ;
      case 0x09:
         *uses = POLL_RS;
         return POLL_LIN;
      case 0x0A:
         *uses = POLL_RS;
         return POLL_SLTI;
      case 0x0B:
         *uses = POLL_RS;
         return POLL_SLTIU;
      case 0x0C: case 0x0D: case 0x0E:
         *uses = POLL_RS;
         return POLL_PURE;
      case 0x20: case 0x21: case 0x24: case 0x25:
         *uses = POLL_RS;
         return POLL_LOAD;
      case 0x23:
         *uses = POLL_RS;
         return POLL_LW;
      case 0x2B:
         *uses = POLL_RS | POLL_RT;
         return POLL_SW;
   }
   return POLL_REJECT;
}

/* The word of RAM or of the scratchpad a load or store reaches: its
 * place among cpu_poll.mem, added where add says; -1 for anything else,
 * which a loop that is passed may not touch */
static int NO_INLINE poll_mem(uint32_t address, unsigned kind, bool add)
{
   uint32_t a = address & addr_mask[address >> 29];
   uint8_t *host;
   unsigned i;

   /* RAM as the bus maps it: 2 MiB mirrored over the 8 MiB window, or
    * all 8 MiB of it (the stack, with 8 MiB, is past the first 2) */
   if (a >= 0x1F800000 && a <= 0x1F8003FF)
      host = ScratchRAM->data8 + (a & 0x3FC);
   else if (a < PSX_RAM_WINDOW_SIZE)
      host = MainRAM->data8 + (a & PSX_RAMMask() & ~3U);
   else
      return -1;
   a &= ~3U;
   for (i = 0; i < cpu_poll.num_mem; i++)
      if (cpu_poll.mem[i].address == a)
         break;
   if (i == cpu_poll.num_mem)
   {
      if (!add || i == POLL_MEM_MAX)
         return -1;
      cpu_poll.mem[i].address = a;
      cpu_poll.mem[i].host    = host;
      cpu_poll.mem[i].stored  = 0;
      cpu_poll.mem[i].partial = 0;
      cpu_poll.num_mem++;
   }
   if (add)
   {
      if (kind == POLL_SW)
         cpu_poll.mem[i].stored = 1;
      if (kind == POLL_LOAD)
         cpu_poll.mem[i].partial = 1;
   }
   return (int)i;
}

static void NO_INLINE poll_head(poll_head_t *h, uint32_t new_pc, int32_t ts,
      uint32_t ldwhich, uint32_t ldvalue)
{
   unsigned i;

   memcpy(h->gpr, GPR, sizeof(h->gpr));
   h->gpr[0]  = 0;
   h->ldvalue = ldvalue;
   for (i = 0; i < cpu_poll.num_mem; i++)
      h->mem[i] = poll_rd32(cpu_poll.mem[i].host);
   h->new_pc   = new_pc;
   h->ldwhich  = ldwhich;
   h->ldabsorb = LDAbsorb;
   h->sr       = CP0.SR;
   h->cause    = CP0.CAUSE;
   h->steal    = PSX_GetDMACycleSteal();
   memcpy(h->readabsorb, ReadAbsorb, sizeof(h->readabsorb));
   h->readabsorbwhich = ReadAbsorbWhich;
   h->readfudge       = ReadFudge;
   h->bdbt            = BDBT;
   h->ts              = ts;
}

static bool NO_INLINE poll_same_fixed(const poll_head_t *a, const poll_head_t *b)
{
   return a->new_pc == b->new_pc && a->ldwhich == b->ldwhich
      && a->ldabsorb == b->ldabsorb && a->sr == b->sr
      && a->cause == b->cause && a->steal == b->steal
      && !memcmp(a->readabsorb, b->readabsorb, sizeof(a->readabsorb))
      && a->readabsorbwhich == b->readabsorbwhich
      && a->readfudge == b->readfudge && a->bdbt == b->bdbt;
}

/* For how many more turns does x + i*dx stay within lo..hi */
static int64_t NO_INLINE poll_room(int64_t x, int64_t dx, int64_t lo, int64_t hi)
{
   if (dx > 0)
      return (hi - x) / dx;
   if (dx < 0)
      return (x - lo) / -dx;
   return POLL_FOREVER;
}

/* For how many more turns is a compare of a and b, which go on by da and
 * db a turn, what it was: a < b, or a == b with eq */
static int64_t NO_INLINE poll_bound(int64_t a, int64_t da, int64_t b, int64_t db,
      int64_t lo, int64_t hi, bool eq)
{
   const int64_t f = a - b;
   const int64_t g = da - db;
   int64_t n       = poll_room(a, da, lo, hi);
   int64_t m       = poll_room(b, db, lo, hi);

   if (m < n)
      n = m;
   m = POLL_FOREVER;
   if (eq)
   {
      if (!f)
         m = g ? 0 : POLL_FOREVER;
      else if (f > 0 && g < 0)
         m = (f - 1) / -g;
      else if (f < 0 && g > 0)
         m = (-f - 1) / g;
   }
   else if (f < 0)
   {
      if (g > 0)
         m = (-1 - f) / g;
   }
   else if (g < 0)
      m = f / -g;
   return m < n ? m : n;
}

/* Is every instruction of the recorded turn in the instruction cache,
 * as the word recorded */
static bool NO_INLINE poll_cached(void)
{
   unsigned i;

   for (i = 0; i < cpu_poll.n_ref; i++)
   {
      const poll_ins_t *e = &cpu_poll.trace[1][i];
      if (ICache[(e->pc & 0xFFC) >> 2].TV != e->pc
            || ICache[(e->pc & 0xFFC) >> 2].Data != e->instr)
         return false;
   }
   return true;
}

/* Three heads and the two turns between them: is the loop one whose
 * turns can be foretold, and for how many */
static bool NO_INLINE poll_learn(void)
{
   const poll_head_t *h0 = &cpu_poll.head[0];
   const poll_head_t *h1 = &cpu_poll.head[1];
   const poll_head_t *h2 = &cpu_poll.head[2];
   int64_t left          = POLL_FOREVER;
   unsigned i;

   if (CP0.SR & 0x10000)
      return false;
   if (!poll_same_fixed(h0, h1) || !poll_same_fixed(h1, h2))
      return false;
   cpu_poll.period = h1->ts - h0->ts;
   if (cpu_poll.period <= 0 || h2->ts - h1->ts != cpu_poll.period)
      return false;
   for (i = 1; i < 34; i++)
   {
      cpu_poll.delta.gpr[i] = h1->gpr[i] - h0->gpr[i];
      if (h2->gpr[i] - h1->gpr[i] != cpu_poll.delta.gpr[i])
         return false;
   }
   /* the multiplier's registers are not the loop's to change */
   if (cpu_poll.delta.gpr[32] || cpu_poll.delta.gpr[33])
      return false;
   cpu_poll.delta.gpr[0]  = 0;
   cpu_poll.delta.ldvalue = h1->ldvalue - h0->ldvalue;
   if (h2->ldvalue - h1->ldvalue != cpu_poll.delta.ldvalue)
      return false;
   for (i = 0; i < cpu_poll.num_mem; i++)
   {
      cpu_poll.delta.mem[i] = h1->mem[i] - h0->mem[i];
      if (h2->mem[i] - h1->mem[i] != cpu_poll.delta.mem[i])
         return false;
      if (cpu_poll.delta.mem[i]
            && (!cpu_poll.mem[i].stored || cpu_poll.mem[i].partial))
         return false;
      /* a word stored and loaded in part: its parts could change within
       * a turn and be back at the head */
      if (cpu_poll.mem[i].stored && cpu_poll.mem[i].partial)
         return false;
   }

   for (i = 0; i < cpu_poll.n_ref; i++)
   {
      const poll_ins_t *a = &cpu_poll.trace[0][i];
      const poll_ins_t *b = &cpu_poll.trace[1][i];
      const uint32_t da   = (a->uses & POLL_RS) ? b->a - a->a : 0;
      const uint32_t db   = (a->uses & POLL_RT) ? b->b - a->b : 0;
      int64_t n           = POLL_FOREVER;

      if (a->pc != b->pc || a->instr != b->instr || a->ts != b->ts
            || a->next_pc != b->next_pc)
         return false;
      /* the check before each fetch: a cycle or none before the
       * instruction begins */
      if (i && (a->chk != b->chk || (uint32_t)(b->ts - b->chk) > 1))
         return false;
      if (a->kind >= POLL_LOAD && a->kind <= POLL_SW)
      {
         /* the same word each turn, and one found in turn 1 */
         if (da || a->address != b->address
               || poll_mem(a->address, a->kind, false) < 0)
            return false;
         continue;
      }
      if (!da && !db)
         continue;
      switch (a->kind)
      {
         case POLL_LIN:
            break;
         case POLL_BEQ:
            n = poll_bound((int32_t)b->a, (int32_t)da, (int32_t)b->b,
                  (int32_t)db, -(int64_t)0x80000000, 0x7FFFFFFF, true);
            break;
         case POLL_LTZ:
            n = poll_bound((int32_t)b->a, (int32_t)da, 0, 0,
                  -(int64_t)0x80000000, 0x7FFFFFFF, false);
            break;
         case POLL_LEZ:
            n = poll_bound((int32_t)b->a, (int32_t)da, 1, 0,
                  -(int64_t)0x80000000, 0x7FFFFFFF, false);
            break;
         case POLL_SLT:
            n = poll_bound((int32_t)b->a, (int32_t)da, (int32_t)b->b,
                  (int32_t)db, -(int64_t)0x80000000, 0x7FFFFFFF, false);
            break;
         case POLL_SLTU:
            n = poll_bound(b->a, (int32_t)da, b->b, (int32_t)db,
                  0, 0xFFFFFFFF, false);
            break;
         case POLL_SLTI:
            n = poll_bound((int32_t)b->a, (int32_t)da,
                  (int16_t)(b->instr & 0xFFFF), 0,
                  -(int64_t)0x80000000, 0x7FFFFFFF, false);
            break;
         case POLL_SLTIU:
            n = poll_bound(b->a, (int32_t)da,
                  (uint32_t)(int32_t)(int16_t)(b->instr & 0xFFFF), 0,
                  0, 0xFFFFFFFF, false);
            break;
         default:
            return false;
      }
      if (n < left)
         left = n;
   }
   if (!poll_cached())
      return false;
   if (cpu_poll.end_chk[0] != cpu_poll.end_chk[1]
         || (uint32_t)(cpu_poll.period - cpu_poll.end_chk[1]) > 1)
      return false;
   cpu_poll.ref        = *h2;
   cpu_poll.idx        = 0;
   cpu_poll.turns_left = (uint32_t)left;
   return true;
}

/* Is the state at this head one the loop comes to, some turns after
 * ref's? Which turn it is is read from the state itself (any register or
 * word that changes tells), so turns that went by unwatched do no harm:
 * what a turn does follows from the state at its head alone */
static bool NO_INLINE poll_foretold(const poll_head_t *h)
{
   const poll_head_t *r = &cpu_poll.ref;
   uint32_t n           = cpu_poll.idx;
   bool known           = false;
   unsigned i;

   if (!poll_same_fixed(h, r))
      return false;
   for (i = 1; i < 34 + 1 + POLL_MEM_MAX; i++)
   {
      uint32_t now, was, step;

      if (i < 34)
      {
         now  = h->gpr[i];
         was  = r->gpr[i];
         step = cpu_poll.delta.gpr[i];
      }
      else if (i == 34)
      {
         now  = h->ldvalue;
         was  = r->ldvalue;
         step = cpu_poll.delta.ldvalue;
      }
      else if (i - 35 < cpu_poll.num_mem)
      {
         now  = h->mem[i - 35];
         was  = r->mem[i - 35];
         step = cpu_poll.delta.mem[i - 35];
      }
      else
         break;
      if (step && !known)
      {
         const int32_t gone = (int32_t)(now - was);
         const int32_t each = (int32_t)step;

         if (each == (int32_t)0x80000000 || gone % each || gone / each < 0)
            return false;
         n     = (uint32_t)(gone / each);
         known = true;
      }
      if (now != was + n * step)
         return false;
   }
   if (n < cpu_poll.idx)
      return false;
   cpu_poll.idx = n;
   return poll_cached();
}

/* The instruction before this one in a turn being recorded: nothing
 * ran unseen after it. The time it took is its load's alone (no other
 * instruction a loop may have takes any), which gives the time of the
 * event check after it */
static bool NO_INLINE poll_close(uint32_t pc)
{
   const poll_ins_t *e = &cpu_poll.trace[cpu_poll.phase == 3][cpu_poll.n - 1];

   if (e->next_pc != pc)
      return false;
   cpu_poll.next_chk = e->ts;
   if (e->timed)
      cpu_poll.next_chk += e->fudge + (int32_t)LDAbsorb;
   return true;
}

/* An instruction of a turn being recorded */
static bool NO_INLINE poll_record(uint32_t pc, uint32_t new_pc, uint32_t instr,
      int32_t ts, uint32_t ldwhich)
{
   poll_ins_t *e;
   unsigned uses;

   if (cpu_poll.n == POLL_TRACE_MAX)
      return false;
   e          = &cpu_poll.trace[cpu_poll.phase == 3][cpu_poll.n++];
   e->pc      = pc;
   e->instr   = instr;
   e->next_pc = new_pc;
   e->ts      = ts - cpu_poll.turn_ts;
   e->chk     = cpu_poll.n > 1 ? cpu_poll.next_chk : 0;
   e->fudge   = 0;
   e->timed   = 0;
   e->kind    = (uint8_t)poll_decode(instr, &uses);
   e->uses    = (uint8_t)uses;
   e->a       = GPR[(instr >> 21) & 0x1F];
   e->b       = GPR[(instr >> 16) & 0x1F];
   e->address = 0;
   if (e->kind == POLL_REJECT)
      return false;
   if (e->kind >= POLL_LOAD && e->kind <= POLL_SW)
   {
      const unsigned rt = (instr >> 16) & 0x1F;

      e->address = e->a + (uint32_t)(int32_t)(int16_t)(instr & 0xFFFF);
      if (e->kind != POLL_LOAD && (e->address & 3))
         return false;
      if (poll_mem(e->address, e->kind, cpu_poll.phase == 1) < 0)
         return false;
      if (e->kind != POLL_SW)
      {
         /* as ReadMemory_u32() times it: the scratchpad takes no time */
         const uint32_t a = e->address & addr_mask[e->address >> 29];

         if (!(a >= 0x1F800000 && a <= 0x1F8003FF))
         {
            e->timed = 1;
            e->fudge = (uint8_t)((((ldwhich == rt) ? 0 : ldwhich) >> 4) & 2);
         }
      }
   }
   return true;
}

/* Every instruction while a loop is watched, before it runs: pc with its
 * fetch made. Returns the time, later where turns were passed; the load
 * delay's value is left in cpu_poll.ldvalue */
static int32_t POLL_COLD CPU_PollStep(uint32_t pc, uint32_t new_pc,
      uint32_t instr, int32_t ts, uint32_t ldwhich, uint32_t ldvalue)
{
   const bool at_head = pc == cpu_poll.cur->head;
   uint32_t k, left, acc = 0;
   int32_t last_stop     = 0;
   bool passed_event     = false;
   unsigned i;

   cpu_poll.ldvalue = ldvalue;

   /* a patch's own code or a free section: no loop of the game's */
   if (MDFN_UNLIKELY(cpu_free_on || cpu_free_section))
   {
      poll_disarm();
      return ts;
   }
   if (cpu_poll.phase >= 1 && cpu_poll.phase <= 3)
   {
      if (!poll_close(pc)
            || (!at_head && !poll_record(pc, new_pc, instr, ts, ldwhich)))
      {
         poll_fail();
         if (!cpu_poll_armed)
            return ts;
      }
   }
   if (!at_head)
   {
      /* not in a turn being recorded: out of the loop for good? */
      if ((cpu_poll.phase == 0 || cpu_poll.phase == 4)
            && ++cpu_poll.n > POLL_TRACE_MAX)
         poll_disarm();
      return ts;
   }

   switch (cpu_poll.phase)
   {
      case 2:
         cpu_poll.end_chk[0] = cpu_poll.next_chk;
         cpu_poll.n_ref      = cpu_poll.n;
         poll_head(&cpu_poll.head[1], new_pc, ts, ldwhich, ldvalue);
         cpu_poll.phase = 3;
         break;
      case 3:
         cpu_poll.end_chk[1] = cpu_poll.next_chk;
         poll_head(&cpu_poll.head[2], new_pc, ts, ldwhich, ldvalue);
         if (cpu_poll.n == cpu_poll.n_ref && poll_learn())
         {
            cpu_poll.phase = 4;
            cpu_poll.fails = 0;
            break;
         }
         poll_fail();
         if (!cpu_poll_armed)
            return ts;
         break;
      case 4:
         poll_head(&cpu_poll.head[2], new_pc, ts, ldwhich, ldvalue);
         /* not as foretold, or a compare is about to change: watched
          * anew from here */
         if (!poll_foretold(&cpu_poll.head[2])
               || cpu_poll.idx >= cpu_poll.turns_left)
            cpu_poll.phase = 0;
         break;
      default:
         break;
   }
   cpu_poll.n       = 0;
   cpu_poll.turn_ts = ts;
   if (cpu_poll.phase < 2)
   {
      /* turn 1 finds the words; turn 2 begins with them known */
      if (cpu_poll.phase == 0)
         cpu_poll.num_mem = 0;
      else
         poll_head(&cpu_poll.head[0], new_pc, ts, ldwhich, ldvalue);
      cpu_poll.phase++;
   }
   if (cpu_poll.phase < 4)
   {
      if (!poll_record(pc, new_pc, instr, ts, ldwhich))
         poll_fail();
      return ts;
   }

   /* The turns that end before the next event and before a compare
    * changes: the last check of a passed turn, the one before the fetch
    * of the next head, has to find time short of the event as every one
    * before it does.
    *
    * Then the event itself, where no DMA to RAM is under way: the turn it falls in would stop for it at the
    * first check at or after its time, so the event handler is run for
    * that time, as it would be. If that changed nothing the processor
    * can see (no interrupt line, no halt, the cost of a read, the loop's
    * words) the turn goes on as foretold and so does the passing. If it
    * did, the turn is run from its head with the old event time put
    * back: the slice ends at that same check, the interrupt waits for
    * it, and everything is where it would have been. */
   left = cpu_poll.turns_left - cpu_poll.idx;
   for (;;)
   {
      const int32_t at = ts + (int32_t)acc * cpu_poll.period;
      const int32_t due = next_event_ts;
      uint32_t cause, steal, mem[POLL_MEM_MAX];
      int32_t stop = 0;
      bool run;

      k = 0;
      if (due - at - 1 >= cpu_poll.period)
         k = (uint32_t)((due - at - 1) / cpu_poll.period);
      if (k > left - acc)
         k = left - acc;
      acc += k;
      if (k || acc == left)
      {
         if (acc == left)
            break;
         continue;
      }
      /* the turn from here: where does it stop for the event */
      if (DMA_MayWriteRAM() || due < at)
         break;
      for (i = 1; i < cpu_poll.n_ref; i++)
         if (at + cpu_poll.trace[1][i].chk >= due)
            break;
      stop = (i < cpu_poll.n_ref) ? cpu_poll.trace[1][i].chk
         : cpu_poll.end_chk[1];
      if (at + stop < due)
      {
         /* not in this turn: it ends a cycle short of the event */
         acc++;
         if (acc == left)
            break;
         continue;
      }
      cause = CP0.CAUSE;
      steal = PSX_GetDMACycleSteal();
      for (i = 0; i < cpu_poll.num_mem; i++)
         mem[i] = poll_rd32(cpu_poll.mem[i].host);
      run = PSX_EventHandler(at + stop);
      for (i = 0; i < cpu_poll.num_mem; i++)
         if (mem[i] != poll_rd32(cpu_poll.mem[i].host))
            run = false;
      if (!run || CP0.CAUSE != cause || Halted || cpu_Idle
            || PSX_GetDMACycleSteal() != steal)
      {
         cpu_poll.real_next = next_event_ts;
         next_event_ts      = due;
         cpu_poll_fake      = true;
         break;
      }
      passed_event = true;
      last_stop    = at + stop;
   }
   /* What is left before an event still to come runs unwatched, at the
    * interpreter's full speed; the slice after it finds the loop again,
    * as it is known. A compare about to change: watched anew */
   if (acc == left)
      cpu_poll.phase = 0;
   else if (!cpu_poll_fake)
   {
      cpu_poll_armed = false;
      CPU_RecalcIPCache();
   }
   if (!acc)
      return ts;
   for (i = 1; i < 32; i++)
      GPR[i] += acc * cpu_poll.delta.gpr[i];
   cpu_poll.ldvalue = ldvalue + acc * cpu_poll.delta.ldvalue;
   for (i = 0; i < cpu_poll.num_mem; i++)
      if (cpu_poll.delta.mem[i])
         poll_wr32(cpu_poll.mem[i].host, poll_rd32(cpu_poll.mem[i].host)
               + acc * cpu_poll.delta.mem[i]);
   cpu_poll.idx          += acc;
   cpu_poll.turns_passed += acc;
   cpu_poll.passes++;
   /* The last event check made: the one before this head's fetch, acc
    * turns on, where every instruction's is kept; else the one a slice
    * begins with, after the last event passed */
#if !(HAVE_COMPUTED_GOTO && PSX_DISPATCH_REPLICATE)
   cpu_last_check_ts += (int32_t)acc * cpu_poll.period;
#else
   if (passed_event)
      cpu_last_check_ts = last_stop;
#endif
   return ts + (int32_t)acc * cpu_poll.period;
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
/* The events due, and after them the console's own frame end where the
 * GPU found it (a patch that keeps the console's time) */
static INLINE bool cpu_free_events(const int32_t timestamp)
{
   const bool run = PSX_EventHandler(timestamp);
   if (MDFN_UNLIKELY(GPU_StockFrameEnd))
      PSX_StockFrameEnd(timestamp);
   return run;
}

/* The time free code's load at a device is made at: its own time less
 * what the load and the bus add before the device is asked */
static int32_t cpu_free_read_ts(uint32_t address, unsigned bytes)
{
   address &= addr_mask[address >> 29];
   if (address < 0x1F801000 || address > 0x1F802FFF)
      return cpu_free_ts;
   return cpu_free_ts - (int32_t)((ReadFudge >> 4) & 2)
      - PSX_ReadCost(address, bytes);
}

/* The present's free work is to begin, and the program's code is where it
 * can: with nothing open, no interrupt waiting, and not in a handler or a
 * stretch that keeps interrupts out */
static INLINE bool cpu_later_ready(uint32_t pc)
{
   return cpu_later_due && !cpu_later_on
      && !cpu_free_section && !cpu_keep && !cpu_is_free(pc)
      && !Halted && !cpu_Idle && (CP0.SR & 0x10001) == 1
      && !(CP0.SR & CP0.CAUSE & 0xFF00);
}

/* It begins: the program's registers kept, the section opened, and where
 * the processor goes on */
static uint32_t cpu_later_begin(const uint32_t *regs, uint32_t pc,
      int32_t timestamp)
{
   memcpy(cpu_later_regs, regs, sizeof(cpu_later_regs));
   cpu_later_pc   = pc;
   cpu_later_due  = false;
   cpu_later_on   = true;
   cpu_later_over = false;
   if (cpu_poll_armed)
      poll_disarm();
   CPU_FreeSection(2, timestamp);
   return cpu_later;
}

/* And is over: all of it as it was, and the program goes on where it was */
static uint32_t cpu_later_end(uint32_t *regs)
{
   cpu_later_on   = false;
   cpu_later_over = false;
   cpu_free_depth = 0;
   CPU_FreeSection(0, cpu_free_section_ts);
   memcpy(regs, cpu_later_regs, sizeof(cpu_later_regs));
   return cpu_later_pc;
}

#define CPU_RUN_NAME CPU_RunReal
#define CPU_RUN_FREE 0
#define CPU_RUN_WATCH 0
#define CPU_FREE_FETCH() do { instr = ReadInstructionInline(&timestamp, PC); } while (0)
#define CPU_FREE_END() do { } while (0)
#include "cpu_run.h"
#undef CPU_RUN_NAME
#undef CPU_RUN_FREE
#undef CPU_RUN_WATCH
#undef CPU_FREE_FETCH
#undef CPU_FREE_END

/* And with it, for a disc that has patches (CPU_SetKeepRAM) */
#define CPU_RUN_NAME CPU_RunRealFree
#define CPU_RUN_FREE 1
/* with the watch on listed polling loops (CPU_PollStep): a third loop
 * for it alone takes the compiler's inlining from the other two */
#define CPU_RUN_WATCH 1
   /* A free range's instruction: fetched as memory is read, at no cost
    * and not through the cache; the pipeline kept as it was on the way in
    * and put back on the way out (CPU_SetFreeRanges) */
#define CPU_FREE_FETCH() \
   do { \
      if (MDFN_UNLIKELY(cpu_free_watch)) \
      { \
         const bool free_ = cpu_free_section || cpu_is_free(PC); \
         if (free_ && !cpu_free_on) \
         { \
            if (cpu_keep_arm) \
               cpu_keep_begin(); \
            memcpy(cpu_free_absorb, ReadAbsorb, sizeof(cpu_free_absorb)); \
            cpu_free_absorb_which = ReadAbsorbWhich; \
            cpu_free_fudge        = ReadFudge; \
            cpu_free_gte          = gte_ts_done - timestamp; \
            cpu_free_muldiv       = muldiv_ts_done - timestamp; \
            cpu_free_hold         = true; \
            /* a load the game's code left in flight lands as free code \
             * runs; its timing is the game's, kept for the way out */ \
            cpu_free_ldwhich      = LDWhich; \
            cpu_free_ldabsorb     = LDAbsorb; \
         } \
         else if (!free_ && cpu_free_on) \
         { \
            memcpy(ReadAbsorb, cpu_free_absorb, sizeof(cpu_free_absorb)); \
            ReadAbsorbWhich = cpu_free_absorb_which; \
            ReadFudge       = cpu_free_fudge; \
            gte_ts_done     = timestamp + cpu_free_gte; \
            muldiv_ts_done  = timestamp + cpu_free_muldiv; \
            /* free code's own load in flight is done now, as all its work \
             * is when the game goes on; the game's own load in flight as \
             * it went in lands at the game's first instruction, as it \
             * would without the free code */ \
            s_cpu.GPR_full[LDWhich] = LDValue; \
            LDWhich         = cpu_free_ldwhich; \
            LDValue         = cpu_later_ld ? cpu_later_ldvalue \
               : s_cpu.GPR_full[LDWhich]; \
            cpu_later_ld    = false; \
            LDAbsorb        = cpu_free_ldabsorb; \
            if (cpu_free_hold) \
            { \
               cpu_free_hold = false; \
               CPU_RecalcIPCache(); \
            } \
         } \
         /* no interrupt is taken in a section (it waits for the close), \
          * nor in free code before time passes in it */ \
         if ((cpu_free_section || (free_ && cpu_free_hold)) \
               && !Halted && !cpu_Idle && !cpu_later_over) \
            IPCache = 0; \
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
#undef CPU_RUN_WATCH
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
   {
      /* Lightrec has no serialized native branch/load pipeline. Do not lose
       * that work on restore or an engine switch, or publish a delayed load
       * before its consumer has read the old register. */
      if ((BACKED_LDWhich > 0 && BACKED_LDWhich < 32) || BDBT ||
          BACKED_new_PC != BACKED_PC + 4)
      {
         bool pipeline_ready = false;
         timestamp_in = CPU_RunReal(self, timestamp_in, &pipeline_ready);
         if (!pipeline_ready)
            return timestamp_in;
      }
      cpu_interpreter_active = false;
      timestamp_in = lightrec_plugin_execute(self, timestamp_in);
      if (MDFN_LIKELY(psx_dynarec != DYNAREC_DISABLED))
         return timestamp_in;
      /* It gave up in the middle of the frame: the interpreter ends it */
      cpu_run_begin(self);
   }
#endif
   return CPU_RunReal(self, timestamp_in, NULL);
}

/* With a disc that has patches: the loops that know free code */
static int32_t CPU_RunFree(PS_CPU *self, int32_t timestamp_in)
{
   int32_t timestamp;
   cpu_run_begin(self);
#ifdef HAVE_LIGHTREC
   if (psx_dynarec != DYNAREC_DISABLED)
   {
      if ((BACKED_LDWhich > 0 && BACKED_LDWhich < 32) || BDBT ||
          BACKED_new_PC != BACKED_PC + 4)
      {
         bool pipeline_ready = false;
         timestamp_in = CPU_RunRealFree(self, timestamp_in, &pipeline_ready);
         if (!pipeline_ready)
         {
            CPU_RunLeft = true;
            return timestamp_in;
         }
      }
      cpu_interpreter_active = false;
      timestamp = lightrec_plugin_execute_free(self, timestamp_in);
      if (MDFN_UNLIKELY(psx_dynarec == DYNAREC_DISABLED))
      {
         cpu_run_begin(self);
         timestamp = CPU_RunRealFree(self, timestamp, NULL);
      }
   }
   else
#endif
   timestamp = CPU_RunRealFree(self, timestamp_in, NULL);
   /* (what brings the devices to the run's end is told so: dma.c) */
   CPU_RunLeft = true;
   return timestamp;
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
		hash_calculate(psxM, MainRAM->size),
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

static void pgxp_load_delay(struct lightrec_state *state, uint32_t reg,
		uint32_t value, enum lightrec_load_action action)
{
	(void)state;
	switch (action)
	{
	case LIGHTREC_LOAD_SAVE: PGXP_CPU_SaveLoad(reg); break;
	case LIGHTREC_LOAD_DEFER: PGXP_CPU_DeferLoad(reg, 0); break;
	case LIGHTREC_LOAD_DISCARD: PGXP_CPU_DeferLoad(reg, 1); break;
	case LIGHTREC_LOAD_COMMIT: PGXP_CPU_FinishLoad(reg, value, 1); break;
	case LIGHTREC_LOAD_CANCEL: PGXP_CPU_FinishLoad(reg, value, 0); break;
	}
}

static void pgxp_cop2_notify(struct lightrec_state *state, uint32_t op, uint32_t data)
{
	/* Geometry Correction (Internal): a screen position loaded */
	if (PGXP_GetModes() & PGXP_MODE_PATCH) {
		if ((op >> 26) == OP_CP2 && ((op >> 21) & 0x1F) == 0x04)
			PGXP_PictureSXY((op >> 11) & 0x1F, data, (op >> 16) & 0x1F);
		return;
	}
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

/* After a device's write: an event it has put before the one the dynarec
 * runs to is where it stops now */
static void reset_target_cycle_count(struct lightrec_state *state, int32_t timestamp)
{
	if (timestamp >= next_event_ts)
		lightrec_set_exit_flags(state, LIGHTREC_EXIT_CHECK_INTERRUPT);
	else
		lightrec_lower_target(state, next_event_ts);
}

static void pgxp_nonhw_write_byte(struct lightrec_state *state,
		uint32_t opcode, void *host,	uint32_t mem, uint32_t val)
{
	lightrec_store_watched(state, mem);
	*(uint8_t *)host = val;
	PGXP_CPU_SB(opcode, val, mem);

	/* (as lightrec_default_sb() does) */
	if (lightrec_store_hits_code(state, mem))
		lightrec_invalidate(state, mem, 1);
}

static void pgxp_nonhw_write_half(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem, uint32_t val)
{
	lightrec_store_watched(state, mem);
	*(uint16_t *)host = HTOLE16(val);
	PGXP_CPU_SH(opcode, val, mem);

	if (lightrec_store_hits_code(state, mem))
		lightrec_invalidate(state, mem, 2);
}

static void pgxp_nonhw_write_word(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem, uint32_t val)
{
	lightrec_store_watched(state, mem);
	*(uint32_t *)host = HTOLE32(val);

	switch (opcode >> 26){
		case 0x2B:
			PGXP_CPU_SW(opcode, val, mem);
			break;
		case 0x3A:
			PGXP_GTE_SWC2(opcode, val, mem);
			break;
		default:
			break;
	}

	if (lightrec_store_hits_code(state, mem))
		lightrec_invalidate(state, mem, 4);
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
		case OP_LW:
			PGXP_CPU_LW(opcode, val, mem);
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

	/* A fused LWL/LWR is a whole-word identity only when aligned. */
	PGXP_CPU_LWR(opcode, val, mem);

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
};

/* Lightrec batches only the listed libetc VSync loop (poll_vsync_test).
 * The interpreter can discover other loops one instruction at a time.
 * Here we must know the entire path before skipping a compiled turn. */
static int32_t lightrec_poll_vsync(uint32_t pc, int32_t timestamp)
{
   const uint32_t *regs = lightrec_regs->gpr;
   const patch_manager_loop_t *loop = cpu_poll.vsync;
   uint32_t count, slot, left, turns, cycles, mask;
   uint8_t *ram = MainRAM->data8;

   /* At either branch target, a turn takes four memory accesses and
    * ten other instructions. Leave a full turn to Lightrec for the
    * register writes and the store before the next event. */
   cycles = psx_dynarec_op_cycles == 1 ? 18 : 28;
   if (next_event_ts <= timestamp ||
         (uint32_t)next_event_ts - (uint32_t)timestamp < 2 * cycles)
      return timestamp;
   if (cpu_free_section || cpu_keep || cpu_is_free(pc)
         || (CP0.SR & 0x10000) || next_interpreter > 0
         || psx_dynarec != DYNAREC_EXECUTE || regs[3] != 0xFFFFFFFFu
         || !poll_words_match(loop))
      return timestamp;

   /* RAM as the bus maps it (poll_mem): with 8 MiB the stack, and so
    * the countdown, is past the first 2 MiB */
   mask  = PSX_RAMMask();
   count = cpu_poll.vsync_count;
   slot = regs[29] + 16;
   if (slot - 0x80000000u >= PSX_RAM_WINDOW_SIZE
         || count - 0x80000000u >= PSX_RAM_WINDOW_SIZE
         || ((slot | count) & 3) || !((slot ^ count) & mask)
         || ((slot - loop->head) & mask) < 4 * loop->num_words
         || lightrec_store_hits_code(lightrec_state, slot)
         || (int32_t)poll_rd32(ram + (count & mask)) >= (int32_t)regs[4])
      return timestamp;

   /* The normal code must also see the first decrement to -1. */
   turns = ((uint32_t)next_event_ts - (uint32_t)timestamp) / cycles - 1;
   left = poll_rd32(ram + (slot & mask));
   if (turns > left)
      turns = left;
   if (!turns)
      return timestamp;
   poll_wr32(ram + (slot & mask), left - turns);
   cpu_poll.turns_passed += turns;
   cpu_poll.passes++;
   return timestamp + (int32_t)(turns * cycles);
}

/* The dynarec has come to what it leaves to the console: an address between
 * two words, no instruction, one of a coprocessor that is not there, or a
 * branch with one of those in its delay slot, or SYSCALL or BREAK. What
 * CPU_Exception() makes of it is as in cpu_run.h. Returns the handler. */
static uint32_t lightrec_exception(uint32_t PC)
{
   uint32_t *gpr  = lightrec_regs->gpr;
   uint32_t new_PC = PC + 4;
   uint32_t instr, op, code;

   if (PC & 3)
   {
      CP0.BADA = PC;
      return CPU_Exception(EXCEPTION_ADEL, PC, new_PC, 0);
   }
#define LR_FETCH(at) LoadU32_LE((const uint32_t*)(FastMap[(at) >> CPU_FAST_MAP_SHIFT] + (at)))
   instr = LR_FETCH(PC);
   op    = instr >> 26;
   if ((op >= 0x01 && op <= 0x07) || (!op && (instr & 0x3E) == 0x08))
   {
      const uint32_t rs = gpr[(instr >> 21) & 0x1F];
      const uint32_t rt = gpr[(instr >> 16) & 0x1F];
      uint32_t target   = new_PC + (uint32_t)((int32_t)(int16_t)instr * 4);
      unsigned link     = 0;
      bool taken        = true;

      switch (op)
      {
         case 0x00:                       /* JR, JALR */
            target = rs;
            if (instr & 1)
               link = (instr >> 11) & 0x1F;
            break;
         case 0x01:                       /* BLTZ, BGEZ, and with a link */
            taken = (int32_t)(rs ^ (instr << 15)) < 0;
            if ((instr & (0x1E << 16)) == (0x10 << 16))
               link = 31;
            break;
         case 0x02:
         case 0x03:
            target = (new_PC & 0xF0000000) | ((instr & 0x3FFFFFF) << 2);
            if (op & 1)
               link = 31;
            break;
         case 0x04: taken = rs == rt;          break;
         case 0x05: taken = rs != rt;          break;
         case 0x06: taken = (int32_t)rs <= 0;  break;
         case 0x07: taken = (int32_t)rs > 0;   break;
      }
      PC     = new_PC;
      new_PC = taken ? target : PC + 4;
      BDBT   = taken ? 3 : 2;
      if (link)
         gpr[link] = PC + 4;
      instr  = LR_FETCH(PC);
      op     = instr >> 26;
   }
#undef LR_FETCH
   if (!op && (instr & 0x3F) == 0x0C)
      code = EXCEPTION_SYSCALL;
   else if (!op && (instr & 0x3F) == 0x0D)
      code = EXCEPTION_BP;
   else if (op == 0x11 || op == 0x13 || ((op & 0x34) == 0x30 && (op & 3) != 2))
   {
      if (CP0.SR & (1U << (28 + (op & 3))))
      {
         /* switched on: it does nothing */
         BDBT = 0;
         return new_PC;
      }
      code = EXCEPTION_COPU;
   }
   else
      code = EXCEPTION_RI;
   return CPU_Exception(code, PC, new_PC, instr);
}

/* The console's own: the time is the dynarec's count */
#define LR_NAME(n) n
#define LR_FREE 0
#define LR_NOW(state) ((int32_t)*lightrec_cycles)
#define LR_NOW_READ(state, mem, bytes) LR_NOW(state)
/* Where a load from a device ends, which may be an event's time */
#define LR_READ_DONE(state, ts) \
   do { \
      lightrec_access_done((state), (ts), (ts) >= next_event_ts); \
      if ((ts) < next_event_ts) \
         lightrec_lower_target((state), next_event_ts); \
   } while (0)
#include "cpu_lightrec.h"
#undef LR_NAME
#undef LR_FREE
#undef LR_NOW
#undef LR_NOW_READ
#undef LR_READ_DONE

/* Whether the access being made is free code's */
#define LR_IN_FREE() (cpu_free_section || *lightrec_free)

/* The time a device access is made at: free code's is the time it is run
 * at, and what the access adds to it is not kept */
static INLINE int32_t lr_now(struct lightrec_state *state)
{
   uint32_t c;
   if (MDFN_LIKELY(!LR_IN_FREE()))
      return (int32_t)*lightrec_cycles;
   if (cpu_free_section)
      return cpu_free_section_ts;
   lightrec_in_free_block(state, &c);
   return (int32_t)c;
}

/* And a load's: so much before it as the bus adds on the way to the
 * device, so that free code brings no device past its time */
static INLINE int32_t lr_now_read(struct lightrec_state *state, uint32_t mem,
      unsigned bytes)
{
   uint32_t c;
   if (MDFN_LIKELY(!LR_IN_FREE()))
      return (int32_t)*lightrec_cycles;
   if (cpu_free_section)
      return cpu_free_section_ts - PSX_ReadCost(mem, bytes);
   lightrec_in_free_block(state, &c);
   /* (the events due at its own time are, not only those before that) */
   PSX_EventHandler((int32_t)c);
   return (int32_t)c - PSX_ReadCost(mem, bytes);
}

/* And with free code, for a disc that has patches (CPU_SetKeepRAM) */
#define LR_NAME(n) n##_free
#define LR_FREE 1
#define LR_NOW(state) lr_now(state)
#define LR_NOW_READ(state, mem, bytes) lr_now_read((state), (mem), (bytes))
#define LR_READ_DONE(state, ts) read_done_free((state), (ts))
#include "cpu_lightrec.h"
#undef LR_NAME
#undef LR_FREE
#undef LR_NOW
#undef LR_NOW_READ
#undef LR_READ_DONE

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
		.length = PSX_RAM_SIZE_STANDARD,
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
		.length = PSX_RAM_SIZE_STANDARD,
		.address = NULL,
		.ops = NULL,
		.mirror_of = &lightrec_map[PSX_MAP_KERNEL_USER_RAM],
	},
	[PSX_MAP_MIRROR2] = {
		.pc = 0x00400000,
		.length = PSX_RAM_SIZE_STANDARD,
		.address = NULL,
		.ops = NULL,
		.mirror_of = &lightrec_map[PSX_MAP_KERNEL_USER_RAM],
	},
	[PSX_MAP_MIRROR3] = {
		.pc = 0x00600000,
		.length = PSX_RAM_SIZE_STANDARD,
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
	if (cpu_keep)
		cpu_keep_complete();
	if (enable) {
		memcpy(MainRAM->data8, cache_buf, sizeof(cache_buf));
		PGXP_CacheIsolation(0);
	} else {
		memcpy(cache_buf, MainRAM->data8, sizeof(cache_buf));
		PGXP_CacheIsolation(1);
	}
}

/* Where a loop that waits looks, and until when it finds the same there
 * (lightrec_ops): memory changes where the processor stops, and so do the
 * interrupts, which an event before that never makes. */
static int32_t wait_load(struct lightrec_state *state, uint32_t kaddr,
		uint32_t *until, uint32_t *value)
{
	int32_t ts    = next_event_ts;
	int32_t extra = 1 + PSX_GetDMACycleSteal();

	(void)state;
	/* a disc with patches: free code, memory that is kept */
	if (cpu_free_section || cpu_free_on || cpu_keep)
		return -1;

	if (kaddr < PSX_RAM_WINDOW_SIZE)
	{
		*value = *(const uint32_t *)&MainRAM->data8[kaddr & PSX_RAMMask() & ~3U];
		return 0;
	}
	if (kaddr >= 0x1F800000 && kaddr < 0x1F800400)
	{
		*value = *(const uint32_t *)&ScratchRAM->data8[kaddr & 0x3FC];
		return 0;
	}
	if ((kaddr & ~7U) == 0x1F801070)
		*value = IRQ_Read(kaddr & ~3U);
	else if ((kaddr & ~3U) == 0x1F801044)
	{
		/* (the controllers' port, on which the kernel waits for each
		 * byte: as the GPU's, a load finds what is due by then) */
		ts     = FrontIO_StatusChangeTS(PSX_FIO);
		*value = 0;
		extra |= LIGHTREC_WAIT_NO_VALUE;
	}
	else if (GPU_StockTime())
		/* (the scan's time is apart from the console's, and what the
		 * GPU and the DMA to it do is by both) */
		return -1;
	else if (kaddr >= 0x1F801080 && kaddr <= 0x1F8010FF)
		/* (the processor stops where a channel that is started moves) */
		*value = DMA_Read(0, kaddr & ~3U);
	else if ((kaddr & ~3U) == 0x1F801814)
	{
		ts     = PSX_NextChangeTS();
		*value = 0;
		extra |= LIGHTREC_WAIT_NO_VALUE;
	}
	else
		return -1;

	if (next_event_ts < ts)
		ts = next_event_ts;
	if (ts <= 0)
		*until = 0;
	else if ((uint32_t)ts < *until)
		*until = (uint32_t)ts;
	return extra;
}

static struct lightrec_ops ops = {
	.cop2_op = cop2_op,
	.enable_ram = enable_ram,
	.wait_load = wait_load,
};

static void pgxp_unaligned_access(struct lightrec_state *state,
		uint32_t opcode, uint32_t address, uint32_t value)
{
	switch (opcode >> 26)
	{
	case OP_LWL: PGXP_CPU_LWL(opcode, value, address); break;
	case OP_LWR: PGXP_CPU_LWR(opcode, value, address); break;
	case OP_SWL: PGXP_CPU_SWL(opcode, value, address); break;
	case OP_SWR: PGXP_CPU_SWR(opcode, value, address); break;
	default: break;
	}
}

static const struct lightrec_pgxp_alu_ops pgxp_alu = {
	.add = PGXP_CPU_ADD,
	.sub = PGXP_CPU_SUB,
	.bit_or = PGXP_CPU_OR,
	.bit_and = PGXP_CPU_AND,
	.slt = PGXP_CPU_SLT,
	.lui = PGXP_CPU_LUI,
	.addi = PGXP_CPU_ADDI,
	.andi = PGXP_CPU_ANDI,
	.sll = PGXP_CPU_SLL,
	.srl = PGXP_CPU_SRL,
	.sra = PGXP_CPU_SRA,
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	.sllv = PGXP_CPU_SLLV,
	.srlv = PGXP_CPU_SRLV,
	.srav = PGXP_CPU_SRAV,
	.bit_xor = PGXP_CPU_XOR,
	.bit_nor = PGXP_CPU_NOR,
	.ori = PGXP_CPU_ORI,
	.xori = PGXP_CPU_XORI,
#endif
};

static struct lightrec_ops pgxp_ops = {
	.load_delay = pgxp_load_delay,
	.unaligned_access = pgxp_unaligned_access,
	.cop2_notify = pgxp_cop2_notify,
	.cop2_op = cop2_op,
	.enable_ram = enable_ram,
	.wait_load = wait_load,
};

/* Geometry Correction (Internal): a screen position stored */
static void pgxp_patch_cop2_store(struct lightrec_state *state, uint32_t op,
		uint32_t addr, uint32_t data)
{
	(void)state;
	PGXP_PictureStore((op >> 16) & 0x1F, data, addr);
}

/* ... and loaded */
static void pgxp_patch_cop2_load(struct lightrec_state *state, uint32_t op,
		uint32_t addr, uint32_t data)
{
	(void)state;
	PGXP_PictureLoad((op >> 16) & 0x1F, data, addr);
}

/* PGXP_MODE_PATCH: memory stays direct, and only the screen positions'
 * moves are followed */
static struct lightrec_ops pgxp_patch_ops = {
	.cop2_notify = pgxp_cop2_notify,
	.cop2_notify_sxy = true,
	.cop2_load = pgxp_patch_cop2_load,
	.cop2_store = pgxp_patch_cop2_store,
	.sxy_move = PGXP_PictureMove,
	.cop2_op = cop2_op,
	.enable_ram = enable_ram,
	.wait_load = wait_load,
};

/* (pgxp_mem.c: a value with no flag is none, but for the CPU mode) */
static struct lightrec_pgxp_plain pgxp_plain = {
	.words      = PGXP_MemInitialized,
	.stride     = sizeof(PGXP_value),
	.flags      = offsetof(PGXP_value, flags),
	.count      = offsetof(PGXP_value, count),
	.value      = offsetof(PGXP_value, value),
	.upper      = offsetof(PGXP_value, y),
	.low_flags  = 0xff,
	.half_flags = VALID_1,
	.mfc2_drop  = PGXP_COLOR,
	.mtc2_drop  = PGXP_DEPTH_TAGS,
};

static int lightrec_plugin_init(PS_CPU *self)
{
   struct lightrec_ops *cop_ops;
   unsigned mirror;
   uint8_t *psxM = (uint8_t *) MainRAM->data8;
   uint8_t *psxR = (uint8_t *) BIOSROM->data8;
   uint8_t *psxH = (uint8_t *) ScratchRAM->data8;
   uint8_t *psxP = (uint8_t *) PSX_LoadExpansion1();

   (void)self;

#ifdef HAVE_SWITCH_CODE
   /* There is no other memory its code could be in, and it is there from
    * when it is first wanted (Cleanup() gives it back) */
   if (!lightrec_codebuffer)
      lightrec_codebuffer = (uint8_t *)switch_code_make(LIGHTREC_CODEBUFFER_SIZE);
   if (!lightrec_codebuffer)
   {
      psx_dynarec = DYNAREC_DISABLED;
      log_cb(RETRO_LOG_WARN, "No memory to run code from: using the Beetle interpreter.\n");
      return -1;
   }
#endif

   if (lightrec_state)
   {
      lightrec_plugin_shutdown();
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
   lightrec_map[PSX_MAP_KERNEL_USER_RAM].length = MainRAM->size;

   for (mirror = PSX_MAP_MIRROR1; mirror <= PSX_MAP_MIRROR3; mirror++)
   {
      struct lightrec_mem_map *map = &lightrec_map[mirror];
      map->length = MainRAM->size == PSX_RAM_SIZE_STANDARD ? PSX_RAM_SIZE_STANDARD : 0;
      map->address = psx_mmap == 4 ? psxM + map->pc : NULL;
   }

   lightrec_map[PSX_MAP_BIOS].address          = psxR;
   lightrec_map[PSX_MAP_SCRATCH_PAD].address   = psxH;
   lightrec_map[PSX_MAP_PARALLEL_PORT].address = psxP;

   lightrec_map[PSX_MAP_CODE_BUFFER].address = lightrec_codebuffer;
   lightrec_map[PSX_MAP_CODE_BUFFER].length =
         lightrec_codebuffer ? LIGHTREC_CODEBUFFER_SIZE : 0;

   if (PGXP_GetModes() & (PGXP_MODE_MEMORY | PGXP_MODE_GTE))
   {
      lightrec_map[PSX_MAP_HW_REGISTERS].ops    = cpu_free_capable
         ? &pgxp_hw_regs_ops_free : &pgxp_hw_regs_ops;
      lightrec_map[PSX_MAP_KERNEL_USER_RAM].ops = &pgxp_nonhw_regs_ops;
      lightrec_map[PSX_MAP_BIOS].ops            = &pgxp_nonhw_regs_ops;
      lightrec_map[PSX_MAP_SCRATCH_PAD].ops     = &pgxp_nonhw_regs_ops;
      /* a patch's code builds primitives in patch memory with the game's
       * own drawers: their vertices are tracked there as in RAM */
      lightrec_map[PSX_MAP_PATCH].ops           = &pgxp_nonhw_regs_ops;

      /* Drive PGXP CPU-mode tracking from recompiled code only when CPU
       * mode is actually selected.  pgxp_ops is static and reused across
       * re-inits, so clear the hook when CPU mode is off to keep the fast
       * path after a mode change. */
      pgxp_ops.pgxp_cpu = (PGXP_GetModes() & PGXP_MODE_CPU)
                          ? pgxp_cpu_track : NULL;
      pgxp_ops.pgxp_alu = pgxp_ops.pgxp_cpu ? &pgxp_alu : NULL;
      pgxp_ops.pgxp_mfc2 = (PGXP_GetModes() & PGXP_MODE_GTE) ? PGXP_GTE_MFC2 : NULL;
      pgxp_ops.pgxp_mtc2 = (PGXP_GetModes() & PGXP_MODE_GTE) ? PGXP_GTE_MTC2 : NULL;
      pgxp_ops.pgxp_addu_identity =
            (PGXP_GetModes() & PGXP_MODE_MEMORY) &&
            !(PGXP_GetModes() & PGXP_MODE_CPU)
            ? pgxp_addu_identity_track : NULL;
      pgxp_plain.scratch = PGXP_ConvertAddress(0x1F800000);
      pgxp_plain.patch   = PGXP_ConvertAddress(PSX_PATCH_MEM_BASE);
      pgxp_plain.regs    = CPU_reg;
      pgxp_plain.gte_data = PGXP_GTE_DataReg(0);
      pgxp_plain.gte_ctrl = GTE_ctrl_reg;
      pgxp_plain.ram_entries     = PGXP_MemEntries(0x80000000);
      pgxp_plain.scratch_entries = PGXP_MemEntries(0x1F800000);
      pgxp_plain.entry_changed   = PGXP_MemChanged(&pgxp_plain.changed_shift);
      PGXP_GTE_Rings(&pgxp_plain.sxy, &pgxp_plain.sxy_first,
            &pgxp_plain.rgb, &pgxp_plain.rgb_first);
      pgxp_ops.pgxp_plain = pgxp_ops.pgxp_addu_identity
            && PGXP_RAMWordCount * 4 == MainRAM->size ? &pgxp_plain : NULL;

      cop_ops = &pgxp_ops;
   }
   else
   {
      lightrec_map[PSX_MAP_HW_REGISTERS].ops    = cpu_free_capable
         ? &hw_regs_ops_free : &hw_regs_ops;
      lightrec_map[PSX_MAP_KERNEL_USER_RAM].ops = NULL;
      lightrec_map[PSX_MAP_BIOS].ops            = NULL;
      lightrec_map[PSX_MAP_SCRATCH_PAD].ops     = NULL;
      lightrec_map[PSX_MAP_PATCH].ops           = NULL;

      pgxp_patch_ops.sxy_select = PGXP_PrecisePicture()
         ? patch_manager_sxy_move : NULL;
      cop_ops = (PGXP_GetModes() & PGXP_MODE_PATCH) ? &pgxp_patch_ops : &ops;
   }

   /* with a disc that has patches, the handlers that know free code */
   cop_ops->cop2_op = cpu_free_capable ? cop2_op_free : cop2_op;

#ifdef HAVE_SWITCH_CODE
   cop_ops->code_inv          = switch_code_publish;
   cop_ops->code_write_offset = switch_code_write_offset();
#endif

   /* patch memory's entry, the last, only while it is mapped: without it
    * lightrec is as it was */
   lightrec_state = lightrec_init(name, lightrec_map,
         lightrec_map[PSX_MAP_PATCH].length ? ARRAY_SIZE(lightrec_map)
         : PSX_MAP_PATCH, cop_ops);

   if (!lightrec_state)
   {
      lightrec_regs = NULL;
      psx_dynarec = DYNAREC_DISABLED;
      log_cb(RETRO_LOG_WARN, "Could not initialize Lightrec; using the Beetle interpreter.\n");
      return -1;
   }
   lightrec_regs = lightrec_get_registers(lightrec_state);
   lightrec_cycles = lightrec_cycle_count(lightrec_state);
   lightrec_free   = lightrec_free_flag(lightrec_state);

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
   /* (what follows a section's writes goes with it) */
   if (cpu_keep)
      cpu_keep_complete();
   /* The GTE runs on lightrec's register bank: take it back first */
   GTE_SwitchRegisters(false, lightrec_regs->cp2d);
   CPU_SwitchCP0(NULL);
   lightrec_destroy(lightrec_state);
   lightrec_state = NULL;
   lightrec_regs  = NULL;
   cpu_interpreter_active = true;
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
   if (!cpu_interpreter_active && lightrec_state)
      return (int32_t)lightrec_last_check_cycle_count(lightrec_state);
#endif
   return cpu_last_check_ts;
}

#ifdef HAVE_LIGHTREC
typedef char patch_memory_is_as_long_as_lightrec_has_it[
   LIGHTREC_PATCH_MEM_SIZE == PSX_PATCH_MEM_SIZE ? 1 : -1];
#endif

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
      if (((ICache[i].TV & 0x1FFFFFFF) - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE)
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
