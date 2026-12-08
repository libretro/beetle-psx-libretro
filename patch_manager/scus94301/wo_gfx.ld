OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (PATCH_MANAGER_MEM_BASE): what this code keeps, its
    * pools and tables among it, then the code */
   . = 0x80840000;
   .state : { wo_gfx = .; . += 0x80000; }
   /* struct wo_gfx's half, which wo_gfx_stubs.S reads */
   wo_gfx_half = wo_gfx + 8;
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "state goes in wo_gfx, not in .bss")
}
