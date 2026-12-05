OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* in 0x801f1bbc to 0x801f9a4c, which the game leaves alone */
   . = 0x801f2000;
   .state : { rr = .; . += 0x2000; }
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
}
