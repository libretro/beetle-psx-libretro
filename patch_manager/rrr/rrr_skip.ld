OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (PATCH_MANAGER_MEM_BASE), after Fast I/O's, which
    * ends below 0x80870000 (its own from 0x80860000).
    * tools/patch_manager/patch_manager_test.c checks that no two
    * patches of a game are given the same memory. */
   . = 0x80870000;
   .state : { rrr_skip = .; . += 0x10; }
   .text : { *(.text.entry) *(.text*) }
   ASSERT(. <= 0x80871000, "the code is past its memory")
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
}
