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
   //PSX_EVENT_SPU,
   PSX_EVENT_TIMER,
   PSX_EVENT_DMA,
   PSX_EVENT_FIO,
   PSX_EVENT__SYNLAST,
   PSX_EVENT__COUNT
};

#define PSX_EVENT_MAXTS             0x20000000

void PSX_SetEventNT(const int type, const int32_t next_timestamp);

/* Mark an event virtual (the CPU does not stop for it) or real. */
void PSX_EventVirtual(const int type, bool virt);
bool PSX_AnyEventVirtual(void);

/* Bring every virtual device back to its regular cadence. from_cpu: the
 * caller is the running CPU core (an I/O write), so the virtual events
 * up to its last event check are advanced first; false from an event
 * handler, where the list has already been walked. */
void PSX_WakeVirtual(bool from_cpu);

void PSX_SetDMACycleSteal(unsigned stealage);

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

static INLINE void overclock_cpu_to_device(int32_t *clock) {
   if (psx_overclock_factor) {
      int64_t n = *clock;

      n = (n << OVERCLOCK_SHIFT) + (psx_overclock_factor - 1);

      n /= psx_overclock_factor;

      *clock = n;
   }
}

#endif
