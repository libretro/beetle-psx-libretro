#ifndef __MDFN_PSX_PSX_MEM_H
#define __MDFN_PSX_PSX_MEM_H

#include "../masmem.h"

/* MainRAM (2 or 8 MB), BIOSROM (512 KB), ScratchRAM (1 KB) singletons.
 * Defined in libretro.c, used by every memory-touching TU.  C TUs
 * use the MASMEM_* helpers from masmem.h directly; the C-accessor
 * forwarders that lived here during the cpu.c -> .c conversion are
 * gone now that every consumer is in C.
 *
 * PIOMem (64 KB) is also a MultiAccessSizeMem instance but only
 * libretro.c touches it; no extern needed here. */

#define PSX_RAM_SIZE_STANDARD 0x200000
#define PSX_RAM_WINDOW_SIZE   0x800000

extern MultiAccessSizeMem *MainRAM;
extern MultiAccessSizeMem *BIOSROM;
extern MultiAccessSizeMem *ScratchRAM;

/* Patch memory: 2 MiB of core-provided RAM at physical 0x00800000
 * (KUSEG 0x00800000, KSEG0 0x80800000, KSEG1 0xA0800000), just past
 * the 8 MB main RAM mirror area.  It exists only while a Patch Manager
 * game is loaded; PatchMem is NULL otherwise and the bus behaves as on
 * real hardware.  Game code never addresses it, so Patch Manager code
 * and state placed there can't be overwritten by the game.  Readable,
 * writable and executable from the CPU (interpreter and lightrec), and
 * reachable by GPU/OTC DMA. */
#define PSX_PATCH_MEM_BASE 0x00800000u
#define PSX_PATCH_MEM_SIZE 0x00200000u

extern MultiAccessSizeMem *PatchMem;

/* A (any segment, or a 24-bit DMA address) lies in mapped patch memory. */
#define PATCH_MEM_HAS(A) (PatchMem && \
      (((A) & 0x1FFFFFFFu) - PSX_PATCH_MEM_BASE) < PSX_PATCH_MEM_SIZE)
#define PATCH_MEM_OFFSET(A) ((A) & (PSX_PATCH_MEM_SIZE - 1))

/* MainRAM->size - 1, set as content loads, before any CPU, DMA or
 * debugger access: one load on the bus paths, not two */
extern uint32_t psx_main_ram_mask;

static INLINE uint32_t PSX_RAMMask(void)
{
   return psx_main_ram_mask;
}

#endif
