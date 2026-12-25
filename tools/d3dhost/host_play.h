/* A place in a game, for the D3D12 and D3D11 hosts, as tools/vkhost has it:
 *
 * D3DHOST_STATE=<file>: a savestate loaded before the first frame, as
 * retro_serialize gave it.
 * D3DHOST_INPUT=<first>-<last>:<button>,...: the first pad's buttons
 * (RETRO_DEVICE_ID_JOYPAD_*) held in those frames, from 0. */
#ifndef BEETLE_D3DHOST_PLAY_H
#define BEETLE_D3DHOST_PLAY_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long host_play_frame;

static int16_t RETRO_CALLCONV host_play_input(unsigned port, unsigned dev,
      unsigned index, unsigned id)
{
   const char *e = getenv("D3DHOST_INPUT");
   (void)dev;
   (void)index;
   if (port)
      return 0;
   while (e && *e)
   {
      long a, b;
      unsigned button;
      if (sscanf(e, "%ld-%ld:%u", &a, &b, &button) == 3 && button == id &&
            host_play_frame >= a && host_play_frame <= b)
         return 1;
      e = strchr(e, ',');
      if (e)
         e++;
   }
   return 0;
}

/* 0 when a state was asked for and not loaded */
static int host_play_state(HMODULE core)
{
   const char *path = getenv("D3DHOST_STATE");
   bool (RETRO_CALLCONV *load)(const void *, size_t) =
      (bool (RETRO_CALLCONV *)(const void *, size_t))(void *)GetProcAddress(core, "retro_unserialize");
   FILE *f;
   void *data;
   long size;
   int ok = 0;
   if (!path)
      return 1;
   f = fopen(path, "rb");
   if (!f)
      return 0;
   if (!fseek(f, 0, SEEK_END) && (size = ftell(f)) > 0 &&
         !fseek(f, 0, SEEK_SET) && (data = malloc((size_t)size)))
   {
      ok = fread(data, 1, (size_t)size, f) == (size_t)size &&
         load(data, (size_t)size);
      free(data);
   }
   fclose(f);
   return ok;
}

#endif
