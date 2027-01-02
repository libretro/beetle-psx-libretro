SECTIONS
{
   spyro_winding_budget = 0x80811ff8;
   spyro_ws_param = 0x80812ffc;
   .widescreen 0x80813000 : { *(.widescreen) }
   /* Leave the earlier frame, split and portal code available when
      restoring a state in the middle of a draw. */
   spyro_geometry_param = 0x808133fc;
   ASSERT(. <= spyro_geometry_param, "Spyro widescreen overlaps geometry")
   /* Keep the shared entry in place, after the FPS control words. */
   .near 0x80814040 : {
      *(.near)
      . = 0x194;
      *(.queue)
      . = 0x2c0;
      *(.detail)
      /* Widescreen and Geometry Correction share this entry. */
      . = 0x3c0;
      *(.frame)
   }
   ASSERT(. <= 0x80814454, "Spyro frame overlaps previous terrain code")
   /* The previous terrain code starts just after the frame entry.
      Keep it available for the rest of a draw restored from a state. */
   .text 0x80815000 : { *(.text) *(.surface) *(.ramps) }
   ASSERT(. <= 0x80817000, "Spyro terrain overlaps FPS code")
   /DISCARD/ : { *(*) }
}
