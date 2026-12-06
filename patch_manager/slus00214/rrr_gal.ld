OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (PATCH_MANAGER_MEM_BASE): what the code keeps, the
    * frame its picture between ticks is made in, then the code */
   . = 0x80800000;
   .state : { rrr_shots = .; . += 0x400; rrr_shots_now = .; . += 0xc00;
              rrr_shots_frame = .; . += 0x1f000; }
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
}
