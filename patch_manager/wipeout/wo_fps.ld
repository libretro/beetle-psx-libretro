OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* between the game's heap, which ends at 0x801f7000, and the lowest
    * the stack has been seen to reach, 0x801f9ce4 */
   . = 0x801f7800;
   .state : { wo = .; . += 0x500; }
   /* .ext: what later versions add, after the first version's words */
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) *(.ext) }
   /* .ext2: added code that the memory above does not hold, in a stretch
    * of the game's own code nothing in the game reaches (gen.py) */
   .ext2 0x800613b4 : { *(.ext2) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
}
