#ifndef __MDFN_PSX_PSX_EVENTS_H
#define __MDFN_PSX_PSX_EVENTS_H

#include <stdint.h>
#include <boolean.h>

#include <retro_inline.h>

/*
 * PSX event-scheduler API. Extracted from psx.h so that converted-C
 * modules (timer.c and similar) can use the event API without
 * pulling in psx.h, which transitively includes cpu.h's
 * `class PS_CPU` declaration that a C compiler can't parse.
 */

enum
{
   PSX_EVENT__SYNFIRST = 0,
   PSX_EVENT_GPU,
   PSX_EVENT_CDC,
   /*PSX_EVENT_SPU,*/
   PSX_EVENT_TIMER,
   PSX_EVENT_DMA,
   PSX_EVENT_FIO,
   PSX_EVENT_SIO,
   PSX_EVENT__SYNLAST,
   PSX_EVENT__COUNT
};

#define PSX_EVENT_MAXTS             0x20000000

/* Set around the ForceEventUpdates() at a run's end and after a state's
 * load: the GPU's and DMA's idle schedules start again from nothing
 * (their streaks are no part of a state), so both leave the devices
 * alike and a loaded state goes on as the run it was taken from did */
extern bool psx_events_rephase;

void PSX_SetEventNT(const int type, const int32_t next_timestamp);

/* Mark an event virtual (the CPU does not stop for it) or real. */
void PSX_EventVirtual(const int type, bool virt);
bool PSX_AnyEventVirtual(void);
int32_t PSX_NextChangeTS(void);
void PSX_IRQPending(bool pending);
int32_t PSX_StateStopTS(void);
bool PSX_SoundMayWait(void);
/* A device's event the processor need not stop for before end: the handler
 * runs it as ever, at its own time, where the processor next stops for
 * another event or reaches a device. The GPU's while it draws, the timers'
 * and the CD-ROM's until one can make an interrupt */
void PSX_EventLazy(const int type, bool lazy, int32_t end);

/* Bring every virtual device back to its regular cadence. from_cpu: the
 * caller is the running CPU core (an I/O write), so the virtual events
 * up to its last event check are advanced first; false from an event
 * handler, where the list has already been walked. */
void PSX_WakeVirtual(bool from_cpu);

void PSX_SetDMACycleSteal(unsigned stealage);
unsigned PSX_GetDMACycleSteal(void);

uint32_t PSX_GetRandU32(uint32_t mina, uint32_t maxa);

#define OVERCLOCK_SHIFT 8
extern int32_t psx_overclock_factor;

static INLINE int64_t overclock_device_to_cpu_wide(int32_t clock)
{
   if (psx_overclock_factor)
      return ((int64_t)clock * psx_overclock_factor + (1 << OVERCLOCK_SHIFT) - 1)
         >> OVERCLOCK_SHIFT;
   return clock;
}

static INLINE void overclock_device_to_cpu(int32_t *clock)
{
   *clock = (int32_t)overclock_device_to_cpu_wide(*clock);
}

/* psx_overclock_factor for a CPU clock of percent of the console's */
static INLINE int32_t overclock_factor_from_percent(int percent)
{
   if (percent == 100)
      return 0;
   return ((percent << OVERCLOCK_SHIFT) + 50) / 100;
}

/* timestamp plus a device's clocks in the CPU's, or bound if that is
 * sooner. A device's idle wait (0x10000000) scaled past 750% does not fit
 * in 32 bits, so the sum stays wide until bound limits it. */
static INLINE int32_t overclock_device_deadline(int32_t timestamp,
      int32_t clock, int32_t bound)
{
   const int64_t ts = (int64_t)timestamp + overclock_device_to_cpu_wide(clock);
   return ts < bound ? (int32_t)ts : bound;
}

/* A span of the CPU's clocks as a device's, for a device that is brought
 * on span by span: what a span leaves over is carried to the next (in
 * psx_overclock_rem, one for each such device, kept in savestates), so the
 * device gets exactly the console's time under any CPU clock. Rounding
 * each span up instead gave the devices a little more than the console's
 * time, more the more often they are brought on. */
enum
{
   OVERCLOCK_REM_TIMER = 0,
   OVERCLOCK_REM_CDC,
   OVERCLOCK_REM_DMA,
   OVERCLOCK_REM_FIO,
   OVERCLOCK_REMS,
   /* (they change with every look at a device: nothing the GPU's threads
    * read is in their cache line) */
   OVERCLOCK_REM_ROOM = 128 / 4
};
extern int32_t psx_overclock_rem[OVERCLOCK_REM_ROOM];

/* n over the factor, and what is left. Less than 2^24 of the CPU's clocks at
 * a time, half a second, is all there ever is but where a program has a
 * device wait for longer: 32 bits, which divide in a fraction of the time,
 * and without a call on a 32-bit processor. */
static INLINE int32_t overclock_divide(int64_t n, int32_t *left)
{
   if (!((uint64_t)n >> 32))
   {
      const uint32_t whole = (uint32_t)n / (uint32_t)psx_overclock_factor;

      *left = (int32_t)((uint32_t)n - whole * (uint32_t)psx_overclock_factor);
      return (int32_t)whole;
   }
   *left = (int32_t)(n % psx_overclock_factor);
   return (int32_t)(n / psx_overclock_factor);
}

static INLINE void overclock_cpu_span_to_device(int32_t *clock, unsigned which) {
   if (psx_overclock_factor)
      *clock = overclock_divide(((int64_t)*clock << OVERCLOCK_SHIFT)
            + psx_overclock_rem[which], &psx_overclock_rem[which]);
}

/* The CPU's clocks from a device's last span until it is the given clocks
 * on, with what that span left over: the same however many spans there are
 * on the way */
static INLINE int32_t overclock_device_span_to_cpu(int32_t clock,
      unsigned which)
{
   if (psx_overclock_factor)
      return (int32_t)(((int64_t)clock * psx_overclock_factor
               - psx_overclock_rem[which] + (1 << OVERCLOCK_SHIFT) - 1)
            >> OVERCLOCK_SHIFT);
   return clock;
}

static INLINE void overclock_cpu_to_device(int32_t *clock) {
   if (psx_overclock_factor) {
      int32_t left;

      *clock = overclock_divide(((int64_t)*clock << OVERCLOCK_SHIFT)
            + (psx_overclock_factor - 1), &left);
   }
}

#endif
