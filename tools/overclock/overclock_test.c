/* overclock_test: a device's deadline in the CPU's clock at every CPU
 * clock the core takes (psx_events.h).
 *
 * At each percent from 50% to 2000% (past the option's 1000%, for the
 * Patch Manager's and any later raise), each device wait from one clock
 * to the idle 0x10000000 and timestamps up to a frame's worth, the
 * deadline must be the exact one (timestamp plus the wait scaled and
 * rounded up, or the bound if sooner) and never before the timestamp.
 * Scaled to 32 bits first, the idle wait goes negative past 750% and
 * FrontIO's event lands in the past.
 *
 * Usage: overclock_test
 */
#include <stdio.h>

#include "../../mednafen/psx/psx_events.h"

int32_t psx_overclock_factor;

static const int32_t waits[] = {
   1, 2, 32, 255, 256, 2048, 0x10000, 0x7FFFFF, 0x1000000, 0x10000000
};

int main(void)
{
   unsigned long checked = 0;
   int pct, fails = 0;
   unsigned w;

   for (pct = 50; pct <= 2000; pct += 10)
   {
      int32_t ts;
      int32_t ts_step;
      int32_t ts_end;

      psx_overclock_factor = overclock_factor_from_percent(pct);

      if (pct == 100 && psx_overclock_factor != 0)
      {
         printf("FAIL: 100%% gives factor %ld, not 0\n",
               (long)psx_overclock_factor);
         fails++;
      }

      /* A frame of the console's at this clock, twice over */
      ts_end  = (int32_t)(565000L * 2 * pct / 100);
      ts_step = ts_end / 97 + 1;

      for (ts = 0; ts <= ts_end; ts += ts_step)
      {
         for (w = 0; w < sizeof(waits) / sizeof(waits[0]); w++)
         {
            int64_t scaled = waits[w];
            int64_t want;
            int32_t got;

            if (psx_overclock_factor)
               scaled = ((int64_t)waits[w] * psx_overclock_factor
                     + (1 << OVERCLOCK_SHIFT) - 1) >> OVERCLOCK_SHIFT;
            want = (int64_t)ts + scaled;
            if (want > PSX_EVENT_MAXTS)
               want = PSX_EVENT_MAXTS;

            got = overclock_device_deadline(ts, waits[w], PSX_EVENT_MAXTS);
            checked++;

            if ((int64_t)got != want || got <= ts)
            {
               if (fails < 10)
                  printf("FAIL: %d%% ts %ld wait 0x%lx: got %ld, want %ld\n",
                        pct, (long)ts, (unsigned long)waits[w], (long)got,
                        (long)want);
               fails++;
            }
         }
      }
   }

   if (fails)
   {
      printf("overclock_test: %d of %lu deadlines wrong\n", fails, checked);
      return 1;
   }
   printf("overclock_test: OK (%lu deadlines)\n", checked);
   return 0;
}
