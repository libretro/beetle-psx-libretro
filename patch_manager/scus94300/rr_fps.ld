OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   . = 0x801ee000;
   .state : { rr = .; . += 0x800; }
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
}
