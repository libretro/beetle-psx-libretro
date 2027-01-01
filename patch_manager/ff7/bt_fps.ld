OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* The battle's part (bt_build.c) in the core's patch memory: code,
    * then its state and the stack its free work runs on. 0x80880000 ..
    * 0x808FF000 is the battle's (ff7/FINDINGS.md); the field's part is
    * below 0x80840000, and the top past the stack is the expansion RAM
    * patch's (ff_xram.ld) */
   . = 0x80880000;
   .text : { *(.text.entry) *(.text) *(.text.*) *(.rodata) *(.rodata.*) }
   ASSERT(. <= 0x8088b000, "the code is past its memory")
   bt_regs = 0x8088b000;   /* 34 words each */
   bt_face_req = 0x8088b090;   /* PATCH_MANAGER_FACES_PORT's */
   bt_regs2 = 0x8088b100;
   bt_face_on = 0x8088b190;    /* nonzero while a build runs */
   bt = 0x8088b200;
   bt_stack = 0x808ff000;
   /* the frame's build runs below the hooks' stack: a redraw's hooks
    * (bt_pre) start their own at bt_stack while the build's frames are
    * live */
   bt_build_stack = 0x808fd000;
   ASSERT(bt_build_stack <= bt_stack - 0x1000,
      "the build's stack must lie below the hooks'")
   ASSERT(bt_build_stack - 0x4000 >= 0x808f9000,
      "the build's stack must keep clear of the state")
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .data : { *(.data*) }
   ASSERT(SIZEOF(.data) == 0, "the code keeps nothing outside its state")
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "the code keeps nothing outside its state")
}
