/***************************************************************************
*   Copyright (C) 2016 by iCatButler                                      *
*                                                                         *
*   This program is free software; you can redistribute it and/or modify  *
*   it under the terms of the GNU General Public License as published by  *
*   the Free Software Foundation; either version 2 of the License, or     *
*   (at your option) any later version.                                   *
*                                                                         *
*   This program is distributed in the hope that it will be useful,       *
*   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
*   GNU General Public License for more details.                          *
*                                                                         *
*   You should have received a copy of the GNU General Public License     *
*   along with this program; if not, write to the                         *
*   Free Software Foundation, Inc.,                                       *
*   51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.           *
***************************************************************************/

/**************************************************************************
*	pgxp_mem.h
*	PGXP - Parallel/Precision Geometry Xform Pipeline
*
*	Created on: 07 Jun 2016
*      Author: iCatButler
***************************************************************************/

#ifndef _PGXP_MEM_H_
#define _PGXP_MEM_H_

#ifdef __cplusplus
extern "C" {
#endif


#include <boolean.h>
#include "pgxp_types.h"

   /* Change the layout only between content sessions, with states released. */
   bool PGXP_MemorySetRAMSize(uint32_t ram_size);
   /* Logical ownership bits. Readers must resolve entries through this module;
    * raw shadow bytes can outlive their owner after reset or a DMA write. */
   extern uint32_t PGXP_MemInitialized[];
   extern uint32_t PGXP_RAMWordCount;
#ifdef HAVE_LIGHTREC
   /* Written only by the memory module; DMA tests this rare state inline. */
   extern int PGXP_IsolatedRAMValid;
   void PGXP_InvalidateIsolatedRAMWord(uint32_t addr);
#endif

   void PGXP_MarkRAMWordDirty(uint32_t word);

   /* A DMA destination in main RAM (already masked to the active size). */
   static inline void PGXP_InvalidateRAMWord(uint32_t addr)
   {
      uint32_t word = addr >> 2;
      uint32_t mask = (uint32_t)1 << (word & 31);
      if (word >= PGXP_RAMWordCount)
         return;
      if (PGXP_MemInitialized[word >> 5] & mask)
      {
         PGXP_MemInitialized[word >> 5] &= ~mask;
         PGXP_MarkRAMWordDirty(word);
      }
#ifdef HAVE_LIGHTREC
      if (PGXP_IsolatedRAMValid)
         PGXP_InvalidateIsolatedRAMWord(addr);
#endif
   }

   void PGXP_InvalidateRAM(uint32_t addr, uint32_t words, int decrement);
   void PGXP_InvalidateMem(uint32_t addr);
#ifdef HAVE_LIGHTREC
   void PGXP_CacheIsolation(int isolated);
#endif

   void PGXP_InitMem(void);

   uint32_t		PGXP_ConvertAddress(uint32_t addr);
   PGXP_value*	PGXP_MemEntries(uint32_t addr);
   uint8_t*		PGXP_MemChanged(uint32_t *shift);

   PGXP_value* GetPtr(uint32_t addr);
   PGXP_value* ReadMem(uint32_t addr);
   /* Direct mutations must dirty their managed-state page. */
   PGXP_value* PGXP_GetMemForWrite(uint32_t addr);

   void ValidateAndCopyMem(PGXP_value* dest, uint32_t addr, uint32_t value);
   /* As ValidateAndCopyMem, the entry lent rather than copied: valid
    * until the next PGXP memory write */
   const PGXP_value* ValidateAndBorrowMem(uint32_t addr, uint32_t value);
   void ValidateAndCopyMem16(PGXP_value* dest, uint32_t addr, uint32_t value, int sign);

   void WriteMem(PGXP_value* value, uint32_t addr);
   /* Nonzero for a word with no entry, where that says all (no CPU mode) */
   int PGXP_MemIsPlain(uint32_t addr);
   void WriteMem16(PGXP_value* src, uint32_t addr);

#ifdef __cplusplus
}
#endif

#endif//_PGXP_MEM_H_
