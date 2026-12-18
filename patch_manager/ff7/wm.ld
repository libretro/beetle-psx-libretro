OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* The world map's part of the core's patch memory: 0x80840000 ..
    * 0x8085FFFF. The code, then the registers kept at a hook, the
    * builder's state and the stacks its free work runs on */
   . = 0x80840000;
   .text : { *(.text.entry) *(.text) *(.text.*) *(.rodata) *(.rodata.*) }
   ASSERT(. <= 0x8084C000, "the code is past its memory")
   /* wm_fps.S reaches the words below with %hi 0x8085 and a negative %lo */
   wm_regs    = 0x8084E000;   /* the registers a hook of the wait kept */
   wm_game_sp = 0x8084E100;
   wm_call_fn = 0x8084E104;
   wm_call_sp = 0x8084E108;
   wm_call_ra = 0x8084E10C;
   wm_redraw_flag = 0x8084E110;
   wm_env_word    = 0x8084E114;
   wm_step_odd    = 0x8084E118;   /* the Real type: every second tick */
   wm_regs2   = 0x8084E200;   /* the model hook's, in the builder's draw */
   wm_state   = 0x80850000;
   wm_stack   = 0x8085E000;
   wm_stack2  = 0x80860000;
   ASSERT(wm_call_ra >= 0x80848000 && wm_regs2 + 0x100 <= 0x80858000,
          "wm_fps.S reaches the kept registers with %hi 0x8085")
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .data : { *(.data*) }
   ASSERT(SIZEOF(.data) == 0, "the code keeps nothing outside its state")
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "the code keeps nothing outside its state")
}
