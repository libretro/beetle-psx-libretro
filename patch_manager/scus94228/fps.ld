#ifndef SPYRO_DRAW
#include "regions.h"
#endif

SECTIONS
{
   spyro_fps_state = 0x80814000;
   spyro_extra = spyro_fps_state + 4;
   spyro_saved_sp = spyro_fps_state + 8;
   spyro_valid = spyro_fps_state + 12;
   spyro_stack = 0x80820000;
   draw = SPYRO_DRAW;
   put_draw_env = SPYRO_PUT_DRAW;
   join_table = SPYRO_JOIN;
   draw_table = SPYRO_DRAW_TABLE;
   draw_sync = SPYRO_DRAW_SYNC;
   /* Keep the pose history at its saved address. Spyro 1 can still
      be returning into its previous code at 0x8081d000. */
#ifdef SPYRO_RESCUE_MODE
   .fps 0x80817000 : {
#else
   .fps 0x8081d000 : {
#endif
      *(.entry) *(.text*) *(.rodata*)
      spyro_fps_end = .;
   }
#ifdef SPYRO_RESCUE_MODE
   ASSERT(spyro_fps_end <= 0x80818000, "Spyro FPS code overlaps history")
#else
   ASSERT(spyro_fps_end <= spyro_stack - 0x2000, "Spyro FPS code overlaps stack")
#endif
   .history 0x80818000 (NOLOAD) : { *(.bss*) }
   ASSERT(. <= 0x8081d000, "Spyro FPS history overlaps code")
   /DISCARD/ : { *(*) }
}
