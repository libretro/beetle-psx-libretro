SECTIONS
{
   spyro_geometry_param = 0x80813ffc;
   spyro_winding_budget = 0x80811ff8;
   pause_tiles = 0x8004df84;
   pause_mask = 0x8004dd28;
   ripto_wide_state = 0x80812fc0;
   ripto_drawing = ripto_wide_state + 4;
   ripto_hud = ripto_wide_state + 8;
   ripto_hud_end = ripto_wide_state + 16;
   ripto_world_end = ripto_wide_state + 20;
   ripto_dialog_end = ripto_wide_state + 24;
   ripto_showing = ripto_wide_state + 12;
   spyro_ws_param = 0x80812ffc;
   .widescreen 0x80813000 : {
      *(.widescreen) *overlay.o(.text*) *(.rodata*)
      ripto_wide_end = .;
   }
   ASSERT(. <= 0x80813ffc, "Widescreen overlaps geometry parameter")
   .geometry 0x80814400 : { *(.text) }
   ASSERT(. <= 0x80818000, "Geometry overlaps history")
   /DISCARD/ : { *(*) }
}
