OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (PATCH_MANAGER_MEM_BASE): past what the FPS Unlock's
    * picture between ticks keeps there, the primitives and what this code
    * keeps, then the
    * code: at 0x808BA000 since the eighth version, the earlier ones' at
    * 0x80888000, 0x80890000, 0x80898000, 0x808A0000, 0x808A8000,
    * 0x808B0000 and 0x808B8000 */
   . = 0x80858000;
   /* the patch's primitives, a buffer for each of the game's frames
    * (rr_gfx.c's RR_GFX_BUF_SIZE), then what the code keeps */
   .state : { rr_gfx_buf = .; . += 0x28000; rr_gfx = .; . += 0x8000; rr_gfx_state_end = .; }
   ASSERT(rr_gfx == 0x80880000, "what the code keeps stays where it was")
   /* struct rr_gfx's far, which rr_gfx_cull.S reads */
   rr_gfx_far = rr_gfx + 12;
   /* the word that says a car's model is drawn in rr_gfx_cull.S's free
    * section: the last of what the code keeps */
   rr_gfx_lod_open = rr_gfx + 0x7ffc;
   . = 0x808BA000;
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "state goes in rr_gfx, not in .bss")
}
