#ifndef _PGXP_PLAIN_H_
#define _PGXP_PLAIN_H_

/* The interpreter's loads and stores with PGXP on. Nearly all of them have
 * nothing for it: a register with no precise value goes to memory that has
 * none, or memory that has none to a register. These find that out from the
 * word's bit (PGXP_MemInitialized) and the register's flags, in place, and
 * leave what pgxp_cpu.c's functions would to every reader; all others, and
 * all with the CPU mode, whose arithmetic makes coordinates of plain
 * numbers, are those functions' (pgxp_mem.c's PlainIsPlain). The dynarec's
 * compiled code does the same (rec_pgxp_plain_access). */

#include "pgxp_cpu.h"
#include "pgxp_mem.h"
#include "pgxp_value.h"
#include "../mednafen/psx/psx_mem.h"

/* The loaded value on its way to the register (pgxp_cpu.c) */
extern PGXP_value pgxp_pending_load;
extern uint32_t pgxp_pending_load_reg;

/* Nonzero for a word of RAM or the scratchpad with no entry. 0 says no more
 * than that it takes PGXP_MemIsPlain() to tell. */
static INLINE uint32_t PGXP_WordIsPlain(uint32_t addr)
{
	uint32_t word;
	if ((addr & 0xc0000000u) == 0x80000000u)
		addr &= 0x1fffffffu;
	if (addr < PSX_RAM_WINDOW_SIZE)
		word = (addr >> 2) & (PGXP_RAMWordCount - 1);
	else if (addr - 0x1f800000u < 0x400u)
		word = PGXP_RAMWordCount + ((addr - 0x1f800000u) >> 2);
	else
		return 0;
	return ~(PGXP_MemInitialized[word >> 5] >> (word & 31)) & 1;
}

/* LW from a device's register, straight to the register: there is no entry
 * for any but the GPU's port (pgxp_mem.c, IsDeviceWord) */
static INLINE void PGXP_LoadDeviceWord(uint32_t instr, uint32_t value,
		uint32_t addr)
{
	if (!(PGXP_GetModes() & PGXP_MODE_CPU)
			&& (addr & 0x1fffffffu) != 0x1f801810u)
	{
		const uint32_t reg = (instr >> 16) & 31;
		if (reg)
		{
			CPU_reg[reg].flags = 0;
			CPU_reg[reg].count = 0;
		}
	}
	else
		PGXP_CPU_LW(instr, value, addr);
}

/* LW */
static INLINE void PGXP_LoadWord(uint32_t instr, uint32_t value, uint32_t addr)
{
	if (!(PGXP_GetModes() & PGXP_MODE_CPU) && PGXP_WordIsPlain(addr))
	{
		pgxp_pending_load_reg   = (instr >> 16) & 31;
		pgxp_pending_load.flags = 0;
		pgxp_pending_load.count = 0;
	}
	else
		PGXP_CPU_LoadDelayed(instr, value, addr);
}

/* LH and LHU, the value extended: a whole number with no lower half. Its
 * upper one is `upper`, 0 or -1 */
static INLINE void PGXP_LoadHalf(uint32_t instr, uint32_t value, uint32_t addr,
		float upper)
{
	if (!(PGXP_GetModes() & PGXP_MODE_CPU) && PGXP_WordIsPlain(addr))
	{
		pgxp_pending_load_reg          = (instr >> 16) & 31;
		pgxp_pending_load.y            = upper;
		pgxp_pending_load.flags        = 0;
		pgxp_pending_load.compFlags[1] = VALID;
		pgxp_pending_load.count        = 0;
		pgxp_pending_load.value        = value;
	}
	else
		PGXP_CPU_LoadDelayed(instr, value, addr);
}

/* LB and LBU: no value wherever it is from */
static INLINE void PGXP_LoadByte(uint32_t instr, uint32_t value, uint32_t addr)
{
	if (!(PGXP_GetModes() & PGXP_MODE_CPU))
	{
		pgxp_pending_load_reg   = (instr >> 16) & 31;
		pgxp_pending_load.flags = 0;
		pgxp_pending_load.count = 0;
	}
	else
		PGXP_CPU_LoadDelayed(instr, value, addr);
}

static INLINE void PGXP_StoreWord(uint32_t instr, uint32_t value, uint32_t addr)
{
	if (       CPU_reg[(instr >> 16) & 31].flags
			|| (PGXP_GetModes() & PGXP_MODE_CPU)
			|| !PGXP_WordIsPlain(addr))
		PGXP_CPU_SW(instr, value, addr);
}

static INLINE void PGXP_StoreHalf(uint32_t instr, uint32_t value, uint32_t addr)
{
	PGXP_value *source = &CPU_reg[(instr >> 16) & 31];
	if (       (source->flags & ~(uint32_t)VALID_1)
			|| (PGXP_GetModes() & PGXP_MODE_CPU)
			|| !PGXP_WordIsPlain(addr))
		PGXP_CPU_SH(instr, (uint16_t)value, addr);
	else
		/* (PGXP_CPU_SH: a half that is none has its number from here) */
		source->value = (source->value & 0xffff0000u) | (value & 0xffffu);
}

static INLINE void PGXP_StoreByte(uint32_t instr, uint32_t value, uint32_t addr)
{
	if ((PGXP_GetModes() & PGXP_MODE_CPU) || !PGXP_WordIsPlain(addr))
		PGXP_CPU_SB(instr, (uint8_t)value, addr);
}

#endif
