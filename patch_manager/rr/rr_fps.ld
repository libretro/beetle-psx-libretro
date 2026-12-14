OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* 0x801ee000 to 0x801f8000 was earlier versions': see
    * old_code_addresses in patch_manager.h. Nothing the game does from
    * power-on, its loading and the game it plays meanwhile included,
    * touches 0x801edb40 to 0x801ffb18 */
   . = RRA_FPS_STATE;
   .state : { rr = .; . += 0x1000; rr_gal = .; . += 0x100; }
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
}
