OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* What the code keeps, in memory the game leaves alone but clears as
    * it starts (to 0x801fa840): cleared, the code does as the game does
    * until the core writes its setting again. The code itself above that
    * and below the game's stack (0x801ffb00). Earlier versions' code was
    * at 0x801f4000 and 0x801fc800: see old_code_addresses in
    * patch_manager.h */
   .state RRA_FPS_STATE : { rr = .; . += 0x1800; rr_end = .; }
   .text RRA_FPS_CODE : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
}
