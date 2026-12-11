/* Memory-domain ownership during Lightrec's temporary isolated RAM window. */
#include <stdio.h>
#include <string.h>
#include <boolean.h>
#include "../../mednafen/psx/psx_mem.h"
#include "../../pgxp/pgxp_cpu.h"
#include "../../pgxp/pgxp_gpu.h"
#include "../../pgxp/pgxp_gte.h"
#include "../../pgxp/pgxp_main.h"
#include "../../pgxp/pgxp_mem.h"
#include "../../pgxp/pgxp_state.h"
#include "../../pgxp/pgxp_value.h"

#ifndef HAVE_LIGHTREC
#error This test needs HAVE_LIGHTREC for the isolated RAM window.
#endif

static unsigned checks, failures;
static uint32_t word = 0x0022000c;

static void check(int condition, const char *name)
{
   checks++;
   if (!condition) { failures++; fprintf(stderr, "FAIL %s\n", name); }
}

static void vertex(uint32_t address, float x, int depth, const char *name)
{
   OGLVertex output;
   PGXP_WriteCB(ReadMem(address), 0);
   PGXP_GetVertex(0, &word, &output, 0, 0);
   check(output.x == x && output.valid_w == depth, name);
}

int main(void)
{
   PGXP_value original = PGXP_value_zero, temporary;
   OGLVertex output;
   unsigned i;
   PGXP_Init();
   PGXP_SetModes(PGXP_MODE_MEMORY | PGXP_MODE_CPU | PGXP_MODE_GTE);
   SetValue(&original, word);
   original.x = 12.25f; original.y = 34.25f; original.z = 8;
   original.flags = VALID_012;
   temporary = original; temporary.x = 12.75f;
   WriteMem(&original, 0x1000);
   WriteMem(&original, 0xfffc);
   PGXP_CacheIsolation(1);
   WriteMem(&temporary, 0x1000);
   WriteMem(&temporary, 0xfffc);
   WriteMem(&temporary, 0x10000);
   WriteMem(&temporary, 0x1f800000);
   WriteMem(&temporary, 0x1f801810);
   PGXP_CPU_LW(1u << 16, word, 0x1000);
   PGXP_GTE_LWC2(14u << 16, word, 0x1000);
   PGXP_WriteCB(&CPU_reg[1], 0);
   PGXP_CacheIsolation(0);
   PGXP_GetVertex(0, &word, &output, 0, 0);
   check(output.x == 12.75f && output.valid_w,
         "already consumed command/register copy survives RAM restoration");
   check(CPU_reg[1].x == 12.75f, "already consumed CPU register survives");
   PGXP_GTE_SWC2(14u << 16, word, 0x11000);
   vertex(0x11000, 12.75f, 1, "already consumed GTE owner survives");
   vertex(0x1000, 12.25f, 1, "original RAM owner restored");
   vertex(0xfffc, 12.25f, 1, "last backed word restored");
   vertex(0x10000, 12.75f, 1, "first unbacked word remains updated");
   vertex(0x1f800000, 12.75f, 1, "scratchpad is a different domain");
   vertex(0x1f801810, 12.75f, 1, "register shadow is a different domain");
   for (i = 0; i < 3; i++)
   {
      PGXP_CacheIsolation(1); WriteMem(&temporary, 0x1000); PGXP_CacheIsolation(0);
      vertex(0x1000, 12.25f, 1, "repeated isolation preserves original owner");
   }
   PGXP_InitMem();
   PGXP_CacheIsolation(1); WriteMem(&temporary, 0x1000); PGXP_CacheIsolation(0);
   vertex(0x1000, 12.f, 0, "logically uninitialized original cannot revive stale bytes");
   WriteMem(&original, 0x1000);
   PGXP_CacheIsolation(1); WriteMem(&temporary, 0x1000);
   PGXP_InitMem();
   WriteMem(&temporary, 0x1000); WriteMem(&temporary, 0x10000);
   PGXP_CacheIsolation(0);
   vertex(0x1000, 12.f, 0, "reset invalidates the saved timeline");
   vertex(0x10000, 12.75f, 1, "unrelated fresh owner survives fallback");
   WriteMem(&original, 0x1000);
   PGXP_CacheIsolation(1);
   PGXP_SetModes(0); PGXP_SetModes(PGXP_MODE_MEMORY | PGXP_MODE_CPU);
   WriteMem(&temporary, 0x1000); PGXP_CacheIsolation(0);
   vertex(0x1000, 12.f, 0, "mode change cannot restore an old owner");
   WriteMem(&original, 0x1000);
   PGXP_CacheIsolation(1); WriteMem(&temporary, 0x1000); PGXP_Shutdown();
   PGXP_SetModes(PGXP_MODE_MEMORY | PGXP_MODE_CPU); PGXP_CacheIsolation(0);
   vertex(0x1000, 12.f, 0, "shutdown cannot restore an old owner");
   /* External writers invalidate both domains; untouched neighbors survive. */
   WriteMem(&original, 0x1000); WriteMem(&original, 0x1004);
   PGXP_CacheIsolation(1); WriteMem(&temporary, 0x1000);
   PGXP_InvalidateRAM(0x1000, 1, 0); PGXP_CacheIsolation(0);
   vertex(0x1000, 12.f, 0, "DMA range cannot revive a saved owner");
   vertex(0x1004, 12.25f, 1, "DMA range preserves saved neighboring owner");
   WriteMem(&original, 0x1000);
   PGXP_CacheIsolation(1); PGXP_InvalidateRAMWord(0x1000); PGXP_CacheIsolation(0);
   vertex(0x1000, 12.f, 0, "scattered DMA cannot revive a saved owner");
   vertex(0x1004, 12.25f, 1, "scattered DMA preserves saved neighboring owner");
   WriteMem(&original, 0xfff8); WriteMem(&original, 0xfffc); WriteMem(&original, 0x10000);
   PGXP_CacheIsolation(1); PGXP_InvalidateRAM(0xfffc, 2, 0); PGXP_CacheIsolation(0);
   vertex(0xfff8, 12.25f, 1, "boundary DMA preserves saved preceding owner");
   vertex(0xfffc, 12.f, 0, "boundary DMA clips the saved bitmap at64KB");
   vertex(0x10000, 12.f, 0, "boundary DMA still retires the active outside owner");
   WriteMem(&original, 0); WriteMem(&original, 0xfffc);
   PGXP_CacheIsolation(1); PGXP_InvalidateRAM(0, 2, 1); PGXP_CacheIsolation(0);
   vertex(0, 12.f, 0, "wrapped reverse DMA retires the saved first word");
   vertex(0xfffc, 12.25f, 1, "wrapped reverse DMA preserves the saved last word");
   WriteMem(&original, 0x1000);
   PGXP_CacheIsolation(1); PGXP_InvalidateRAM(0x1000, 0, 0); PGXP_CacheIsolation(0);
   vertex(0x1000, 12.25f, 1, "empty DMA preserves saved owners");
   PGXP_CacheIsolation(1); PGXP_InvalidateRAM(0, (PSX_RAM_SIZE_STANDARD / 4), 0); PGXP_CacheIsolation(0);
   vertex(0x1000, 12.f, 0, "whole RAM DMA cannot revive any saved owner");
   PGXP_SetModes(0); PGXP_CacheIsolation(1);
   PGXP_SetModes(PGXP_MODE_MEMORY | PGXP_MODE_CPU);
   WriteMem(&temporary, 0x1000); WriteMem(&temporary, 0x10000); PGXP_CacheIsolation(0);
   vertex(0x1000, 12.f, 0, "enabling tracking during isolation has no original snapshot");
   vertex(0x10000, 12.75f, 1, "new unrelated owner survives missing-snapshot fallback");
   WriteMem(&original, 0x1000);
   PGXP_CacheIsolation(1); WriteMem(&temporary, 0x1000); PGXP_CacheIsolation(0);
   vertex(0x1000, 12.25f, 1, "fresh snapshot recovers after missing-snapshot fallback");
   /* Isolation copies only the words the ownership bitmap holds: every
    * one of them, each to its own place, wherever it sits in a bitmap word. */
   {
      static unsigned char owner[64 * 1024 / 4];
      unsigned wrong = 0;
      PGXP_InitMem();
      memset(owner, 0, sizeof(owner));
      for (i = 0; i < 64 * 1024 / 4; i++)
      {
         PGXP_value v = original;
         /* Scattered, and the edges of the first bitmap words. */
         if (i % 37 && i != 31 && i != 32 && i != 63 && i != 64 && i != 16383)
            continue;
         v.x = (float)i;
         WriteMem(&v, i * 4);
         owner[i] = 1;
      }
      PGXP_CacheIsolation(1);
      for (i = 0; i < 64 * 1024 / 4; i++)
         WriteMem(&temporary, i * 4);
      PGXP_CacheIsolation(0);
      for (i = 0; i < 64 * 1024 / 4; i++)
      {
         const PGXP_value *v = ValidateAndBorrowMem(i * 4, word);
         if (owner[i] ? !(v->flags & VALID_0) || v->x != (float)i
                      : (v->flags & VALID_0) != 0)
            wrong++;
      }
      check(owner[31] && owner[32], "owners on both sides of a bitmap word");
      check(wrong == 0, "every scattered owner restored to its own word, no other");
   }
   /* Move the shadow layout to 8 MiB before taking a saved timeline.
    * A reverse DMA wrap must retire the last actual RAM word, without
    * retiring the old 2 MiB boundary or the following scratchpad domain. */
   PGXP_InitMem();
   if (!PGXP_MemorySetRAMSize(PSX_RAM_WINDOW_SIZE))
      return 1;
   WriteMem(&original, 0);
   WriteMem(&original, 0x1ffffc);
   WriteMem(&original, PSX_RAM_WINDOW_SIZE - 4);
   WriteMem(&temporary, 0x1f800000);
   PGXP_InvalidateRAM(0, 2, 1);
   vertex(0, 12.f, 0, "8 MiB reverse DMA retires first word");
   vertex(PSX_RAM_WINDOW_SIZE - 4, 12.f, 0, "8 MiB reverse DMA wraps at actual RAM size");
   vertex(0x1ffffc, 12.25f, 1, "8 MiB reverse DMA leaves 2 MiB boundary intact");
   vertex(0x1f800000, 12.75f, 1, "8 MiB reverse DMA does not touch scratchpad");
   WriteMem(&original, 0x1000);
   PGXP_CacheIsolation(1);
   WriteMem(&temporary, 0x1000);
   if (!PGXP_MemoryStateReserve(1) || !PGXP_MemoryStateSave(0))
      return 1;
   PGXP_InvalidateRAMWord(0x1000);
   PGXP_CacheIsolation(0);
   PGXP_MemoryStateLoad(0);
   vertex(0x1000, 12.75f, 1, "managed load restores the isolated active owner");
   PGXP_CacheIsolation(0);
   vertex(0x1000, 12.25f, 1, "leaving isolation uses the saved RAM owner");
   PGXP_MemoryStateRelease();

   /* Reuse a live page. A byte store changes only its metadata, so a
    * managed save must see the retirement even when the bits are equal. */
   WriteMem(&original, 0x1000);
   if (!PGXP_MemoryStateReserve(2) || !PGXP_MemoryStateSave(0))
      return 1;
   PGXP_CPU_SB(0, (uint8_t)word, 0x1000);
   if (!PGXP_MemoryStateSave(1))
      return 1;
   PGXP_MemoryStateLoad(0);
   vertex(0x1000, 12.25f, 1, "before byte store has the saved precise owner");
   PGXP_MemoryStateLoad(1);
   vertex(0x1000, 12.f, 0, "after byte store retains the saved retirement");
   PGXP_MemoryStateRelease();
   PGXP_InitMem();
   if (!PGXP_MemorySetRAMSize(PSX_RAM_SIZE_STANDARD))
      return 1;
   PGXP_Shutdown();
   printf("isolation checks=%u failures=%u\n", checks, failures);
   return failures != 0;
}
