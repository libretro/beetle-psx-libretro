OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* The world map's Graphics Enhancements: the second MiB of the core's
    * patch memory. The code, its request and stack, then the land's
    * packets, the two frames' */
   . = 0x80900000;
   .text : { *(.text.entry) *(.text) *(.text.*) *(.rodata) *(.rodata.*) }
   ASSERT(. <= 0x80900800, "the code is past its memory")
   wm_redraw_flag = 0x8084E110;   /* wm.ld's: a picture of FPS Unlock's */
   wm_gfx_request = 0x80900800;
   wm_gfx_state   = 0x809008F0;   /* the patch's setting */
   wm_gfx_kept    = 0x80900900;   /* the game's $sp and $ra */
   wm_gfx_stack   = 0x80901000;
   wm_gfx_packets = 0x80901000;   /* 0x7f000 bytes each */
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .data : { *(.data*) }
   ASSERT(SIZEOF(.data) == 0, "the code keeps nothing outside its state")
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "the code keeps nothing outside its state")
}
