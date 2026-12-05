OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* in 0x801fa850 to 0x801ffb00, which the game leaves alone: above what
    * RIDGE.EXE clears as it starts (to 0x801fa840) and below its stack.
    * 0x801f2000 to 0x801f6000 was the first version's: see
    * old_code_addresses in patch_manager.h */
   . = 0x801fb000;
   .state : { rr = .; . += 0x1800; }
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
}
