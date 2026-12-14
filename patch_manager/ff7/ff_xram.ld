OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* The top of the core's patch memory, past where the battle's stack
    * reaches (bt_fps.ld, bt_stack 0x808FF000): the field's part is below
    * 0x80840000, the world map's below 0x80860000, the minigames' below
    * 0x80880000 and the battle's below 0x808FF000 (README 2.3) */
   . = 0x808FF000;
   .state : { ff_xram = .; . += 0x40; }
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   ASSERT(. <= 0x80900000, "the code is past its memory")
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "the code keeps nothing outside its state")
}
