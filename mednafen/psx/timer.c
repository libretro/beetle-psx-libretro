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

#include "irq.h"
#include "psx_events.h"
#include "timer.h"
#include "gpu.h"

/*
 Notes(some of it may be incomplete or wrong in subtle ways)

 Control bits:
    Lower 3 bits of mode, for timer0, as those for timer1 with the horizontal blank, which is all of a line outside of the display's
    range (GP1(06h)), not its sync alone: 544 system clocks at 320 pixels (ps1-tests, timers).
    Lower 3 bits of mode, for timer1(when mode is | 0x100):
        0x1 = don't count while in vblank(except that the first count while in vblank does go through)
        0x3 = vblank going inactive triggers timer reset, then some interesting behavior where counting again is delayed...
        0x5 = vblank going inactive triggers timer reset, and only count within vblank.
        0x7 = Wait until vblank goes active then inactive, then start counting?
    For timer2:
        0x1, 0x7 = timer stopped
        0x3, 0x5 = counts freely(nugget, tests/timers/timers)

    Target match counter reset enable 0x008
    Target match IRQ enable       0x010
    Overflow IRQ enable       0x020
    IRQ evaluation auto-reset     0x040
    Toggle 0x400 at each IRQ instead of pulsing it 0x080
    Clock selection           0x100 (timer 0 and 1 only)
    Divide by 8               0x200 (timer 2 only)

 Counter:
    Reset to 0 on writes to the mode/status register.

 Status flags:
    IRQ line, active low      0x0400
        Set on writes to the mode/status and count registers. Low for two cycles at an IRQ(not emulated), or toggled by it.
    Compare flag              0x0800
        Cleared on mode/status read.
        Set repeatedly while counter == target.

    Overflow/Carry flag       0x1000
        Cleared on mode/status read.
        Set repeatedly after counter overflows from 0xFFFF->0 while before the next clocking(FIXME: currently not emulated correctly in respect
        to the constant/repeated setting after an overflow but before the next clocking).

 Hidden flags:
    IRQ done
        Cleared on writes to the mode/status register, on writes to the count register, and apparently automatically when the counter
        increments if (Mode & 0x40) [Note: If target mode is enabled, and target is 0, IRQ done flag won't be automatically reset]

 There seems to be a brief period(edge condition?) where, if target match reset mode is enabled, you can (sometimes?) read the target value in the count
 register before it's reset to 0.  Currently not emulated; I doubt any games rely on this, but who knows.  Maybe a PSX equivalent
 of the PC Engine "Battle Royale"? ;)

 A timer is somewhat unreliable when target match reset mode is enabled and the 33MHz clock is used.  Average 2.4 counts seem to be
 skipped for that timer every target match reset, but oddly subtracting only 2 from the desired target match value seems to effectively
 negate the loss...wonder if my test program is faulty in some way.  Currently not emulated.

 Counters using GPU clock sources(hretrace,dot clock) reportedly will with a low probability return wrong count values on an actual PS1,
 so keep this in mind when writing test programs(IE keep reading the count value until two consecutive reads return the same value).
 Currently not emulated.
*/

/*
 FIXME: Clock appropriately(and update events) when using SetRegister() via the debugger.

 TODO: If we ever return randomish values to "simulate" open bus, remember to change the return type and such of the TIMER_Read() function to full 32-bit too.
*/

/*
 Dec. 26, 2011 Note
   Due to problems I've had with my GPU timing test program, timer2 appears to be unreliable(clocks are skipped?) when target mode is enabled and the full
   33MHz clock is used(rather than 33MHz / 8).  TODO: Investigate further and confirm(or not).

 Jan. 15, 2013 Note:
   Counters using GPU clock sources(hretrace,dot clock) reportedly will with a low probability return wrong count values on an actual PS1, so keep this in mind
   when writing test programs(IE keep reading the count value until two consecutive reads return the same value).
*/

/*
 FIXME: Clock appropriately(and update events) when using SetRegister() via the debugger.

 TODO: If we ever return randomish values to "simulate" open bus, remember to change the return type and such of the TIMER_Read() function to full 32-bit too.
*/

typedef struct
{
   uint32_t Mode;
   uint32_t Counter;  /* Counter value. Only 16-bit, but 32-bit here for detecting counting past target. */
   uint32_t Target;   /* Counter target */

   uint32_t Div8Counter;

   bool IRQDone;
   int32_t DoZeCounting;
} Timer;

static bool vblank;
static bool hblank;       /* while timer 0 goes by it: TIMER_HBlankSeen() */
static bool hretrace;
static Timer Timers[3];
static int32_t lastts;

extern int32_t EventCycles;

/* Whether timer 2's mode stops it: sync modes 0 and 3 do */
#define TIMER2_STOPPED(mode) (((mode) & 0x7) == 0x1 || ((mode) & 0x7) == 0x7)

/* How long until a timer the CPU's clock counts makes an interrupt */
static int32_t NextInterrupt(void)
{
   int32_t next_event = 0x100000;

   unsigned i;
   for(i = 0; i < 3; i++)
   {
      if(!(Timers[i].Mode & 0x30)) /* If IRQ is disabled, abort for this timer. */
         continue;

      if((Timers[i].Mode & 0x8) && (Timers[i].Counter == 0) && (Timers[i].Target == 0) && !Timers[i].IRQDone)
      {
         next_event = 1;
         continue;
      }

      /**/
      /**/
      if((i == 0 || i == 1) && (Timers[i].Mode & 0x100)) /* If clocked by GPU, abort for this timer(will result in poor granularity for pixel-clock-derived timer IRQs, but whatever). */
         continue;

      if(Timers[i].DoZeCounting <= 0)
         continue;

      if((i == 0x2) && TIMER2_STOPPED(Timers[i].Mode))
         continue;

      {
         const uint32_t target      = ((Timers[i].Mode & 0x18) && (Timers[i].Counter < Timers[i].Target)) ? Timers[i].Target : 0x10000;
         const uint32_t count_delta = target - Timers[i].Counter;
         uint32_t tmp_clocks;

         if((i == 0x2) && (Timers[i].Mode & 0x200))
            tmp_clocks = (count_delta * 8) - Timers[i].Div8Counter;
         else
            tmp_clocks = count_delta;

         if(next_event > tmp_clocks)
            next_event = tmp_clocks;
      }
   }

   return(next_event);
}

/* The event's next time, from timestamp on: an interrupt, or a while from
 * now for the counters alone, which are brought up to date where they are
 * read and which the processor need not stop for. */
static int32_t Rearm(const int32_t timestamp)
{
   int32_t irq  = NextInterrupt();
   int32_t next = 8 * EventCycles;
   const bool lazy = irq > next && !GPU_StockTime();

   if(lazy)
      next = irq < 32 * EventCycles ? irq : 32 * EventCycles;
   if(next > irq)
      next = irq;
   overclock_device_to_cpu(&irq);
   overclock_device_to_cpu(&next);
   PSX_EventLazy(PSX_EVENT_TIMER, lazy, timestamp + irq);

   return timestamp + next;
}

static void TimerInterrupt(unsigned i)
{
   Timers[i].IRQDone = true;

   if(Timers[i].Mode & 0x80)
   {
      Timers[i].Mode ^= 0x400;
      if(Timers[i].Mode & 0x400)
         return;
   }

   IRQ_Assert(IRQ_TIMER_0 + i, true);
   IRQ_Assert(IRQ_TIMER_0 + i, false);
}

static bool MDFN_FASTCALL TimerMatch(unsigned i)
{
   bool irq_exact = false;

   Timers[i].Mode |= 0x0800;

   if(Timers[i].Mode & 0x008)
      Timers[i].Counter %= 1 < Timers[i].Target ? Timers[i].Target : 1;

   if((Timers[i].Mode & 0x10) && !Timers[i].IRQDone)
   {
      if(Timers[i].Counter == 0 || Timers[i].Counter == Timers[i].Target)
         irq_exact = true;

      TimerInterrupt(i);
   }

   return irq_exact;
}

static bool MDFN_FASTCALL TimerOverflow(unsigned i)
{
   bool irq_exact = false;

   Timers[i].Mode |= 0x1000;
   Timers[i].Counter &= 0xFFFF;

   if((Timers[i].Mode & 0x20) && !Timers[i].IRQDone)
   {
      if(Timers[i].Counter == 0)
         irq_exact = true;

      TimerInterrupt(i);
   }

   return irq_exact;
}

/* clocks that reach the target or the end, or may */
static void MDFN_FASTCALL CountTimer(int i, uint32_t clocks)
{
   if((Timers[i].Mode & 0x008) && Timers[i].Target == 0 && Timers[i].Counter == 0)
      TimerMatch(i);
   else if(clocks)
   {
      uint32_t before = Timers[i].Counter;
      bool irq_exact  = false;

      /* One that is past its target goes round to 0 before it comes to it:
       * the same however much is counted at once */
      if((Timers[i].Mode & 0x008) && Timers[i].Target && before >= Timers[i].Target
            && clocks > 0x10000 - before)
      {
         clocks -= 0x10000 - before;
         CountTimer(i, 0x10000 - before);
         before  = Timers[i].Counter;
      }

      Timers[i].Counter += clocks;

      if(Timers[i].Mode & 0x40)
         Timers[i].IRQDone = false;

      /*
       * Target match handling
       */
      if((before < Timers[i].Target && Timers[i].Counter >= Timers[i].Target) || (Timers[i].Counter >= Timers[i].Target + 0x10000))
         irq_exact |= TimerMatch(i);

      /*
       * Overflow handling
       */
      if(Timers[i].Counter >= 0x10000)
         irq_exact |= TimerOverflow(i);

      /**/
      if((Timers[i].Mode & 0x40) && !irq_exact)
         Timers[i].IRQDone = false;
   }
}

static INLINE void ClockTimer(int i, uint32_t clocks)
{
   uint32_t before, now;

   if(Timers[i].DoZeCounting <= 0)
      clocks = 0;

   if(i == 0x2)
   {
      const uint32_t eighths = Timers[i].Div8Counter + clocks;

      Timers[i].Div8Counter = eighths & 0x7;

      if(Timers[i].Mode & 0x200) /* Divide by 8, at least for timer 0x2 */
         clocks = eighths >> 3;

      if(TIMER2_STOPPED(Timers[i].Mode))
         clocks = 0;
   }

   /* Mostly it only counts: nothing is reached on the way */
   before = Timers[i].Counter;
   now    = before + clocks;
   if(now <= 0xFFFF
         && (before >= Timers[i].Target || now < Timers[i].Target)
         && ((before | Timers[i].Target) || !(Timers[i].Mode & 0x008)))
   {
      Timers[i].Counter = now;
      if(clocks && (Timers[i].Mode & 0x40))
         Timers[i].IRQDone = false;
      return;
   }
   CountTimer(i, clocks);
}

static void ResetBySync(unsigned i)
{
   Timers[i].Counter = 0;
   if(Timers[i].Counter == Timers[i].Target)
      TimerMatch(i);
}

void MDFN_FASTCALL TIMER_SetHBlank(bool status)
{
   if(status == hblank)
      return;
   hblank = status;

   switch(Timers[0].Mode & 0x7)
   {
      case 0x1:
         Timers[0].DoZeCounting = !status;
         break;

      case 0x3:
         if(!status)
            ResetBySync(0);
         break;

      case 0x5:
         Timers[0].DoZeCounting = status;
         if(!status)
            ResetBySync(0);
         break;

      case 0x7:
         /* (at its start: a console is often there sooner than a whole one
          * takes) */
         if(status)
            Timers[0].DoZeCounting = 1;
         break;
   }
}

void MDFN_FASTCALL TIMER_SetVBlank(bool status)
{
   switch(Timers[1].Mode & 0x7)
   {
      case 0x1:
         Timers[1].DoZeCounting = !status;
         break;

      case 0x3:
         if(vblank && !status)
            ResetBySync(1);
         break;

      case 0x5:
         Timers[1].DoZeCounting = status;
         if(vblank && !status)
            ResetBySync(1);
         break;

      case 0x7:
         if(Timers[1].DoZeCounting == -1)
         {
            if(!vblank && status)
               Timers[1].DoZeCounting = 0;
         }
         else if(Timers[1].DoZeCounting == 0)
         {
            if(vblank && !status)
               Timers[1].DoZeCounting = 1;
         }
         break;
   }
   vblank = status;
}

void MDFN_FASTCALL TIMER_SetHRetrace(bool status)
{
   hretrace = status;
}

/* Whether the display's lines can make a timer's interrupt come, or come at
 * another time: one that counts them, or that they start and stop */
bool TIMER_LinesSeen(void)
{
   unsigned i;
   for(i = 0; i < 2; i++)
      if((Timers[i].Mode & 0x30) && (Timers[i].Mode & 0x101))
         return true;
   return false;
}

/* Whether what a line's end does to the timers depends on where the ones the
 * CPU's clock counts are: it starts, stops or clears one, or an interrupt can
 * come of it. Else they need not be brought up to date for it. */
bool TIMER_LineEndsSeen(void)
{
   return (Timers[1].Mode & 0x1) || TIMER_LinesSeen();
}

bool TIMER_DotClockActive(void)
{
   return (Timers[0].Mode & 0x101) != 0;
}

bool TIMER_HBlankSeen(void)
{
   return (Timers[0].Mode & 0x1) != 0;
}

void MDFN_FASTCALL TIMER_AddDotClocks(uint32_t count)
{
   if(Timers[0].Mode & 0x100)
      ClockTimer(0, count);
}

void TIMER_ClockHRetrace(void)
{
   if(Timers[1].Mode & 0x100)
      ClockTimer(1, 1);
}

static void RunTimers(const int32_t timestamp)
{
   int32_t cpu_clocks = timestamp - lastts;

   overclock_cpu_span_to_device(&cpu_clocks, OVERCLOCK_REM_TIMER);

   if(!(Timers[0].Mode & 0x100))
      ClockTimer(0, cpu_clocks);
   if(!(Timers[1].Mode & 0x100))
      ClockTimer(1, cpu_clocks);
   ClockTimer(2, cpu_clocks);

   lastts = timestamp;
}

int32_t MDFN_FASTCALL TIMER_Update(const int32_t timestamp)
{
   RunTimers(timestamp);
   return Rearm(timestamp);
}

static void MDFN_FASTCALL CalcCountingStart(unsigned which)
{
   Timers[which].DoZeCounting = true;

   switch(which)
   {
      case 0:
         switch(Timers[which].Mode & 0x07)
         {
            case 0x1:
               Timers[which].DoZeCounting = !hblank;
               break;

            case 0x5:
               Timers[which].DoZeCounting = hblank;
               break;

            case 0x7:
               Timers[which].DoZeCounting = -1;
               break;
         }
         break;

      case 1:
         switch(Timers[which].Mode & 0x07)
         {
            case 0x1:
               Timers[which].DoZeCounting = !vblank;
               break;

            case 0x5:
               Timers[which].DoZeCounting = vblank;
               break;

            case 0x7:
               Timers[which].DoZeCounting = -1;
               break;
         }
         break;
   }

}

void MDFN_FASTCALL TIMER_Write(const int32_t timestamp, uint32_t A, uint16_t V)
{
   int which = (A >> 4) & 0x3;
   uint32_t apart;

   RunTimers(timestamp);

   V <<= (A & 3) * 8;

   if(which >= 3)
      return;

   apart = Timers[which].Counter ^ Timers[which].Target;

   switch(A & 0xC)
   {
      case 0x0: Timers[which].IRQDone = false;
                Timers[which].Mode |= 0x400;
                /* (with a target of 0 to reset at it stays at 0) */
                if((Timers[which].Mode & 0x008) && !(Timers[which].Counter | Timers[which].Target))
                   break;
                Timers[which].Counter = V & 0xFFFF;
                break;

      case 0x4: if(which == 0)
                {
                   GPU_WakeFromIdle(true);
                   /* (DMA's event brings the GPU's dot clock on) */
                   PSX_EventLazy(PSX_EVENT_DMA, false, 0);
                }
                Timers[which].Mode = (V & 0x3FF) | 0x400 | (Timers[which].Mode & 0x1800);
                /* (its events come at the blank's ends from here on) */
                if(which == 0 && TIMER_HBlankSeen())
                {
                   PSX_SetEventNT(PSX_EVENT_GPU, GPU_Update(timestamp));
                   hblank = GPU_InHBlank();
                }
                Timers[which].IRQDone = false;
                Timers[which].Counter = 0;

                CalcCountingStart(which); /* Call after setting .Mode */
                break;

      case 0x8: Timers[which].Target = V & 0xFFFF;
                break;

      case 0xC: /* Open bus */
                break;
   }

   /* It is when they become equal, not while they are (nugget,
    * tests/timers/irq-modes) */
   if(apart && Timers[which].Counter == Timers[which].Target)
   {
      if(Timers[which].Mode & 0x40)
         Timers[which].IRQDone = false;
      TimerMatch(which);
   }

   PSX_SetEventNT(PSX_EVENT_TIMER, Rearm(timestamp));
}

uint16_t MDFN_FASTCALL TIMER_Read(const int32_t timestamp, uint32_t A)
{
   uint16_t ret = 0;
   int which = (A >> 4) & 0x3;

   if(which >= 3)
   {

      return(ret >> ((A & 3) * 8));
   }

   /* (one that the display counts is as its last line or dot left it,
    * however far the CPU's clock is: a game that waits for a picture looks
    * at the lines each turn) */
   if(which == 2 || !(Timers[which].Mode & 0x100))
      RunTimers(timestamp);

   switch(A & 0xC)
   {
      case 0x0: ret = Timers[which].Counter;
                        break;

      case 0x4: ret = Timers[which].Mode;
                Timers[which].Mode &= ~0x1000;
                if(Timers[which].Counter != Timers[which].Target)
                   Timers[which].Mode &= ~0x0800;
                 break;

      case 0x8: ret = Timers[which].Target;
                break;

      case 0xC: break;
   }

   return(ret >> ((A & 3) * 8));
}

void TIMER_ResetTS(void)
{
   lastts = 0;
}

void TIMER_Power(void)
{
   lastts = 0;

   hretrace = false;
   vblank = false;
   hblank = false;
   memset(Timers, 0, sizeof(Timers));
   Timers[0].Mode = Timers[1].Mode = Timers[2].Mode = 0x400;
}


int TIMER_StateAction(void *sm, const unsigned load, const bool data_only)
{
   int ret;
   static SFORMAT StateRegs[] =
   {
#define SFTIMER(n)   SFVARN(Timers[n].Mode, #n "Mode"),        \
      SFVARN(Timers[n].Counter, #n "Counter"),     \
      SFVARN(Timers[n].Target, #n "Target"),       \
      SFVARN(Timers[n].Div8Counter, #n "Div8Counter"),   \
      SFVARN_BOOL(Timers[n].IRQDone, #n "IRQDone"),     \
      SFVARN(Timers[n].DoZeCounting, #n "DoZeCounting")
      SFTIMER(0),
      SFTIMER(1),
      SFTIMER(2),
#undef SFTIMER

      SFVARN_BOOL(vblank, "vblank"),
      SFVARN_BOOL(hretrace, "hretrace"),
      SFVARN_BOOL(hblank, "hblank"),

      SFEND
   };
   ret = MDFNSS_StateAction(sm, load, data_only, StateRegs, "TIMER");

   if(load)
   {
      unsigned n;
      for(n = 0; n < 3; n++)
      {
         Timers[n].Counter &= 0xFFFF;
         Timers[n].Target &= 0xFFFF;
         Timers[n].Div8Counter &= 0x7;
         /* (states from before it was kept have it clear) */
         if(!(Timers[n].Mode & 0x80))
            Timers[n].Mode |= 0x400;
      }
   }

   return(ret);
}
