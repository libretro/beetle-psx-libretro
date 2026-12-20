SECTIONS
{
   spyro_winding_budget = 0x80811ff8;
   spyro_ws_param = 0x80812ffc;
   .widescreen 0x80813000 : { *(.widescreen) }
   /* Leave the earlier frame, split and portal code available when
      restoring a state in the middle of a draw. */
   spyro_geometry_param = 0x808133fc;
   ASSERT(. <= spyro_geometry_param, "Spyro widescreen overlaps geometry")
   /* The previous clipper remains at 0x80813400. Skip the FPS
      control words at 0x80814000 and stop before its oldest code. */
   .text 0x80814400 : { *(.text) }
   ASSERT(. <= 0x80815000, "Spyro geometry overlaps old FPS code")
   /DISCARD/ : { *(*) }
}
