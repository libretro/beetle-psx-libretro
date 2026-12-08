OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (patch_manager.h), which this game's other patches
    * leave alone: the setting's word, then the code */
   . = 0x80800000;
   .state : { wo_xram = .; . += 0x10; }
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
}
