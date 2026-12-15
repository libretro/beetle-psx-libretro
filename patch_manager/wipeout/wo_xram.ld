OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (patch_manager.h), which this game's other patches
    * leave alone: the setting's word, then the code */
   . = 0x80800000;
   .state : { wo_xram = .; . += 0x10; }
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /* a request to the core for a stretch of the disc
    * (PATCH_MANAGER_READ_PORT), past the code so that the code keeps the
    * address it has had */
   . = ALIGN(4);
   wo_xram_req = .;
   . += 0x20;
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
}
