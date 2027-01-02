/******************************************************************************/
/* Mednafen Sony PS1 Emulation Module                                         */
/******************************************************************************/
/* cpu.h:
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

#ifndef __MDFN_PSX_CPU_H
#define __MDFN_PSX_CPU_H

#include <stdint.h>
#include <boolean.h>

#include "../mednafen-types.h"
#include "psx_events.h"
#include "gte.h"

#include "../state.h"


#ifdef HAVE_LIGHTREC
#include <lightrec-config.h>
#include <lightrec.h>

/* 8MB should rarely fill up (4 IPI average for entire 2MB ram), 0 will disable, 1 will fill and clean the buffer quickly, good for finding issues with codebuffer cleanup */
#ifndef LIGHTREC_CODEBUFFER_SIZE
#define LIGHTREC_CODEBUFFER_SIZE 8*1024*1024
#endif

enum DYNAREC {DYNAREC_DISABLED, DYNAREC_EXECUTE, DYNAREC_RUN_INTERPRETER};
#endif

/* FAST_MAP_* enums are in BYTES (8-bit), not in 32-bit units ("words"
 * in MIPS context), but the sizes will always be multiples of 4. */
#define CPU_FAST_MAP_SHIFT 16
#define CPU_FAST_MAP_PSIZE (1U << CPU_FAST_MAP_SHIFT)

/* I-cache line, used by the instruction-cache emulation.
 *
 *   TV  bit 0:    0 = icache enabled ((BIU & 0x800) == 0x800)
 *                 1 = icache disabled (changed in bulk on BIU value
 *                                      changes; preserve elsewhere)
 *   TV  bit 1:    0 = valid, 1 = invalid
 *   TV  bits 4-11: always 0
 *   TV  bits 12-31: tag.
 */
typedef struct
{
   uint32_t TV;
   uint32_t Data;
} CPU_ICache;

/* CP0 register file.  The named-field overlay matches the index
 * order in the Regs[] array, so save-state code can reference
 * either form. */
typedef union
{
   uint32_t Regs[32];
   struct
   {
      uint32_t Unused00;
      uint32_t Unused01;
      uint32_t Unused02;
      uint32_t BPC;        /* RW */
      uint32_t Unused04;
      uint32_t BDA;        /* RW */
      uint32_t TAR;        /* R */
      uint32_t DCIC;       /* RW */
      uint32_t BADA;       /* R */
      uint32_t BDAM;       /* R/W */
      uint32_t Unused0A;
      uint32_t BPCM;       /* R/W */
      uint32_t SR;         /* R/W */
      uint32_t CAUSE;      /* R/W (partial) */
      uint32_t EPC;        /* R */
      uint32_t PRID;       /* R */
   } n;
} CPU_CP0;

/* Per-instance CPU state.  The struct used to be `class PS_CPU`; the
 * conversion to plain C kept the layout but moved former-static class
 * members (next_event_ts, IPCache, BIU, Halted, CP0, cache_buf) to
 * file scope inside cpu.c, and dropped them from the struct.  Only
 * one PS_CPU is ever instantiated, so file-scope statics are
 * semantically identical and fold to BSS. */
typedef struct PS_CPU
{
   /* GPR layout: GPR_full[0..31] = MIPS GPRs, [32]=LO, [33]=HI,
    * [34]=LD_Dummy (the load-delay absorption sink).  Lightrec's
    * u32 regs[34] expects exactly r0..r31, LO, HI - matches the
    * first 34 entries, so &GPR_full[0] can be passed directly to
    * lightrec_restore_registers / _dump_registers with no scratch
    * buffer or memcpy. */
   uint32_t GPR_full[35];

   uint32_t BACKED_PC;
   uint32_t BACKED_new_PC;
   uint8_t  BDBT;

   uint8_t  ReadAbsorb[35]; /* 32 GPRs + LO + HI + LD_Dummy slot. */
   uint8_t  ReadAbsorbWhich;
   uint8_t  ReadFudge;

   uint32_t BACKED_LDWhich;
   uint32_t BACKED_LDValue;
   uint32_t LDAbsorb;

   int32_t gte_ts_done;
   int32_t muldiv_ts_done;

   uint32_t addr_mask[8];

   /* I-cache: 1024 lines (8 bytes each = 8 KB) overlaid as a flat
    * uint32 array for bulk savestate. */
   union
   {
      CPU_ICache ICache[1024];
      uint32_t   ICache_Bulk[2048];
   } ic;

   uintptr_t FastMap[1U << (32 - CPU_FAST_MAP_SHIFT)];
   uint8_t   DummyPage[CPU_FAST_MAP_PSIZE];
} PS_CPU;

/* Field shorthands for direct access in cpu.c. */
#define CPU_GPR(self)      ((self)->GPR_full)
#define CPU_LO(self)       ((self)->GPR_full[32])
#define CPU_HI(self)       ((self)->GPR_full[33])
#define CPU_LD_DUMMY(self) ((self)->GPR_full[34])

/* C-callable surface.
 *
 * CPU_New returns the singleton PS_CPU pointer (PSX_CPU itself).
 * CPU_Destroy tears down lightrec state if any.  There is only one
 * PS_CPU instance ever live; the pointer interface is preserved
 * because libretro.cpp still expresses ownership through it.
 *
 * SetEventNT/GetEventNT are inlined; the rest are out-of-line. */
PS_CPU *CPU_New(void);
void    CPU_Destroy(PS_CPU *self);

void              CPU_SetFastMap(PS_CPU *self, void *region_mem, uint32_t region_address, uint32_t region_size);
void              CPU_SetPatchMemory(PS_CPU *self, void *mem, uint32_t size);
/* The polling loops the interpreter may pass the turns of (cpu.c,
 * "Polling loops"), NULL for none; and the turns passed and the times it
 * did so since last asked */
struct patch_manager_loop;
void              CPU_SetPollLoops(const struct patch_manager_loop *loops, unsigned num);
void              CPU_PollLoopsPassed(unsigned long *turns, unsigned long *passes);
/* (reached through a pointer: the console's own, or with a disc that has
 * patches the one that knows free code, CPU_SetKeepRAM; kept to this
 * library, so the call is one instruction as the function's was) */
#ifndef PSX_ENTRY
#if defined(__GNUC__) && !defined(_WIN32) && !defined(__CYGWIN__)
#define PSX_ENTRY __attribute__((visibility("hidden")))
#else
#define PSX_ENTRY
#endif
#endif
extern PSX_ENTRY int32_t (*CPU_Run)(PS_CPU *self, int32_t timestamp_in);
void              CPU_Power      (PS_CPU *self);
void              CPU_AssertIRQ_method(PS_CPU *self, unsigned which, bool asserted);
void              CPU_SetHalt_method  (PS_CPU *self, bool status);
void              CPU_SetBIU     (PS_CPU *self, uint32_t val);
uint32_t          CPU_GetBIU     (PS_CPU *self);
int               CPU_StateAction(PS_CPU *self, StateMem *sm, const unsigned load, const bool data_only);
/* The next load is of a state the frontend loads all the time: the dynarec's
 * code stays, but for what the caller says has changed (CPU_LightrecClear) */
void              CPU_SetStateKeepsCode(bool keeps);
/* The part of a state that is free code's (CPU_SetFreeRanges,
 * CPU_FreeSection): for a disc that has patches, after CPU_StateAction */
int               CPU_FreeStateAction(StateMem *sm, const unsigned load, const bool data_only);
#ifdef HAVE_LIGHTREC
void              CPU_LightrecClear_method(PS_CPU *self, uint32_t addr, uint32_t size);
#endif

/* SetEventNT / GetEventNT are accessed every memory op in the CPU
 * loop; defined inline so they fold to a load/store on the file-
 * scope cpu_next_event_ts. */
extern int32_t cpu_next_event_ts;

#define CPU_GetEventNT() cpu_next_event_ts
#define CPU_SetEventNT(next_event_ts_arg) (cpu_next_event_ts = (next_event_ts_arg))

/* Timestamp of the running CPU core's last event check. */
int32_t CPU_LastEventCheckTS(void);

#ifdef __cplusplus
extern "C" {
#endif

void CPU_AssertIRQ(unsigned which, bool asserted);
void CPU_SetHalt(bool status);

#ifdef HAVE_LIGHTREC
void CPU_LightrecClear(uint32_t addr, uint32_t size);
#endif

/* The program has nothing to do until something changes: the time to the
 * next event passes without the processor running through it */
void CPU_Idle(void);

/* Free work at the presents to come (PATCH_MANAGER_LATER_PORT). From free
 * code v is the routine, or 0 for none any more. At the
 * start of each present (CPU_LaterPresent) it is run where the program's
 * code next stands with interrupts on and none waiting, in a section
 * opened with 2; the write of v that ends it, 0 for no more or 1 for the
 * next present's too, has the program go on there, its registers as they
 * were and no time gone by */
void CPU_Later(uint32_t v);
void CPU_LaterPresent(void);

/* Words of code at address were changed from outside the machine: what
 * the instruction cache and the recompiler hold of them is dropped */
void CPU_CodeWritten(uint32_t address, uint32_t words);

/* Ranges of code the program's time does not pass in (a Patch Manager
 * patch's own code, in place of or beside the game's): the interpreter
 * runs it without the cycles it would take, without its fetches touching
 * the instruction cache, and with the pipeline's state as it was before
 * the range was entered once it is left. Waits in it pass time only by
 * CPU_Idle (and while the bus is the DMA's). At most CPU_FREE_RANGES; n 0
 * for none. The recompiler runs their blocks interpreted, at no cost. */
#define CPU_FREE_RANGES 4
void CPU_SetFreeRanges(const uint32_t *lo, const uint32_t *len, unsigned n);

/* The word of the game's own that a patch's word at address replaced, or
 * word where it is not a patch's: what an interrupt taken at a patch's
 * word sees of the instruction there (the cause's coprocessor field), as
 * at the game's own. NULL for none; asked only with a disc that has
 * patches, and only as an interrupt is taken */
void CPU_SetGameWord(uint32_t (*game_word)(uint32_t address, uint32_t word));

/* A free section (PATCH_MANAGER_FREE_PORT): from the instruction after
 * the one that opens it to the one that closes it, whatever code runs is
 * run as a free range's is, and no interrupt is taken (none can come: no
 * time passes; one already pending waits for the section's end). For the
 * extra work a patch does by calling the game's own code. mode 0 closes
 * the section, 1 opens one, 2 opens one that puts the console's RAM, the
 * scratchpad and the GTE's registers back as they were when it closes
 * (work whose effects on the game's memory must all go), 3 puts them back
 * now in a section opened with 2 and leaves it open (the next piece of
 * such work starts from the same memory, with no interrupt between).
 * timestamp: the write's */
void CPU_FreeSection(unsigned mode, int32_t timestamp);
/* Storage for the console's RAM a section opened with 2 puts back at its
 * close (2 MiB; NULL for none): given with a disc that has patches */
void CPU_SetKeepRAM(uint8_t *ram);
/* The paths that know free code, or the console's own: on while a patch
 * is in (libretro.c), and never off while free code has something open
 * (CPU_FreeBusy) */
void CPU_SetFreeCapable(bool capable);
bool CPU_FreeBusy(void);
/* A device about to write the console's RAM for free code (the DMA's free
 * transfers): what a section opened with 2 puts back there is kept */
void CPU_KeepRAMWrite(uint32_t address);
/* An external cheat removal also applies to the RAM a free section will
 * restore. Replace the saved bytes only when the whole value matches. */
void CPU_ReplaceKeptRAM(uint32_t address, uint32_t match,
      uint32_t replacement, unsigned length, bool replace_live);

/* The processor is running free code (a free range's or a section's): the
 * GPU and DMA work it starts is free too (gpu.c, dma.c) */
bool CPU_InFree(void);
/* The processor has returned from a run with a disc that has patches, and
 * the devices have not been brought to its end yet */
extern bool CPU_RunLeft;
/* Free code can run at all (a patch in, CPU_SetFreeCapable): what the GPU
 * and DMA do for it is looked at only then */
extern bool cpu_free_capable;

#ifdef __cplusplus
}
#endif

#endif
