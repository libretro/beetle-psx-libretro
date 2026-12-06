OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (PATCH_MANAGER_MEM_BASE): what the code keeps, the
    * frame its picture between ticks is made in, then the code */
   . = 0x80800000;
   .state : { rr_shots = .; . += 0x400; rr_shots_now = .; . += 0x400;
              rr_shots_star_y = .; . += 0x800;
              rr_shots_frame = .; . += 0xf000; }
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
}
