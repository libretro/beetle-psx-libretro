/* HOST_REWIND=n[:us]: keep a state every n frames, as a frontend's rewind
 * does - at the start of a frame, us microseconds (the wait for the display)
 * after the frame before was handed over. HOST_REWIND_BACK=m: before every
 * m-th frame go back to the older of the two states kept. The mean time of
 * a save, over the second half, is printed at the end. For vkhost and glhost. */
#ifndef HOST_REWIND_H
#define HOST_REWIND_H

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>

static double host_rewind_ms(void)
{
   struct timespec t;
   clock_gettime(CLOCK_MONOTONIC, &t);
   return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* Before frame i (from 0) of frames. False if the core refused. */
static bool host_rewind(int i, int frames, bool (*ser)(void *, size_t),
      bool (*unser)(const void *, size_t), size_t (*ssz)(void))
{
   static void    *kept[2];
   static size_t   size[2], cap[2];
   static unsigned saves, timed;
   static double   ms;
   const char     *e    = getenv("HOST_REWIND");
   const char     *back = getenv("HOST_REWIND_BACK");
   int             every = e ? atoi(e) : 0;
   const char     *us    = e ? strchr(e, ':') : NULL;
   bool            ok    = true;

   if (every <= 0)
      return true;
   if (us && atoi(us + 1) > 0)
   {
      struct timespec t;
      t.tv_sec  = 0;
      t.tv_nsec = atoi(us + 1) * 1000L;
      nanosleep(&t, NULL);
   }
   if (back && atoi(back) > 0 && i && i % atoi(back) == 0 && saves >= 2)
      ok = unser(kept[saves & 1], size[saves & 1]);
   if (i && i % every == 0)
   {
      unsigned s = saves++ & 1;
      double   at;
      size[s] = ssz();
      if (size[s] > cap[s])
      {
         free(kept[s]);
         kept[s] = malloc(size[s]);
         cap[s]  = size[s];
      }
      at = host_rewind_ms();
      ok = kept[s] && ser(kept[s], size[s]) && ok;
      if (i >= frames / 2)
      {
         ms += host_rewind_ms() - at;
         timed++;
      }
   }
   if (i >= frames - 1)
   {
      fprintf(stderr, "[host] rewind: %u states, %.3f ms each\n", saves,
            timed ? ms / timed : 0.0);
      free(kept[0]);
      free(kept[1]);
      kept[0] = kept[1] = NULL;
   }
   if (!ok)
      fprintf(stderr, "[host] rewind FAILED before frame %d\n", i + 1);
   return ok;
}

#endif
