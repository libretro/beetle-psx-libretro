OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (PATCH_MANAGER_MEM_BASE): past what FPS Unlock's game
    * played while loading keeps there, what this code keeps, then the
    * code */
   /* the patch's primitives, a buffer for each of the game's frames
    * (rrr_gfx.c's RRR_GFX_BUF_SIZE), between Geometry Correction's code
    * and Fast I/O's state */
   rrr_gfx_buf = 0x80840000;
   /* the fan and the lists as far as the game's fan reaches at twice its
    * distance (struct rrr_gfx_wide), after Geometry Correction's code */
   rrr_gfx_wide = 0x80831000;
   . = 0x80880000;
   .state : { rrr_gfx = .; . += 0x8000; rrr_gfx_state_end = .; }
   /* struct rrr_gfx's far, which rrr_gfx_cull.S reads */
   rrr_gfx_far = rrr_gfx + 12;
   /* the word that says a car's model is drawn in rrr_gfx_cull.S's free
    * section: the last of what the code keeps */
   rrr_gfx_lod_open = rrr_gfx + 0x7ffc;
   /* the code: at 0x808B8000 since the version that keeps the cells
    * further out off the Intermediate's gallery (rrr_gfx_less); the one
    * before it, whose fan reaches as far as the game's at twice its
    * distance and every zone, at 0x808B0000; the one before that, which put
    * its primitives in patch memory, at 0x808A8000; the one before that,
    * whose far block leaves out the cells that cannot reach it, at
    * 0x808A0000; the one before that, the first to tell the core its far
    * block's scale, at 0x80898000, the one before that at 0x80890000, and
    * the first, which made the cells' list anew each picture, at
    * 0x80888000 */
   . = 0x808B8000;
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "state goes in rrr_gfx, not in .bss")
}
