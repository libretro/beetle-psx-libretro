OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (PATCH_MANAGER_MEM_BASE): past what the FPS Unlock's
    * picture between ticks keeps there, what this code keeps, then the
    * code */
   . = 0x80880000;
   .state : { rr_gfx = .; . += 0x8000; }
   /* struct rr_gfx's far, which rr_gfx_cull.S reads */
   rr_gfx_far = rr_gfx + 12;
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "state goes in rr_gfx, not in .bss")
}
