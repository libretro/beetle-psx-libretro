OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (PATCH_MANAGER_MEM_BASE): past what the FPS Unlock's
    * picture between ticks keeps there, what this code keeps, then the
    * code: at 0x80890000 since the version that drew past the game's
    * edge, whose code was at 0x80888000 */
   . = 0x80880000;
   .state : { rr_gfx = .; . += 0x8000; rr_gfx_state_end = .; }
   . = 0x80890000;
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "state goes in rr_gfx, not in .bss")
}
