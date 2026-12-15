OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (PATCH_MANAGER_MEM_BASE), clear of the game played
    * while it loads below 0x80811000, of Geometry Correction at
    * 0x80820008 and of Graphics Enhancements from 0x80880000.
    * tools/patch_manager/patch_manager_test.c checks that no two
    * patches of a game are given the same memory. */
   . = 0x80840000;
   .state : { rr_fio = .; . += 0x20; }
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   ASSERT(. <= 0x80850000, "the code is past its memory")
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "the code keeps nothing outside its state")
}
