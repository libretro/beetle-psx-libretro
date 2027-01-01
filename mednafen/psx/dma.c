/* Mednafen - Multi-system Emulator
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include <stdint.h>

#include "../mednafen-types.h"
#include "../state.h"
#include "../state_helpers.h"

#include <retro_miscellaneous.h>

#include "psx_events.h"
#include "../../osd_message.h"
#include "psx_mem.h"
#include "irq.h"
#include "cpu.h"
#include "../pgxp/pgxp_main.h"
#include "../pgxp/pgxp_gpu.h"
#include "cdc.h"
#include "spu.h"
#include "mdec.h"
#include "gpu.h"
#include "timer.h"
#include "dma.h"
#include "../../pgxp/pgxp_main.h"
#include "../../pgxp/pgxp_mem.h"
#include "../../rhi/rhi_pgxp_depth.h"

/* Notes:

 Channel 4(SPU):
	Write:
		Doesn't seem to work properly with CHCR=0x01000001
		Hung when CHCR=0x11000601

 Channel 6:
	DMA hangs if D28 of CHCR is 0?
	D1 did not have an apparent effect.

*/

enum
{
   CH_MDEC_IN  = 0,
   CH_MDEC_OUT = 1,
   CH_GPU      = 2,
   CH_CDC      = 3,
   CH_SPU      = 4,
   CH_FIVE     = 5,
   CH_OT       = 6
};

extern int32_t EventCycles;
static int32_t DMACycleCounter;

static uint32_t DMAControl;         /* DMA control register */
static uint32_t DMAIntControl;
static uint8_t DMAIntStatus;
static bool IRQOut;                 /* IRQ enable for individual channels */

typedef struct
{
   uint32_t BaseAddr;
   uint32_t BlockControl;
   uint32_t ChanControl;

   uint32_t CurAddr;
   uint16_t WordCounter; 

   int32_t ClockCounter;
} Channel;

static Channel DMACH[7];
/* The GPU's and the ordering table's channels as free code sees them (see
 * "Free DMA" below) */
typedef struct
{
   uint32_t BaseAddr;
   uint32_t BlockControl;
   uint32_t ChanControl;
} FreeChannel;

static FreeChannel DMAFree[7];
/* Rendering hint derived from the current GPU linked list. */
static uint8_t pgxp_empty_ordering_links;
static int32_t lastts;

/* Idle scheduling, see GPU.idle_* in gpu.h: while no channel is started
 * or mid-block, the MDEC is blocked on its FIFOs and the GPU's event is
 * virtual, nothing a DMA update does changes anything but its own
 * exact-over-any-span counters, so the event goes virtual. It comes
 * back whenever the GPU's does, or when a write gives DMA or the MDEC
 * work. Not saved: a loaded state re-phases through ForceEventUpdates(). */
static bool idle_virtual;
/* A disc with patches (DMA_SetFreeCapable) */
static bool dma_free_capable;
/* The event is also virtual while the GPU channel waits at a block or
 * list node for the GPU to drain its FIFO and the GPU still owes drawing
 * time: until that time is paid the GPU runs no command, so the channel
 * reads no word and the updates in between change nothing but DMA's own
 * counters. The first grid point where it could be paid is real again
 * (DMA_GPUStalledAt). Not saved, as idle_virtual. */
static bool dma_gpu_stall;
static bool idle_write_seen;
static uint8_t idle_streak;

static INLINE int32_t CalcNextEvent(int32_t next_event);

static INLINE void RecalcIRQOut(void)
{
   bool irqo = (bool)DMAIntStatus;
   irqo &= (DMAIntControl >> 23) & 1;

   irqo |= (DMAIntControl >> 15) & 1;

   IRQOut = irqo;
   IRQ_Assert(IRQ_DMA, irqo);
}

void DMA_ResetTS(void)
{
   lastts = 0;
}

void DMA_NoteActivity(void)
{
   idle_write_seen = true;
}

static INLINE bool DMA_ChannelsIdle(void)
{
   unsigned ch;

   for(ch = 0; ch < 7; ch++)
   {
      /* Started, or stopped mid-block (the forced-stop kludge keeps
       * transferring the current block). */
      if((DMACH[ch].ChanControl & (1U << 24)) || DMACH[ch].WordCounter)
         return false;
   }

   return true;
}

/* With no channel started an update has nothing for the processor, unless it
 * has the GPU, which it brings up to date, run a command that interrupts or
 * count a timer to where it does: it need not stop for one */
static INLINE void DMA_NoteLazy(void)
{
   PSX_EventLazy(PSX_EVENT_DMA, DMA_ChannelsIdle() && !dma_free_capable
         && !TIMER_DotClockActive() && !GPU_FIFOMayInterrupt(), 0);
}

/* May an update write RAM before the CPU next writes one of DMA's
 * registers: is a channel that transfers to RAM started or mid-block */
bool DMA_MayWriteRAM(void)
{
   unsigned ch;

   for(ch = 0; ch < 7; ch++)
      if(((DMACH[ch].ChanControl & (1U << 24)) || DMACH[ch].WordCounter)
            && !(DMACH[ch].ChanControl & 1))
         return true;

   return false;
}

/* DMA's own per-span bookkeeping: the device clock counter and the
 * channel and MDEC clock budgets, all of which saturate or wrap the
 * same way over one long span as over many short ones. */
static INLINE void DMA_AdvanceCounters(const int32_t timestamp)
{
   int32_t clocks = timestamp - lastts;
   unsigned ch;

   overclock_cpu_span_to_device(&clocks, OVERCLOCK_REM_DMA);
   lastts = timestamp;

   MDEC_Run(clocks);

   for(ch = 0; ch < 7; ch++)
   {
      DMACH[ch].ClockCounter += clocks;
      if(DMACH[ch].ClockCounter > 0)
         DMACH[ch].ClockCounter = 0;
   }

   DMACycleCounter -= clocks;
   while(DMACycleCounter <= 0)
      DMACycleCounter += EventCycles;
}

static INLINE bool DMA_GPUStalledAt(const int32_t at);

int32_t DMA_VirtualAdvance(const int32_t event_time)
{
   int32_t nt;

   DMA_AdvanceCounters(event_time);
   nt = event_time + CalcNextEvent(0x10000000);

   if(dma_gpu_stall && !DMA_GPUStalledAt(nt))
   {
      /* The GPU may run a command at the next point: that one is real,
       * with the GPU's state as the cadence left it at this one. */
      GPU_UpdatePassive(event_time);
      dma_gpu_stall = false;
      PSX_EventVirtual(PSX_EVENT_DMA, false);
   }

   return nt;
}

/* Where the processor must stop for the GPU channel's wait: the grid
 * point whose advance finds the GPU able to run a command at the next
 * one, where the event turns real. The regular cadence would have run
 * the update there at once, and an interrupt it raises is the
 * processor's from there on, not from the stop after it. */
int32_t DMA_StallWake(const int32_t event_time)
{
   int32_t step, d;

   if(!dma_gpu_stall)
      return 0x7FFFFFFF;
   step = CalcNextEvent(0x10000000);
   if(step <= 0)
      return 0x7FFFFFFF;
   d = GPU_DrawPaidTS();
   if(event_time + step < d)
      return event_time + step * ((d - step - event_time + step - 1) / step);
   return event_time;
}

bool DMA_SPUStarted(void)
{
   return (DMACH[4].ChanControl & (1U << 24)) != 0;
}

/* How far apart the virtual events from event_time on are, all of them; 0
 * where not all are the same, or the first comes from no regular update.
 * EventCycles of the device's clocks are whole ones of the processor's or
 * not by the CPU's clock; where they are, what the first span leaves over
 * stays as it is from one to the next. */
int32_t DMA_VirtualRow(const int32_t event_time)
{
   if(!idle_virtual && !dma_gpu_stall)
      return 0;
   if(!psx_overclock_factor)
      return DMACycleCounter == event_time - lastts ? EventCycles : 0;
   {
      const int64_t span = ((int64_t)(event_time - lastts) << OVERCLOCK_SHIFT)
         + psx_overclock_rem[OVERCLOCK_REM_DMA]
         - (int64_t)DMACycleCounter * psx_overclock_factor;
      const int64_t step = (int64_t)EventCycles * psx_overclock_factor;

      if(span < 0 || span >= psx_overclock_factor
            || (step & ((1 << OVERCLOCK_SHIFT) - 1)))
         return 0;
      return (int32_t)(step >> OVERCLOCK_SHIFT);
   }
}

void DMA_VirtualRun(const int32_t last)
{
   DMA_AdvanceCounters(last);
}

static void DMA_WakeVirtualGame(void)
{
   if(!idle_virtual && !dma_gpu_stall)
      return;

   /* The regular cadence updated the GPU at every DMA point it ran. */
   GPU_UpdatePassive(lastts);

   idle_virtual  = false;
   dma_gpu_stall = false;
   DMA_NoteLazy();
   PSX_EventVirtual(PSX_EVENT_DMA, false);
}

/* The GPU as DMA's last event has it, which has gone by unrun */
void DMA_IdleUpdatesGPU(void)
{
   if(idle_virtual)
      GPU_UpdatePassive(lastts);
}

void DMA_WakeIdle(void)
{
   if(idle_virtual)
      DMA_WakeVirtual();
}

/* Free code takes the GPU's free lane: the cadence waiting on the game's
 * GPU is real again first, as everything the free lane's commands may
 * change is the game's lane's once it is back */
void DMA_WakeGPUStall(void)
{
   if(dma_gpu_stall)
      PSX_WakeVirtual(true);
}

void DMA_Power(void)
{
   lastts = 0;
   pgxp_empty_ordering_links = 0;
   idle_virtual = false;
   dma_gpu_stall = false;
   idle_write_seen = false;
   idle_streak = 0;

   memset(DMACH, 0, sizeof(DMACH));
   memset(DMAFree, 0, sizeof(DMAFree));

   DMACycleCounter = EventCycles;

   DMAControl = 0;
   DMAIntControl = 0;
   DMAIntStatus = 0;
   RecalcIRQOut();
}

static INLINE bool ChCan(const unsigned ch, const uint32_t CRModeCache)
{
   /* A channel only moves data while its enable bit (bit 3 of its nibble)
    * is set in DPCR; with it off the transfer stays pending. */
   if(!(DMAControl & (8U << (ch * 4))))
      return false;

   switch(ch)
   {
      case CH_MDEC_IN:
         return(MDEC_DMACanWrite());
      case CH_MDEC_OUT:
         return(MDEC_DMACanRead());
      case CH_GPU: 
         if(CRModeCache & 0x1)
            return(GPU_DMACanWrite());
      case CH_CDC:
      case CH_SPU:
         return(true);
      case CH_FIVE:
         return(false);
      case CH_OT:
         return((bool)(DMACH[ch].ChanControl & (1U << 28)));
   }

   /* should not happen */
   return false;
}

static void RecalcHalt(void)
{
   bool Halt    = false;
   unsigned ch  = 0;
   unsigned tmp = 0;

   for(ch = 0; ch < 7; ch++)
   {
      if(DMACH[ch].ChanControl & (1U << 24))
      {
         if(!(DMACH[ch].ChanControl & (7U << 8)))
         {
            if(DMACH[ch].WordCounter > 0)
            {
               Halt = true;
               break;
            }
         }
      }
   }

#if 0
   if((DMACH[0].WordCounter || (DMACH[0].ChanControl & (1 << 24))) && (DMACH[0].ChanControl & 0x200) /*&& MDEC_DMACanWrite()*/)
      Halt = true;

   if((DMACH[1].WordCounter || (DMACH[1].ChanControl & (1 << 24))) && (DMACH[1].ChanControl & 0x200) && (DMACH[1].WordCounter || MDEC_DMACanRead()))
      Halt = true;

   if((DMACH[2].WordCounter || (DMACH[2].ChanControl & (1 << 24))) && (DMACH[2].ChanControl & 0x200) && ((DMACH[2].ChanControl & 0x1) && (DMACH[2].WordCounter || GPU_DMACanWrite())))
      Halt = true;

   if((DMACH[3].WordCounter || (DMACH[3].ChanControl & (1 << 24))) && !(DMACH[3].ChanControl & 0x100))
      Halt = true;

   if(DMACH[6].WordCounter || (DMACH[6].ChanControl & (1 << 24)))
      Halt = true;
#endif

   /* A GPU block transfer halts the CPU while a block is in flight or
    * one can start: with the channel's DPCR enable bit off none starts,
    * it stays pending and the CPU goes on */
   if((DMACH[CH_GPU].ChanControl & (1U << 24)) &&
      (DMACH[CH_GPU].ChanControl & 0x701) == 0x201 &&
      (DMACH[CH_GPU].WordCounter ||
       ((DMAControl & (8U << (CH_GPU * 4))) && GPU_DMACanWrite())))
      Halt = true;

   if(!Halt && (DMACH[2].ChanControl & (1U << 24)) && ((DMACH[2].ChanControl & 0x700) == 0x200) && ChCan(2, DMACH[2].ChanControl))
   {
      tmp = DMACH[2].BlockControl & 0xFFFF;

      if(tmp > 0)
         tmp--;
   }

   PSX_SetDMACycleSteal(tmp);

   CPU_SetHalt(Halt);
}


static INLINE void ChRW(const unsigned ch, const uint32_t CRModeCache, const uint32_t addr, uint32_t *V, uint32_t *offset)
{
   unsigned extra_cyc_overhead = 0;

   switch(ch)
   {
      case CH_MDEC_IN:
         if(CRModeCache & 0x1)
            MDEC_DMAWrite(*V);
         else
            *V = 0;
         break;

      case CH_MDEC_OUT:
         if(!(CRModeCache & 0x1))
            *V = MDEC_DMARead(offset);
         break;

      case CH_GPU:
         if(CRModeCache & 0x1)
         {
            if(MDFN_UNLIKELY(addr & 0x800000) && PATCH_MEM_HAS(addr))
               GPU_WriteDMAPatch(*V, addr);
            else
               GPU_WriteDMA(*V, addr);
         }
         else
            *V = GPU_ReadDMA();
         break;

      case CH_CDC:
         /* 0x1f801018 affects CDC DMA timing. */
#if 0
         if(CRModeCache & 0x100)		/* For CDC DMA(at least): When this bit is set, DMA controller doesn't appear to hog the (RAM?) bus. */
         {
            if(CRModeCache & 0x00400000)	/* For CDC DMA(at least): When this bit is set, DMA controller appears to get even less bus time(or has a lower priority?) */
            {
               DMACH[ch].ClockCounter -= 44 * 20 / 12;
            }
            else
            {
               DMACH[ch].ClockCounter -= 29 * 20 / 12;
            }
         }
         else
         {
            DMACH[ch].ClockCounter -= 23 * 20 / 12; /* (23 + 1) = 24.  (Though closer to 24.5 or 24.4 on average per tests on a PS1) */
         }
#endif
         if(!(CRModeCache & 0x1))
         {
            extra_cyc_overhead = 8;	/* FIXME: Test. */
            *V = CDC_DMARead();		/* Note: Legend of Mana's opening movie is sensitive to DMA timing, including CDC. */
         }
         break;

      case CH_SPU:
         /* 0x1f801014 affects SPU DMA timing.
          * Wild conjecture about 0x1f801014:
          *
          *  & 0x0000000F
          *  & 0x000001E0  --- Used if (& 0x20000000) == 0?
          *  & 0x00001000  --- Double total bus cycle time if value == 0?
          *  & 0x0f000000  --- (value << 1) 33MHz cycles, bus cycle extension(added to 4?)?
          *  & 0x20000000  ---
          *
          *
          * TODO?: SPU DMA will "complete" much faster if there's a mismatch between the CHCR read/write mode bit and the SPU control register DMA mode.
          *
          *
          * Investigate: SPU DMA doesn't seem to work right if the value written to 0x1F801DAA doesn't have the upper bit set to 1(0x8000) on a PS1. */

         extra_cyc_overhead = 47;	/* Should be closer to 69, average, but actual timing is...complicated. */

         if(CRModeCache & 0x1)
            SPU_WriteDMA(*V);
         else
            *V = SPU_ReadDMA();
         break;

      case CH_FIVE:
         if(!(CRModeCache & 0x1))
            *V = 0;
         break;

      case CH_OT:
         if(DMACH[ch].WordCounter == 1)
            *V = 0xFFFFFF;
         else if(MDFN_UNLIKELY(DMACH[ch].CurAddr & 0x800000))
            /* an ordering table in patch memory links within it */
            *V = (DMACH[ch].CurAddr - 4) & 0xFFFFFF;
         else
            *V = (DMACH[ch].CurAddr - 4) & PSX_RAMMask();
         break;
   }

   /* GROSS APPROXIMATION, shoehorning multiple effects together, TODO separate(especially SPU and CDC) */
   {
      int32_t _crm = (CRModeCache & 0x100) ? 7 : 0;
      DMACH[ch].ClockCounter -= (extra_cyc_overhead > _crm) ? extra_cyc_overhead : _crm;
   }
}

static INLINE void RunChannel(int32_t timestamp, int32_t clocks, int ch)
{
   uint32_t inv_first = 0, inv_count = 0;
#ifdef HAVE_LIGHTREC
   uint32_t inv_min = 0, inv_max = 0;
#endif
   /* Mask out the bits that the DMA controller will modify during the course of operation. */
   uint32_t CRModeCache = DMACH[ch].ChanControl &~(0x11 << 24);
   uint32_t crmodecache = CRModeCache;
   const bool track_pgxp_ordering = ch == CH_GPU && (CRModeCache & 1) &&
         (PGXP_GetModes() & PGXP_DEPTH_BUFFER);

   if (ch == CH_GPU && !track_pgxp_ordering)
      pgxp_empty_ordering_links = 0;

   switch(ch)
   {
      case 0:
         if(MDFN_LIKELY(CRModeCache == 0x00000201))
            crmodecache = 0x00000201;
         break;
      case 1:
         if(MDFN_LIKELY(CRModeCache == 0x00000200))
            crmodecache = 0x00000200;
         break;
      case 2:
         switch (CRModeCache)
         {
            case 0x00000401:
            case 0x00000201:
            case 0x00000200:
               crmodecache = CRModeCache;
               break;
         }
         /* (a channel that is not going to move a word, stopped with its
          * mode left set, has nothing for the GPU) */
         if((CRModeCache & 0x1) && ((DMACH[2].ChanControl & (1U << 24))
                  || DMACH[2].WordCounter))
            GPU_WakeFromIdle(false);  /* no-op unless the event is virtual */
         break;
      case 3:
         switch (CRModeCache)
         {
            case 0x00000000:
            case 0x00000100:
               crmodecache = CRModeCache;
               break;
         }
         break;
      case 4:
         switch (CRModeCache)
         {
            case 0x00000201:
            case 0x00000200:
               crmodecache = CRModeCache;
               break;
         }
         break;
      case 6:
         if(MDFN_LIKELY(CRModeCache == 0x00000002))
            crmodecache = 0x00000002;
         break;
   }

   /*
    * Remember to handle an end condition on the same iteration of the while(DMACH[ch].ClockCounter > 0) loop that caused it,
    * otherwise RecalcHalt() might take the CPU out of a halted state before the end-of-DMA is signaled(especially a problem considering our largeish
    * DMA update timing granularity). */
   if (ch >= 0 && ch <= 6)
   {
      CRModeCache = crmodecache;
      DMACH[ch].ClockCounter += clocks;

      while(MDFN_LIKELY(DMACH[ch].ClockCounter > 0))
      {
         if(DMACH[ch].WordCounter == 0)	/* Begin WordCounter reload. */
         {
            if(!(DMACH[ch].ChanControl & (1 << 24)))	/* Needed for the forced-DMA-stop kludge(see DMA_Write()). */
               break;

            if(!ChCan(ch, CRModeCache))
               break;

            DMACH[ch].CurAddr = DMACH[ch].BaseAddr;

            if(CRModeCache & (1U << 10))
            {
               uint32_t header;

               /* An initial MADR equal to the linked-list end marker
                * means the list is empty: the hardware sees the end
                * marker and completes the transfer without fetching a
                * header from it.  (Games hit this by passing a
                * terminator value as the list head, e.g. DrawOTag on
                * an empty table.)  Without this check the end marker
                * falls through to the bus-error path below, which
                * latches DICR bit15 and holds the DMA IRQ line high
                * permanently, silently killing every future DMA
                * completion interrupt.  In-walk end markers never get
                * here; they're caught by the channel-end check after
                * each block. */
               if(MDFN_UNLIKELY(DMACH[ch].CurAddr == 0xFFFFFF))
               {
                  DMACH[ch].ChanControl &= ~(0x11 << 24);
                  if(DMAIntControl & (1U << (16 + ch)))
                  {
                     DMAIntStatus |= 1U << ch;
                     RecalcIRQOut();
                  }
                  break;
               }

               /* Most of an ordering table is headers alone, one after
                * another: up to the first with words, or the end of the
                * list or of the clocks */
               if(ch == CH_GPU && CRModeCache == 0x00000401
                     && !track_pgxp_ordering)
               {
                  const uint32_t mask = PSX_RAMMask() & ~3u;
                  uint32_t at         = DMACH[ch].CurAddr;
                  int32_t left        = DMACH[ch].ClockCounter;

                  while(!(at & 0x800000) && left > 0)
                  {
                     header = MASMEM_ReadU32(MainRAM, at & mask);
                     if((header >> 24) || header == 0xFFFFFF)
                        break;
                     DMACH[ch].CurAddr = at + 4;
                     at                = header;
                     left             -= 10;
                  }
                  DMACH[ch].BaseAddr     = at;
                  DMACH[ch].ClockCounter = left;
                  if(left <= 0)
                     break;
                  DMACH[ch].CurAddr      = at;
               }

               if(MDFN_UNLIKELY(DMACH[ch].CurAddr & 0x800000))
               {
                  if (PATCH_MEM_HAS(DMACH[ch].CurAddr))
                     header = MASMEM_ReadU32(PatchMem,
                           PATCH_MEM_OFFSET(DMACH[ch].CurAddr));
                  else
                  {
                     DMACH[ch].ChanControl &= ~(0x11 << 24);
                     DMAIntControl |= 0x8000;
                     RecalcIRQOut();
                     break;
                  }
               }
               else
                  header = MASMEM_ReadU32(MainRAM, DMACH[ch].CurAddr & (PSX_RAMMask() & ~3u));
               if (track_pgxp_ordering &&
                   rhi_pgxp_depth_ordering_boundary(&pgxp_empty_ordering_links,
                         DMACH[ch].CurAddr, header))
                  GPU_BeginPGXPDepthGroup();
               DMACH[ch].CurAddr = (DMACH[ch].CurAddr + 4) & 0xFFFFFF;

               DMACH[ch].WordCounter = header >> 24;
               DMACH[ch].BaseAddr = header & 0xFFFFFF;

               /* A patch's own list in patch memory takes none of the
                * console's time (patch_manager.h): its headers cost nothing */
               if(MDFN_UNLIKELY(PATCH_MEM_HAS(DMACH[ch].CurAddr - 4)))
                  ;
               else if(DMACH[ch].WordCounter)
                  DMACH[ch].ClockCounter -= 15;
               else
                  DMACH[ch].ClockCounter -= 10;

               /* 3 cheers for gluten-free spaghetticode(necessary because the
                * newly-loaded WordCounter might be 0, and we actually want 0 to
                * mean 0 and not 65536 in this context)! */
               goto SkipPayloadStuff;
            }
            else
            {
               DMACH[ch].WordCounter = DMACH[ch].BlockControl & 0xFFFF;

               if(CRModeCache & (1U << 9))
               {
                  if(ch == 2)	/* Technically should apply to all channels, but since we don't implement CPU read penalties for channels other than 2 yet, it's like this to avoid making DMA longer than what games can handle. */
                     DMACH[ch].ClockCounter -= 7;

                  DMACH[ch].BlockControl = (DMACH[ch].BlockControl & 0xFFFF) | ((DMACH[ch].BlockControl - (1U << 16)) & 0xFFFF0000);
               }
            }
         }	/* End WordCounter reload. */
         else if(CRModeCache & 0x100) /* BLARGH BLARGH FISHWHALE */
         {
            DMACH[ch].CurAddr = DMACH[ch].BaseAddr;
            DMACH[ch].WordCounter = DMACH[ch].BlockControl & 0xFFFF;
         }

         /* Or as many words of it at once as nothing comes between: each is
          * a clock, of those that are left */
         if((ch == CH_GPU || ch == CH_MDEC_IN || ch == CH_MDEC_OUT)
               && !(CRModeCache & 0x102) && !(DMACH[ch].CurAddr & 0x800003)
               && DMACH[ch].ClockCounter > 1 && DMACH[ch].WordCounter > 1)
         {
            const uint32_t addr = DMACH[ch].CurAddr;
            const uint32_t at   = addr & PSX_RAMMask();
            uint32_t n          = DMACH[ch].WordCounter;
            uint32_t done       = 0;

            if(n > (uint32_t)DMACH[ch].ClockCounter)
               n = DMACH[ch].ClockCounter;
            if(n > (PSX_RAMMask() + 1 - at) >> 2)
               n = (PSX_RAMMask() + 1 - at) >> 2;

            if(ch == CH_GPU)
            {
               if(CRModeCache & 0x1)
                  done = GPU_WriteDMAWords((const uint32_t*)&MainRAM->data8[at], n);
               else
               {
                  done = GPU_ReadDMAWords((uint32_t*)&MainRAM->data8[at], n);
                  if(done)
                  {
                     if(!inv_count)
                        inv_first = at;
#ifdef HAVE_LIGHTREC
                     if(!inv_count || at < inv_min)
                        inv_min = at;
                     if(!inv_count || at + ((done - 1) << 2) > inv_max)
                        inv_max = at + ((done - 1) << 2);
#endif
                     inv_count += done;
                  }
               }
            }
            else if(ch == CH_MDEC_IN)
            {
               if(CRModeCache & 0x1)
                  done = MDEC_DMAWriteWords((const uint32_t*)&MainRAM->data8[at], n);
            }
            else if(!(CRModeCache & 0x1) && !PGXP_enabled())
            {
               uint32_t first = 0, last = 0;

               done = MDEC_DMAReadWords((uint32_t*)MainRAM->data8,
                     PSX_RAMMask() & ~3u, addr, n, &first, &last);
#ifdef HAVE_LIGHTREC
               if(done)
               {
                  if(!inv_count || first < inv_min)
                     inv_min = first;
                  if(!inv_count || last > inv_max)
                     inv_max = last;
               }
#endif
               inv_count += done;
            }

            if(done)
            {
               DMACH[ch].CurAddr       = (addr + (done << 2)) & 0xFFFFFF;
               DMACH[ch].WordCounter  -= done;
               DMACH[ch].ClockCounter -= done;
               goto SkipPayloadStuff;
            }
         }

         /* An ordering table's links, all but the last: each entry has the
          * address of the one before it, a clock each */
         if(ch == CH_OT && CRModeCache == 0x00000002
               && !(DMACH[ch].CurAddr & 0x800003))
         {
            const uint32_t at = DMACH[ch].CurAddr & PSX_RAMMask();
            uint32_t n        = DMACH[ch].WordCounter - 1u;

            if(n > (uint32_t)DMACH[ch].ClockCounter)
               n = DMACH[ch].ClockCounter;
            if(n > at >> 2)
               n = at >> 2;
            if(n)
            {
               const uint32_t low = at - ((n - 1) << 2);
               uint32_t i;

               for(i = 0; i < n; i++)
                  MASMEM_WriteU32(MainRAM, low + (i << 2), low + (i << 2) - 4);
               if(!inv_count)
                  inv_first = at;
#ifdef HAVE_LIGHTREC
               if(!inv_count || low < inv_min)
                  inv_min = low;
               if(!inv_count || at > inv_max)
                  inv_max = at;
#endif
               inv_count              += n;
               DMACH[ch].CurAddr      -= n << 2;
               DMACH[ch].WordCounter  -= n;
               DMACH[ch].ClockCounter -= n;
               continue;
            }
         }

         /* Do the payload read/write */
         {
            uint32_t vtmp;
            uint32_t voffs = 0;
            /* nor do its words */
            const int32_t patch_clock = (MDFN_UNLIKELY(DMACH[ch].CurAddr & 0x800000)
                  && PATCH_MEM_HAS(DMACH[ch].CurAddr)) ? DMACH[ch].ClockCounter : INT32_MIN;

            if(MDFN_UNLIKELY(DMACH[ch].CurAddr & 0x800000)
                  && !PATCH_MEM_HAS(DMACH[ch].CurAddr))
            {
               DMACH[ch].ChanControl &= ~(0x11 << 24);
               DMAIntControl |= 0x8000;
               RecalcIRQOut();
               break;
            }

            if(CRModeCache & 0x1)
            {
               if(MDFN_UNLIKELY(DMACH[ch].CurAddr & 0x800000))
                  vtmp = MASMEM_ReadU32(PatchMem,
                        PATCH_MEM_OFFSET(DMACH[ch].CurAddr) & ~3u);
               else
                  vtmp = MASMEM_ReadU32(MainRAM, DMACH[ch].CurAddr & (PSX_RAMMask() & ~3u));
            }

			/*iCB: Pass address of memory for GPU */
            ChRW(ch, CRModeCache, DMACH[ch].CurAddr, &vtmp, &voffs);

            if(!(CRModeCache & 0x1) && MDFN_UNLIKELY(DMACH[ch].CurAddr & 0x800000))
            {
               /* Patch memory: lightrec is told through CPU_CodeWritten
                * (the RAM invalidation range below is RAM-only). */
               uint32_t paddr = PATCH_MEM_OFFSET(DMACH[ch].CurAddr + (voffs << 2)) & ~3u;
               MASMEM_WriteU32(PatchMem, paddr, vtmp);
               CPU_CodeWritten(PSX_PATCH_MEM_BASE + paddr, 1);
            }
            else if(!(CRModeCache & 0x1))
            {
               uint32_t waddr = (DMACH[ch].CurAddr + (voffs << 2)) & (PSX_RAMMask() & ~3u);
               MASMEM_WriteU32(MainRAM, waddr, vtmp);
               if(!inv_count)
                  inv_first = waddr;
               /* MDEC output scatters words within a macroblock. Retire only
                * each actual destination; contiguous channels are batched. */
               if(ch == CH_MDEC_OUT && PGXP_enabled())
                  PGXP_InvalidateRAMWord(waddr);
#ifdef HAVE_LIGHTREC
               if(!inv_count)
               {
                  inv_min = waddr;
                  inv_max = waddr;
               }
               else
               {
                  if(waddr < inv_min)
                     inv_min = waddr;
                  if(waddr > inv_max)
                     inv_max = waddr;
               }
#endif
               inv_count++;
            }
            if(patch_clock != INT32_MIN)
               DMACH[ch].ClockCounter = patch_clock + 1;
         }

         if(CRModeCache & 0x2)
            DMACH[ch].CurAddr = (DMACH[ch].CurAddr - 4) & 0xFFFFFF;
         else
            DMACH[ch].CurAddr = (DMACH[ch].CurAddr + 4) & 0xFFFFFF;

         DMACH[ch].WordCounter--;
         DMACH[ch].ClockCounter--;

SkipPayloadStuff: ;

                  if(CRModeCache & 0x100) /* BLARGH BLARGH WHALEFISH */
                  {
                     DMACH[ch].BaseAddr = DMACH[ch].CurAddr;
                     DMACH[ch].BlockControl = (DMACH[ch].BlockControl & 0xFFFF0000) | DMACH[ch].WordCounter;
                  }

                  /*
                   * Handle channel end condition:
                   * */
                  if(DMACH[ch].WordCounter == 0)
                  {
                     bool ChannelEndTC = false;

                     if(!(DMACH[ch].ChanControl & (1 << 24)))	/* Needed for the forced-DMA-stop kludge(see DMA_Write()). */
                        break;

                     switch((CRModeCache >> 9) & 0x3)
                     {
                        case 0x0:
                           ChannelEndTC = true;
                           break;

                        case 0x1:
                           DMACH[ch].BaseAddr = DMACH[ch].CurAddr;
                           if((DMACH[ch].BlockControl >> 16) == 0)
                              ChannelEndTC = true;
                           break;

                        case 0x2:
                        case 0x3:	/* Not sure about 0x3. */
                           if(DMACH[ch].BaseAddr == 0xFFFFFF)
                              ChannelEndTC = true;
                           break;
                     }

                     if(ChannelEndTC)
                     {
                        DMACH[ch].ChanControl &= ~(0x11 << 24);
                        if(DMAIntControl & (1U << (16 + ch)))
                        {
                           DMAIntStatus |= 1U << ch;
                           RecalcIRQOut();
                        }
                        break;
                     }
                  }
      }

      if(DMACH[ch].ClockCounter > 0)
         DMACH[ch].ClockCounter = 0;
   }

   if(inv_count && ch != CH_MDEC_OUT && PGXP_enabled())
      PGXP_InvalidateRAM(inv_first, inv_count, (CRModeCache & 0x2) != 0);

#ifdef HAVE_LIGHTREC
   /* Invalidate the whole written range in one call once the transfer
    * slice is done. Doing it per-word leaves a window where a block
    * overlapping the range can be fetched and re-validated against
    * half-written code, and per-word invalidation never clears the
    * entry-point LUT slot of blocks that start before the written
    * range. */
   if(inv_count)
      CPU_LightrecClear(inv_min, ((inv_max - inv_min) >> 2) + 1);
#endif
}


/* ---- Free DMA ---------------------------------------------------------
 *
 * The GPU's channel and the ordering table's, as free code (CPU_InFree: a
 * Patch Manager patch's own, or a free section) sees them: registers of
 * their own, a transfer started there run to its end at once, on the
 * GPU's free lane (gpu.c), with no time, no halt of the processor and no
 * interrupt. The game's channels, the control and interrupt registers
 * (which free code reads as they are, and whose writes it makes go
 * nowhere) and everything the game's transfers do are left as they were.
 * Other channels free code uses are the game's, as any program's. */

static INLINE bool DMA_FreeChannel(unsigned ch)
{
   return ch == CH_GPU || ch == CH_OT;
}

/* A word of the console's RAM or of patch memory, as the bus has them */
static INLINE uint32_t dma_free_read(uint32_t addr)
{
   if (PATCH_MEM_HAS(addr))
      return MASMEM_ReadU32(PatchMem, PATCH_MEM_OFFSET(addr) & ~3u);
   return MASMEM_ReadU32(MainRAM, addr & 0x1FFFFC);
}

/* n words from there on where they lie, if they lie one after another as
 * the processor has them */
static INLINE const uint32_t *dma_free_lend(uint32_t addr, uint32_t n)
{
#ifndef MSB_FIRST
   if (!n || (addr & 3))
      return NULL;
   if (PATCH_MEM_HAS(addr))
      return PATCH_MEM_HAS(addr + (n - 1) * 4)
         ? (const uint32_t *)&PatchMem->data8[PATCH_MEM_OFFSET(addr)] : NULL;
   addr &= 0x1FFFFC;
   if (addr + n * 4 <= 0x200000)
      return (const uint32_t *)&MainRAM->data8[addr];
#endif
   return NULL;
}

static INLINE void dma_free_write(uint32_t addr, uint32_t v,
      uint32_t *inv_min, uint32_t *inv_max)
{
   if (PATCH_MEM_HAS(addr))
   {
      uint32_t paddr = PATCH_MEM_OFFSET(addr) & ~3u;
      MASMEM_WriteU32(PatchMem, paddr, v);
      CPU_CodeWritten(PSX_PATCH_MEM_BASE + paddr, 1);
      return;
   }
   addr &= 0x1FFFFC;
   CPU_KeepRAMWrite(addr);
   MASMEM_WriteU32(MainRAM, addr, v);
   if (addr < *inv_min)
      *inv_min = addr;
   if (addr > *inv_max)
      *inv_max = addr;
}

/* A linked list's end: the marker's bit, outside patch memory */
static INLINE bool dma_free_list_end(uint32_t at)
{
   return (at & 0x800000) && !PATCH_MEM_HAS(at);
}

static void DMA_FreeRun(unsigned ch)
{
   FreeChannel *c    = &DMAFree[ch];
   const uint32_t cc = c->ChanControl;
   uint32_t addr     = c->BaseAddr & 0xFFFFFC;
   uint32_t words    = c->BlockControl & 0xFFFF;
   uint32_t inv_min  = 0x1FFFFC, inv_max = 0;
   uint32_t i;

   if (!words)
      words = 0x10000;

   if (ch == CH_OT)
   {
      /* the table's links, from its last entry back to its first (links
       * keep 24 bits, as the game's channel's do) */
      for (i = 0; i < words; i++)
      {
         uint32_t v = (i == words - 1) ? 0xFFFFFF : ((addr - 4) & 0xFFFFFF);
         dma_free_write(addr, v, &inv_min, &inv_max);
         addr = (addr - 4) & 0xFFFFFC;
      }
      c->BaseAddr = addr;
   }
   else if ((cc & 0x700) == 0x400)
   {
      /* a linked list, packet by packet, to its end marker */
      uint32_t at = c->BaseAddr & 0xFFFFFF;
      uint32_t packets;

      for (packets = 0; !dma_free_list_end(at) && packets < 0x100000;
            packets++)
      {
         uint32_t header = dma_free_read(at);
         uint32_t n      = header >> 24;
         uint32_t w      = (at + 4) & 0xFFFFFF;
         const uint32_t *lent = dma_free_lend(w, n);

         if (lent)
         {
            if (cc & 0x1)
               GPU_WriteDMAFreePacket(lent, n, w);
            n = 0;
         }
         for (i = 0; i < n; i++, w = (w + 4) & 0xFFFFFF)
            if (cc & 0x1)
               GPU_WriteDMAFree(dma_free_read(w), w);
         at = header & 0xFFFFFF;
      }
      c->BaseAddr = 0xFFFFFF;
   }
   else
   {
      /* a burst, or blocks of words */
      const uint32_t step = (cc & 0x2) ? (uint32_t)-4 : 4u;

      if ((cc & 0x700) == 0x200)
      {
         uint32_t blocks = c->BlockControl >> 16;
         words = (c->BlockControl & 0xFFFF) * (blocks ? blocks : 0x10000);
         c->BlockControl &= 0xFFFF;
      }
      for (i = 0; i < words; i++)
      {
         if (cc & 0x1)
            GPU_WriteDMAFree(dma_free_read(addr), addr);
         else
            dma_free_write(addr, GPU_ReadDMAFree(), &inv_min, &inv_max);
         addr = (addr + step) & 0xFFFFFC;
      }
      c->BaseAddr = addr;
   }

   c->ChanControl &= ~(0x11U << 24);

#ifdef HAVE_LIGHTREC
   if (inv_min <= inv_max)
      CPU_LightrecClear(inv_min, ((inv_max - inv_min) >> 2) + 1);
#endif
}

/* A write of free code's: true where it is handled here */
static bool DMA_FreeWrite(uint32_t A, uint32_t V)
{
   const unsigned ch = (A & 0x7F) >> 4;

   if (ch == 7)
      return true;
   if (!DMA_FreeChannel(ch))
      return false;
   V <<= (A & 3) * 8;
   switch (A & 0xC)
   {
      case 0x0:
         DMAFree[ch].BaseAddr = V & 0xFFFFFF;
         break;
      case 0x4:
         DMAFree[ch].BlockControl = V;
         break;
      default:
         DMAFree[ch].ChanControl = (ch == CH_OT) ? ((V & 0x51000000) | 0x2)
            : (V & 0x71770703);
         if (V & (1U << 24))
         {
            if (ch == 2 && (V & (1U << 10))
                  && (PGXP_GetModes() & PGXP_MODE_PATCH))
               PGXP_PictureEnd();
            DMA_FreeRun(ch);
         }
         break;
   }
   return true;
}

bool DMA_GPUBusy(void)
{
   return (DMACH[CH_GPU].ChanControl & (1U << 24)) || DMACH[CH_GPU].WordCounter;
}

static INLINE int32_t CalcNextEvent(int32_t next_event)
{
   if(DMACycleCounter < next_event)
      next_event = DMACycleCounter;

   overclock_device_to_cpu(&next_event);

   return(next_event);
}

/* Whether an update at the grid point at 'at' would find the GPU channel
 * waiting at a block or list node with the GPU unable to run a command
 * by then, and nothing else for the update to do. Then the update reads
 * no word and changes nothing the program can see: DICR and the IRQ line
 * stay, no halt comes, the GPU's skipped passive updates are exact over
 * any span while its drawing time is owed, and its dot clocks feed no
 * timer. With patches the GPU is the game's lane meanwhile (the free one
 * wakes it: DMA_WakeGPUStall), and the console's own time keeps the
 * regular cadence. */
static INLINE bool DMA_GPUStalledAt(const int32_t at)
{
   unsigned ch;
   const uint32_t cc = DMACH[CH_GPU].ChanControl;

   if(GPU_StockTime() || TIMER_DotClockActive() || GPU_FreeLane())
      return false;

   if(!(cc & (1U << 24)) || !(cc & 0x1) || !(cc & 0x600)
         || DMACH[CH_GPU].WordCounter || ChCan(CH_GPU, cc))
      return false;

   for(ch = 0; ch < 7; ch++)
   {
      if(ch == CH_GPU)
         continue;
      if((DMACH[ch].ChanControl & (1U << 24)) || DMACH[ch].WordCounter)
         return false;
   }

   return MDEC_IsBlocked() && GPU_DrawOwedAt(at);
}

static int32_t DMA_UpdateInt(const int32_t timestamp, bool from_event)
{
   int32_t clocks, i;
   /*   uint32_t dc = (DMAControl >> (ch * 4)) & 0xF; */
   clocks = timestamp - lastts;

   overclock_cpu_span_to_device(&clocks, OVERCLOCK_REM_DMA);

   lastts = timestamp;

   GPU_UpdatePassive(timestamp);
   MDEC_Run(clocks);

   for (i = 0; i < 7; i++)
   {
      /* A channel neither started nor in the middle of a block moves no
       * word: of its run only its clock counter's step is left, which
       * the run caps at 0 */
      if (!(DMACH[i].ChanControl & (1U << 24)) && !DMACH[i].WordCounter)
      {
         const int32_t c = DMACH[i].ClockCounter + clocks;
         DMACH[i].ClockCounter = c > 0 ? 0 : c;
         continue;
      }
      RunChannel(timestamp, clocks, i);
   }

   DMACycleCounter -= clocks;
   while(DMACycleCounter <= 0)
      DMACycleCounter += EventCycles;

   RecalcHalt();

   if(from_event)
   {
      if(psx_events_rephase)
      {
         idle_write_seen = false;
         idle_streak = 0;
      }
      else if(idle_write_seen)
      {
         idle_write_seen = false;
         idle_streak = 0;
      }
      else if(idle_streak < 2)
         idle_streak++;

      if(idle_virtual || dma_gpu_stall)
      {
         /* A real update while the event was virtual (ForceEventUpdates
          * at a frame edge or a state load): real from here. */
         idle_virtual  = false;
         dma_gpu_stall = false;
         PSX_EventVirtual(PSX_EVENT_DMA, false);
      }
      DMA_NoteLazy();

      if(idle_streak >= 2 && GPU_EventVirtual() && DMA_ChannelsIdle()
         && MDEC_IsBlocked())
      {
         idle_virtual = true;
         PSX_EventVirtual(PSX_EVENT_DMA, true);
      }
      else
      {
         const int32_t nt = timestamp + CalcNextEvent(0x10000000);

         if(DMA_GPUStalledAt(nt))
         {
            dma_gpu_stall = true;
            PSX_EventVirtual(PSX_EVENT_DMA, true);
         }
         return nt;
      }
   }

   return (timestamp + CalcNextEvent(0x10000000));
}

static int32_t DMA_UpdateGame(const int32_t timestamp)
{
   return DMA_UpdateInt(timestamp, true);
}

static void DMA_WriteGame(const int32_t timestamp, uint32_t A, uint32_t V)
{
   bool will_set_event = false;
   int ch = (A & 0x7F) >> 4;

   /* FIXME if we ever have "accurate" bus emulation */
   V <<= (A & 3) * 8;

   DMA_NoteActivity();
   if(PSX_AnyEventVirtual())
      PSX_WakeVirtual(true);

   DMA_UpdateInt(timestamp, false);

   switch(A & 0xC)
   {
      case 0x0:
         if (ch == 7)
         {
            DMAControl = V;
            RecalcHalt();
         }
         else
         {
            DMACH[ch].BaseAddr = V & 0xFFFFFF;
            will_set_event = true;
         }
         break;

      case 0x4: 
         if (ch == 7)
         {
            DMAIntControl = V & 0x00ff803f;
            DMAIntStatus &= ~(V >> 24);

            RecalcIRQOut();
         }
         else
         {
            DMACH[ch].BlockControl = V;
            will_set_event = true;
         }
         break;
      case 0xC:
      case 0x8: 
         if (ch != 7)
         {
            uint32_t OldCC = DMACH[ch].ChanControl;

            /*printf("CHCR: %u, %08x --- 0x%08x\n", ch, V, DMACH[ch].BlockControl);
             *
             * Kludge for DMA timing granularity and other issues.  Needs to occur before setting all bits of ChanControl to the new value, to accommodate the
             * case of a game cancelling DMA and changing the type of DMA(read/write, etc.) at the same time.
             * */
            /* A restart (1->1) is the same granularity artifact as a stop:
             * on hardware the previous transfer finished long before the CPU
             * could reach CHCR again, so the block still in flight is drained
             * here under the old mode before the new control word is latched,
             * rather than left to run under the new one or dropped mid-packet.
             * The game has already written the new MADR/BCR; the chopping
             * path's per-word bookkeeping would overwrite them during the
             * drain, so they are held across it. */
            if(OldCC & (1 << 24))
            {
               uint32_t NewBaseAddr     = DMACH[ch].BaseAddr;
               uint32_t NewBlockControl = DMACH[ch].BlockControl;

               DMACH[ch].ChanControl &= ~(1 << 24);	/* Clear bit before RunChannel(), so it will only finish the block it's on at most. */
               RunChannel(timestamp, 128 * 16, ch);
               DMACH[ch].WordCounter = 0;

               if(V & (1 << 24))
               {
                  DMACH[ch].BaseAddr     = NewBaseAddr;
                  DMACH[ch].BlockControl = NewBlockControl;
               }

#if 0	/* TODO(maybe, need to work out worst-case performance for abnormally/brokenly large block sizes) */
               DMACH[ch].ClockCounter = (1 << 30);
               RunChannel(timestamp, 1, ch);
               DMACH[ch].ClockCounter = 0;
               osd_message(3, RETRO_LOG_ERROR,
                     RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION_ALT,
                     "[DMA] Forced stop for channel %d", ch);
#endif
            }

            if(ch == CH_GPU)
               pgxp_empty_ordering_links = 0;

            if(ch == 6)
               DMACH[ch].ChanControl = (V & 0x51000000) | 0x2;
            else
               DMACH[ch].ChanControl = V & 0x71770703;

            if(V & (1 << 24))
            {
               DMACH[ch].WordCounter = 0;
               DMACH[ch].ClockCounter = 0;

               /* A linked list to the GPU: a picture's end for
                * Geometry Correction (Internal) */
               if (ch == 2 && (V & (1U << 10))
                     && (PGXP_GetModes() & PGXP_MODE_PATCH))
                  PGXP_PictureEnd();

               /*
                * Viewpoint starts a short MEM->GPU LL DMA and apparently has race conditions that can cause a crash if it doesn't finish almost immediately(
                * or at least very quickly, which the current DMA granularity has issues with, so run the channel ahead a bit to take of this issue and potentially
                * games with similar issues).
                *
                * Though, Viewpoint isn't exactly a good game, so maybe we shouldn't bother? ;)
                *
                * Also, it's needed for RecalcHalt() to work with some semblance of workiness.
                * */
               RunChannel(timestamp, EventCycles/2, ch);
            }

            RecalcHalt();
            will_set_event = true;
            break;
         }
      default:
         break;
   }

   DMA_NoteLazy();
   if (will_set_event)
      PSX_SetEventNT(PSX_EVENT_DMA, timestamp + CalcNextEvent(0x10000000));
}

static void DMA_WriteFree(const int32_t timestamp, uint32_t A, uint32_t V)
{
   if (CPU_InFree() && DMA_FreeWrite(A, V))
      return;
   /* the game's transfers go by the GPU's lane of the game's */
   GPU_GameTime(timestamp);
   DMA_WriteGame(timestamp, A, V);
}

static int32_t DMA_UpdateLanes(const int32_t timestamp)
{
   int32_t *carry = GPU_StockDMACarry();

   /* The update that brings the devices to a run's end. With the
    * console's time kept a run ends where the scan's frame does, which is
    * no moment of the console's: the channels do no work there, and the
    * clocks they are owed go to the next update. (Where the console's own
    * run ends they have just been brought there: PSX_StockFrameEnd) */
   if (MDFN_UNLIKELY(CPU_RunLeft))
   {
      CPU_RunLeft = false;
      if (GPU_StockTime())
      {
         int32_t left;
         *carry += timestamp - lastts;
         lastts  = timestamp;
         left    = CalcNextEvent(0x10000000) - *carry;
         return timestamp + (left < 1 ? 1 : left);
      }
   }
   if (*carry)
   {
      lastts -= *carry;
      *carry  = 0;
   }
   GPU_GameTime(timestamp);
   return DMA_UpdateInt(timestamp, true);
}

static void DMA_WakeVirtualLanes(void)
{
   GPU_LaneGame();
   DMA_WakeVirtualGame();
}

static uint32_t DMA_ReadGame(const int32_t timestamp, uint32_t A)
{
   
   int ch = (A & 0x7F) >> 4;
   uint32_t ret = 0;

   switch(A & 0xC)
   {
      case 0x0:
         if (ch == 7)
            ret = DMAControl;
         else
            ret = DMACH[ch].BaseAddr;
         break;
      case 0x4:
         if (ch == 7)
            ret = DMAIntControl | (DMAIntStatus << 24) | (IRQOut << 31);
         else
            ret = DMACH[ch].BlockControl;
         break;
      case 0xC:
      case 0x8:
         if (ch != 7)
         {
            ret = DMACH[ch].ChanControl;
            break;
         }
      default:
         break;
   }

   return (ret >> ((A & 3) * 8));
}

static uint32_t DMA_ReadFree(const int32_t timestamp, uint32_t A)
{
   const int ch = (A & 0x7F) >> 4;

   if (CPU_InFree() && ch != 7 && DMA_FreeChannel(ch))
   {
      uint32_t ret;
      switch(A & 0xC)
      {
         case 0x0: ret = DMAFree[ch].BaseAddr;     break;
         case 0x4: ret = DMAFree[ch].BlockControl; break;
         default:  ret = DMAFree[ch].ChanControl;  break;
      }
      return (ret >> ((A & 3) * 8));
   }
   return DMA_ReadGame(timestamp, A);
}

/* The DMA as the processor and the events reach it: the console's own,
 * and with a disc that has patches (free code can run: cpu.h) the entries
 * that look for it first and put the GPU's lane of the game's in for the
 * game's transfers. Chosen here, once, so that without such a disc
 * nothing looks */
void     (*DMA_Write)(const int32_t timestamp, uint32_t A, uint32_t V) = DMA_WriteGame;
uint32_t (*DMA_Read)(const int32_t timestamp, uint32_t A) = DMA_ReadGame;
int32_t  (*DMA_Update)(const int32_t timestamp) = DMA_UpdateGame;
void     (*DMA_WakeVirtual)(void) = DMA_WakeVirtualGame;

void DMA_SetFreeCapable(bool capable)
{
   dma_free_capable = capable;
   DMA_Write       = capable ? DMA_WriteFree : DMA_WriteGame;
   DMA_Read        = capable ? DMA_ReadFree : DMA_ReadGame;
   DMA_Update      = capable ? DMA_UpdateLanes : DMA_UpdateGame;
   DMA_WakeVirtual = capable ? DMA_WakeVirtualLanes : DMA_WakeVirtualGame;
}

#define SFDMACH(n)	SFVARN(DMACH[n].BaseAddr, #n "BaseAddr"),		\
			SFVARN(DMACH[n].BlockControl, #n "BlockControl"),	\
			SFVARN(DMACH[n].ChanControl, #n "ChanControl"),		\
			SFVARN(DMACH[n].CurAddr, #n "CurAddr"),			\
			SFVARN(DMACH[n].WordCounter, #n "WordCounter"),		\
			SFVARN(DMACH[n].ClockCounter, #n "ClockCounter")

int DMA_StateAction(StateMem *sm, int load, int data_only)
{
   static SFORMAT StateRegs[] =
   {
      SFVAR(DMACycleCounter),
      SFVAR(DMAControl),
      SFVAR(DMAIntControl),
      SFVAR(DMAIntStatus),
      SFVAR(IRQOut),


      SFDMACH(0),
      SFDMACH(1),
      SFDMACH(2),
      SFDMACH(3),
      SFDMACH(4),
      SFDMACH(5),
      SFDMACH(6),

      SFEND
   };

   int ret = MDFNSS_StateAction(sm, load, data_only, StateRegs, "DMA");

   if (load && ret)
      pgxp_empty_ordering_links = 0;

   if(load)
      PSX_EventLazy(PSX_EVENT_DMA, false, 0);
   if(load && (idle_virtual || dma_gpu_stall))
   {
      idle_virtual  = false;
      dma_gpu_stall = false;
      PSX_EventVirtual(PSX_EVENT_DMA, false);
   }

   return(ret);
}
