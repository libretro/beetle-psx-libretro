OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* In the core's patch memory (PATCH_MANAGER_MEM_BASE, 0x80800000),
    * which no code on the disc addresses: the game's memory is written
    * only at the words in the core's tables. The state, then the code */
   . = 0x80800000;
   .state : { ff = .; . += 0x40; }
   .text : { *(.text.entry) *(.text) *(.text.*) *(.rodata) *(.rodata.*) }
   ASSERT(. <= 0x80808000, "the code is past its memory")
   /* the field's builder (ff_build.c): its state, and a stack its free
    * work runs on; past them the test bench's pictures (0x80840000) */
   /* the registers the game's logic left, while the builder runs */
   fb_regs = 0x8080F000;
   /* two words, 0 but while the builder draws (ff_fps.S) */
   ff_hooks = 0x8080F100;
   /* the vertical blank's callback (ff_blank.c) */
   ff_blank_regs = 0x8080F200;
   ff_blank_req = 0x8080F210;
   ff_menu_last = 0x8080F220;
   ff_credits = 0x8080F230;
   ff_blank_stack = 0x8080FFF0;
   /* the two lists of a menu, packet by packet, 8 KiB */
   ff_menu_pair = 0x8080C000;
   fb = 0x80810000;
   fb_stack = 0x80830000;
   fb_stack2 = 0x80838000;
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .data : { *(.data*) }
   ASSERT(SIZEOF(.data) == 0, "the code keeps nothing outside its state")
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "the code keeps nothing outside its state")
}
