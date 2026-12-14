/* Mednafen - Multi-system Emulator
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#ifdef _WIN32
#include <compat/msvc.h>
#endif

#include <boolean.h>

#include "mednafen.h"

#include "settings.h"
#include "mempatcher.h"

#include <libretro.h>
#include "psx/cpu.h"
#include "psx/psx.h"
#include "psx/psx_mem.h"

extern retro_log_printf_t log_cb;

/* Keep each slot's decoded commands contiguous and in execution order.
 * The table can grow when the frontend installs a cheat. The per-frame
 * pass uses the existing table without allocating. */
static MemoryPatch *cheats;
static size_t       cheats_count;
static size_t       cheats_cap;
static bool         CheatsActive = true;
/* Between MDFNMP_Init and MDFNMP_Kill: the console's RAM is there */
static bool         cheats_ram_ready;

static bool cheats_reserve(size_t count)
{
   const size_t max_count = SIZE_MAX / sizeof(*cheats);
   size_t new_cap;
   MemoryPatch *new_items;

   if (count <= cheats_cap)
      return true;
   if (count > max_count)
      return false;

   new_cap = cheats_cap <= max_count / 2 ? cheats_cap * 2 : max_count;
   if (new_cap < count)
      new_cap = count;
   new_items = (MemoryPatch *)realloc(cheats, new_cap * sizeof(*cheats));
   if (!new_items)
      return false;
   cheats = new_items;
   cheats_cap = new_cap;
   return true;
}

static void cheats_free(void)
{
   free(cheats);
   cheats       = NULL;
   cheats_count = 0;
   cheats_cap   = 0;
}

void MemoryPatch_Init(MemoryPatch *p)
{
   memset(p, 0, sizeof(*p));
   p->mltpl_count = 1;
}

void MDFNMP_Init(void)
{
   CheatsActive     = MDFN_GetSettingB("cheats");
   cheats_ram_ready = true;
}

void MDFNMP_Kill(void)
{
   cheats_ram_ready = false;
   cheats_free();
}

static bool CheatRAMMapped(uint32_t addr, unsigned length)
{
   uint32_t last = addr + length - 1;
   return last < PSX_RAM_WINDOW_SIZE || PATCH_MEM_HAS(last);
}

static uint32_t ReadCheatValue(uint32_t addr, unsigned length)
{
   uint32_t value = 0;
   unsigned i;

   if (length == 4 && !(addr & 3U))
      return PSX_MemPeek32(addr);
   for (i = 0; i < length; i++)
      value |= (uint32_t)PSX_MemPeek8(addr + i) << (8 * i);
   return value;
}

static void WriteCheatValue(uint32_t addr, uint32_t old_value, uint32_t value,
      unsigned length, bool periodic)
{
   const uint32_t first = addr & ~3U;
   const uint32_t last = (addr + length - 1) & ~3U;
   const uint32_t changed = old_value ^ value;
   bool first_changed = changed != 0;
   bool last_changed = false;
   unsigned i;

   if (!changed)
      return;
   if (first != last)
   {
      const unsigned low_bits = (4U - (addr & 3U)) * 8U;
      first_changed = (changed & ((1U << low_bits) - 1U)) != 0;
      last_changed = (changed >> low_bits) != 0;
   }
   if (periodic && first_changed && first < PSX_RAM_WINDOW_SIZE)
      CPU_KeepRAMWrite(first & PSX_RAMMask());
   if (periodic && last_changed && last < PSX_RAM_WINDOW_SIZE)
      CPU_KeepRAMWrite(last & PSX_RAMMask());
   for (i = 0; i < length; i++)
      if ((uint8_t)(changed >> (8 * i)))
         PSX_MemPoke8(addr + i, (uint8_t)(value >> (8 * i)));

   /* A byte already at the requested value must leave its cached word alone. */
   /* Lightrec handles normal RAM and Patch Manager memory separately. */
   if (first_changed && last_changed && last != PSX_PATCH_MEM_BASE)
      CPU_CodeWritten(0x80000000U | first, 2);
   else
   {
      if (first_changed)
         CPU_CodeWritten(0x80000000U | first, 1);
      if (last_changed)
         CPU_CodeWritten(0x80000000U | last, 1);
   }
}

static void RestoreCheat(const MemoryPatch *patch)
{
   /* The code supplies both values. The current RAM value determines
    * whether to restore, including after a savestate load. */
   if (CheatsActive && cheats_ram_ready && patch->status && patch->restore &&
       patch->compare != patch->val &&
       CheatRAMMapped(patch->addr, patch->length))
   {
      bool replace_live = ReadCheatValue(patch->addr, patch->length) == patch->val;
      CPU_ReplaceKeptRAM(patch->addr, (uint32_t)patch->val,
            (uint32_t)patch->compare, patch->length, replace_live);
      if (replace_live)
         WriteCheatValue(patch->addr, (uint32_t)patch->val, (uint32_t)patch->compare,
               patch->length, false);
   }
}

void MDFN_FlushGameCheats(int nosave)
{
   size_t i;

   (void)nosave;
   for (i = cheats_count; i > 0; i--)
      RestoreCheat(&cheats[i - 1]);
   cheats_count = 0;
}

MemoryPatch *MDFNI_StageCheat(size_t n)
{
   if (n > SIZE_MAX - cheats_count - 1 || !cheats_reserve(cheats_count + n + 1))
      return NULL;
   return cheats + cheats_count + n;
}

static void cheats_reverse(MemoryPatch *p, size_t n)
{
   size_t i;
   for (i = 0; i < n / 2; i++)
   {
      MemoryPatch t    = p[i];
      p[i]             = p[n - 1 - i];
      p[n - 1 - i]     = t;
   }
}

bool MDFNI_CommitCheats(unsigned owner_index, size_t count)
{
   MemoryPatch *staged = cheats + cheats_count;
   size_t first = 0;
   size_t end;
   size_t tail;
   size_t i;

   /* Slot index defines precedence, even after disable and re-enable. */
   while (first < cheats_count && cheats[first].owner_index < owner_index)
      first++;
   end = first;
   while (end < cheats_count && cheats[end].owner_index == owner_index)
      end++;
   /* Commands are zero-initialized, so equal slots are equal bytes. */
   if (count == end - first &&
       (!count || !memcmp(cheats + first, staged, count * sizeof(*cheats))))
      return true;

   for (i = end; i > first; i--)
      RestoreCheat(&cheats[i - 1]);
   tail = cheats_count - end;
   /* The old slot's room goes; the staged slot then moves ahead of the
    * slots after it. Appending a new last slot moves nothing. */
   if (end != first)
      memmove(cheats + first, cheats + end, (tail + count) * sizeof(*cheats));
   if (tail && count)
   {
      cheats_reverse(cheats + first, tail);
      cheats_reverse(cheats + first + tail, count);
      cheats_reverse(cheats + first, tail + count);
   }
   cheats_count = first + count + tail;
   return true;
}

/*
 Condition format(ws = white space):

  <variable size><ws><endian><ws><address><ws><operation><ws><value>
	  [,second condition...etc.]

  Value should be unsigned integer, hex(with a 0x prefix) or
  base-10.

  Operations: >=, <=, >, <, ==, !=, & (AND nonzero), !& (AND zero),
              ^, !^, |, !|

  Full example:

  2 L 0xADDE == 0xDEAD, 1 L 0xC000 == 0xA0
*/
static bool TestConditions(const char *string)
{
   char         address[64];
   char         operation[64];
   char         value[64];
   char         endian;
   unsigned int bytelen;
   bool         passed = true;

   while (passed)
   {
      uint32_t v_address;
      uint64_t v_value;
      uint64_t value_at_address;
      unsigned int x;

      if (sscanf(string, "%u %c %63s %63s %63s",
                 &bytelen, &endian, address, operation, value) != 5)
         return false;
      if (address[0] == '0' && address[1] == 'x')
         v_address = strtoul(address + 2, NULL, 16);
      else
         v_address = strtoul(address, NULL, 10);

      if (value[0] == '0' && value[1] == 'x')
         v_value = strtoull(value + 2, NULL, 16);
      else
         v_value = strtoull(value, NULL, 0);

      value_at_address = 0;
      for (x = 0; x < bytelen; x++)
      {
         unsigned int shiftie = (endian == 'B') ? (bytelen - 1 - x) * 8 : x * 8;
         value_at_address |= (uint64_t)PSX_MemPeek8(v_address + x) << shiftie;
      }

      if      (!strcmp(operation, ">="))  { if (!(value_at_address >= v_value)) passed = false; }
      else if (!strcmp(operation, "<="))  { if (!(value_at_address <= v_value)) passed = false; }
      else if (!strcmp(operation, ">"))   { if (!(value_at_address >  v_value)) passed = false; }
      else if (!strcmp(operation, "<"))   { if (!(value_at_address <  v_value)) passed = false; }
      else if (!strcmp(operation, "==")) { if (!(value_at_address == v_value)) passed = false; }
      else if (!strcmp(operation, "!=")) { if (!(value_at_address != v_value)) passed = false; }
      else if (!strcmp(operation, "&"))   { if (!(value_at_address &  v_value)) passed = false; }
      else if (!strcmp(operation, "!&"))  { if  ((value_at_address &  v_value)) passed = false; }
      else if (!strcmp(operation, "^"))   { if (!(value_at_address ^  v_value)) passed = false; }
      else if (!strcmp(operation, "!^"))  { if  ((value_at_address ^  v_value)) passed = false; }
      else if (!strcmp(operation, "|"))   { if (!(value_at_address |  v_value)) passed = false; }
      else if (!strcmp(operation, "!|"))  { if  ((value_at_address |  v_value)) passed = false; }

      string = strchr(string, ',');
      if (!string)
         break;
      string++;
   }

   return passed;
}

void MDFNMP_ApplyPeriodicCheats(void)
{
   size_t ci;
   bool skip_block = false;
   unsigned block_owner = 0;

   if (!CheatsActive)
      return;

   for (ci = 0; ci < cheats_count; ci++)
   {
      MemoryPatch *chit = &cheats[ci];

      if (!chit->status)
         continue;

      /* An unterminated block ends with its libretro cheat slot. */
      if (skip_block && chit->owner_index != block_owner)
         skip_block = false;
      if (chit->type == 'E')
         skip_block = false;
      if (skip_block)
         continue;
      if (chit->type == 'B')
      {
         skip_block = !CheatRAMMapped(chit->addr, 4) ||
            (chit->conditions[0] && !TestConditions(chit->conditions)) ||
            ReadCheatValue(chit->addr, 4) != chit->val;
         block_owner = chit->owner_index;
         continue;
      }
      if (chit->type != 'R' && chit->type != 'A' && chit->type != 'T' &&
          chit->type != 'M')
         continue;
      if (chit->conditions[0] != 0 && !TestConditions(chit->conditions))
         continue;
      if (chit->type == 'M')
      {
         if (chit->compare != chit->val &&
             CheatRAMMapped(chit->addr, chit->length) &&
             ReadCheatValue(chit->addr, chit->length) == chit->compare)
            WriteCheatValue(chit->addr, (uint32_t)chit->compare,
                  (uint32_t)chit->val, chit->length, true);
         continue;
      }
      {
         uint32_t mltpl_count   = chit->mltpl_count;
         uint32_t mltpl_addr    = chit->addr;
         uint32_t mltpl_val     = (uint32_t)chit->val;
         uint32_t copy_src_addr = chit->copy_src_addr;

         while (mltpl_count--)
         {
            unsigned length = chit->length;
            /* Legacy byte-wise writes can reach the last mapped byte even
             * if the next byte is unmapped. A 90 write needs all four. */
            if (length == 2 && !CheatRAMMapped(mltpl_addr, 2))
               length = 1;
            if (CheatRAMMapped(mltpl_addr, length))
            {
               uint32_t current = ReadCheatValue(mltpl_addr, length);
               uint32_t value = mltpl_val;
               if (chit->type == 'A')
                  value += current;
               else if (chit->type == 'T')
                  value = PSX_MemPeek8(copy_src_addr);
               value &= UINT32_MAX >> (32 - length * 8);
               WriteCheatValue(mltpl_addr, current, value, length, true);
            }
            mltpl_addr    += chit->mltpl_addr_inc;
            mltpl_val     += chit->mltpl_val_inc;
            copy_src_addr += chit->copy_src_addr_inc;
         }
      }
   }
}
