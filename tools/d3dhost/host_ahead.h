/* One frame of run-ahead, as RetroArch does it with a single instance,
 * for the D3D12 and D3D11 hosts: the frame is run hidden, its state is
 * kept, the next frame is run and shown, and the state goes back in. The
 * states are managed ones (RETRO_ENVIRONMENT_SET_SAVESTATE_LIFETIME), so
 * a hardware renderer may keep its VRAM on the device.
 *
 * D3DHOST_RUNAHEAD=<n>: the first n frames so. Frame i is then the
 * picture of frame i + 1 without. With an o behind it, as in 20o, the
 * states are ordinary ones, as from a frontend without managed ones. */
#ifndef BEETLE_D3DHOST_AHEAD_H
#define BEETLE_D3DHOST_AHEAD_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static retro_savestate_release_t host_ahead_release;
static int    host_ahead_context, host_ahead_hidden;
static void  *host_ahead_state;
static size_t host_ahead_size;
static int    host_ahead_held;
static long   host_ahead_failed;

/* True when the command was one of these. */
static bool host_ahead_env(unsigned cmd, void *data)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_SET_SAVESTATE_LIFETIME:
         if (getenv("D3DHOST_RUNAHEAD") && strchr(getenv("D3DHOST_RUNAHEAD"), 'o'))
            return false;
         host_ahead_release = ((const struct retro_savestate_lifetime *)data)->release;
         return true;
      case RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT:
         *(int *)data = host_ahead_context;
         return true;
      case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
         *(int *)data = (host_ahead_hidden ? 0 : RETRO_AV_ENABLE_VIDEO) | RETRO_AV_ENABLE_AUDIO;
         return true;
      default:
         break;
   }
   return false;
}

static void host_ahead_drop(void)
{
   if (host_ahead_held && host_ahead_release)
      host_ahead_release(host_ahead_state, host_ahead_size);
   host_ahead_held = 0;
}

/* `begin` is what the host does before each retro_run. */
static void host_ahead_frame(HMODULE core, void (*begin)(void))
{
   void   (RETRO_CALLCONV *run)(void) =
      (void (RETRO_CALLCONV *)(void))(void *)GetProcAddress(core, "retro_run");
   size_t (RETRO_CALLCONV *size)(void) =
      (size_t (RETRO_CALLCONV *)(void))(void *)GetProcAddress(core, "retro_serialize_size");
   bool   (RETRO_CALLCONV *save)(void *, size_t) =
      (bool (RETRO_CALLCONV *)(void *, size_t))(void *)GetProcAddress(core, "retro_serialize");
   bool   (RETRO_CALLCONV *load)(const void *, size_t) =
      (bool (RETRO_CALLCONV *)(const void *, size_t))(void *)GetProcAddress(core, "retro_unserialize");
   int managed = host_ahead_release ? RETRO_SAVESTATE_CONTEXT_SAME_INSTANCE_MANAGED
      : RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE;

   begin();
   host_ahead_hidden = 1;
   run();
   host_ahead_hidden  = 0;
   host_ahead_context = managed;
   host_ahead_drop();
   if (!host_ahead_state)
   {
      host_ahead_size  = size();
      host_ahead_state = malloc(host_ahead_size);
   }
   if (host_ahead_state && save(host_ahead_state, host_ahead_size))
      host_ahead_held = 1;
   else
      host_ahead_failed++;
   host_ahead_context = RETRO_SAVESTATE_CONTEXT_NORMAL;
   begin();
   run();
   host_ahead_context = managed;
   if (host_ahead_held && !load(host_ahead_state, host_ahead_size))
      host_ahead_failed++;
   host_ahead_context = RETRO_SAVESTATE_CONTEXT_NORMAL;
}

#endif
