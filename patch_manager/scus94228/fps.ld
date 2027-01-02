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
   /* A restored draw can return to any of the three earlier routines.
      Keep the same pose history and put new code below the stack. */
   .history 0x80818000 (NOLOAD) : { *(.bss*) }
   ASSERT(. <= 0x8081d000, "Spyro FPS history overlaps code")
   .fps 0x8081d000 : {
      *(.entry) *(.text*) *(.rodata*)
      spyro_fps_end = .;
   }
   ASSERT(spyro_fps_end <= spyro_stack - 0x2000, "Spyro FPS code overlaps stack")
   /DISCARD/ : { *(*) }
}
