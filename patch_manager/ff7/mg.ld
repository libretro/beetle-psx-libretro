OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* The minigames' part of the core's patch memory: 0x80860000 ..
    * 0x8087FFFF. The code, then the registers kept at a hook, then the
    * motorcycle's state (mg_gbike.c checks its size: below 0x8087E000)
    * and a stack its free work runs on */
   . = 0x80860000;
   .text : { *(.text.entry) *(.text) *(.text.*) *(.rodata) *(.rodata.*) }
   ASSERT(. <= 0x8086BE00, "the code is past its memory")
   mg_regs    = 0x8086BE00;
   mg_game_sp = 0x8086BF00;
   mg_call_fn = 0x8086BF04;
   mg_call_sp = 0x8086BF08;
   mg_call_ra = 0x8086BF0C;
   ASSERT(mg_regs >= 0x80868000 && mg_call_ra < 0x80878000,
          "mg_fps.S reaches the kept registers with %hi 0x8087")
   mg_gb      = 0x8086C000;
   mg_ch      = 0x8086C000;   /* the race's, a module of its own */
   mg_sb      = 0x8086C000;   /* the snowboard's */
   mg_cd      = 0x8086C000;   /* Fort Condor's */
   mg_jt      = 0x8086C000;   /* the roller coaster's */
   mg_sm      = 0x8086C000;   /* the submarine's */
   mg_stack   = 0x80880000;
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .data : { *(.data*) }
   ASSERT(SIZEOF(.data) == 0, "the code keeps nothing outside its state")
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "the code keeps nothing outside its state")
}
