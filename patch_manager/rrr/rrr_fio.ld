OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory, clear of the game played while it loads at 0x80880000
    * and of Graphics Enhancements at 0x808A0000 */
   . = 0x80860000;
   .state : { rrr_fio = .; . += 0x30; }
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   ASSERT(. <= 0x80870000, "the code is past its memory")
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "the code keeps nothing outside its state")
}
