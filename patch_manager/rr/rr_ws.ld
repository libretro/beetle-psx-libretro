OUTPUT_FORMAT("elf32-tradlittlemips")
SECTIONS
{
   /* patch memory (PATCH_MANAGER_MEM_BASE), past the FPS Unlock's Real
    * type's code (0x808D0000, to 0x808D6000 at most): what the code
    * keeps, its word the GTE reads first, then the buffers its copies of
    * the game's lists go in (rr_ws.c's RR_WS_HUD_BYTES and
    * RR_WS_LIST_BYTES), then the code */
   . = 0x808E0000;
   .state : { rr_ws = .; . += 0x100; rr_ws_hud_buf = .; . += 2 * 0x3000;
              rr_ws_list_buf = .; . += 2 * 0x9000; rr_ws_end = .; }
   . = 0x808F9000;
   .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) }
   ASSERT(. <= 0x80900000, "the code is past patch memory")
   /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.note*) *(.eh_frame*) }
   .bss : { *(.bss*) *(COMMON) }
   ASSERT(SIZEOF(.bss) == 0, "state goes in rr_ws, not in .bss")
}
