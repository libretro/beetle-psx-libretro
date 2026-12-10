OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (PATCH_MANAGER_MEM_BASE): past what FPS Unlock's game
    * played while loading keeps there, what this code keeps, then the
    * code */
   . = 0x80880000;
   .state : { rrr_gfx = .; . += 0x8000; rrr_gfx_state_end = .; }
   /* struct rrr_gfx's far, which rrr_gfx_cull.S reads */
   rrr_gfx_far = rrr_gfx + 12;
   /* the code: at 0x808A0000 since the version whose far block leaves
    * out the cells that cannot reach it; the one before it, the first to
    * tell the core its far block's scale, at 0x80898000, the one before
    * that at 0x80890000, and the first, which made the cells' list anew
    * each picture, at 0x80888000 */
   . = 0x808A0000;
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "state goes in rrr_gfx, not in .bss")
}
