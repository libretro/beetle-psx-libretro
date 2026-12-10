#include <string.h>

#include "pgxp_mem.h"
#include <stdlib.h>
#include "pgxp_state.h"
#include "pgxp_cpu.h"
#include "pgxp_gte.h"
#include "pgxp_value.h"
#include "../mednafen/psx/psx_mem.h"

#include "mednafen/psx/psx_mem.h"

/* Keep the standard shadow in static storage. Allocate the larger shadow
 * when expanded RAM is selected, before any CPU mode can use it. */
#define USER_MEM_STANDARD (PSX_RAM_SIZE_STANDARD / 4)
#define USER_MEM_MAX      (PSX_RAM_WINDOW_SIZE / 4)
#define SCRATCH_MEM_COUNT (1024 / 4)
#define REGISTER_MEM_COUNT (0x2000 / 4)
/* Patch memory (PSX_PATCH_MEM_BASE, mapped only while a Patch Manager
 * game is loaded), last: a patch that builds the game's primitives there
 * keeps their precise vertices as the game's own RAM does. Static and
 * left untouched (all zero) until a patch's store reaches it. */
#define PATCH_SHADOW_COUNT (PSX_PATCH_MEM_SIZE / 4)

static PGXP_value StandardUserMem[USER_MEM_STANDARD];
static PGXP_value *UserMem = StandardUserMem;
static PGXP_value ScratchMem[SCRATCH_MEM_COUNT];
static PGXP_value RegisterMem[REGISTER_MEM_COUNT];
static PGXP_value pgxp_patch_shadow[PATCH_SHADOW_COUNT];
/* pgxp_patch_shadow may hold something PGXP_InitMem must clear */
static bool pgxp_patch_shadow_used;

#define PGXP_MEM_TOTAL_MAX (USER_MEM_MAX + SCRATCH_MEM_COUNT + \
		REGISTER_MEM_COUNT + PATCH_SHADOW_COUNT)

/* One-way "ever PGXP-written" bitmap over the packed address space,
 * one bit per shadow word (~64 KB total, L2-resident).
 *
 * The shadow arrays above total ~14.4 MB of 28-byte entries walked in
 * lockstep with guest loads, but for most games the overwhelming
 * majority of guest words are never stored through a PGXP-tracked
 * path: their entries stay exactly as PGXP_InitMem's memset left them
 * (all zero), and the 28-byte read on every guest load is pure L2/L3
 * traffic for a predetermined answer.  A clear bit proves the entry
 * is that memset zero, so the load path can synthesize the identical
 * result without touching the entry's cache line at all.
 *
 * Invariants that make this bit-exact rather than approximate:
 *   - The ONLY mutation paths into the arrays are WriteMem and
 *     WriteMem16 (InvalidStore funnels through WriteMem; ReadMem /
 *     GetPtr consumers in pgxp_cpu.c are read-only), and both set
 *     the bit before writing.
 *   - Validate()/MaskValidate() on an all-zero entry are no-ops
 *     (flags &= x on flags == 0), so the skipped array access could
 *     never have changed the entry either.
 *   - The bit is never cleared except by PGXP_InitMem, matching the
 *     lifetime of the memset.  Entries that were written once keep
 *     taking the full path even after invalidation - conservative,
 *     but the touched set (stack, vertex scratch) stays small.
 * Ordinary savestates leave these shadows out. Managed states keep the
 * bitmap with the shadow pages so it describes the same execution point. */
static uint32_t MemEverWritten[(PGXP_MEM_TOTAL_MAX + 31) / 32];

#define PGXP_MEMORY_WORDS 128
#define PGXP_MEMORY_PAGES_MAX (PGXP_MEM_TOTAL_MAX / PGXP_MEMORY_WORDS)

/* Shared pages hold one 128-entry stretch of the shadow with its
 * MemEverWritten bits, which change only with the page; a page no state
 * still needs goes back to the pool. Room for every page twice: the live
 * set plus a full change of it. Tables and reference counts are dense
 * 16-bit pool indices, 0 for an all-zero page, so a save copies one 8 KiB
 * table and counts in a 16 KiB array rather than touching every page. */
#define PGXP_MEMORY_BITS (PGXP_MEMORY_WORDS / 32)
/* Padded to whole groups of eight: saves and loads skip eight clean
 * pages with one 64-bit test. The padding stays zero. */
#define PGXP_MEMORY_PADDED_PAGES ((PGXP_MEMORY_PAGES_MAX + 7) & ~7u)

struct pgxp_memory_page
{
   uint32_t written[PGXP_MEMORY_BITS];
   PGXP_value words[PGXP_MEMORY_WORDS];
};

static struct pgxp_memory_page *memory_pool; /* entry 0 unused */
static uint16_t *memory_refs;
static uint16_t *memory_free;
static unsigned memory_free_count;
static unsigned memory_bumped;
typedef char pgxp_memory_pool_index_fits_uint16[
	2 * PGXP_MEMORY_PAGES_MAX <= UINT16_MAX ? 1 : -1];

static uint16_t *memory_states;
static unsigned memory_state_count;
static uint16_t memory_pages[PGXP_MEMORY_PADDED_PAGES];
static uint8_t memory_dirty[PGXP_MEMORY_PADDED_PAGES];
static bool memory_tracking;

static uint32_t UserMemMask = USER_MEM_STANDARD - 1;
static uint32_t ScratchOffset = USER_MEM_STANDARD;
static uint32_t RegisterOffset = USER_MEM_STANDARD + SCRATCH_MEM_COUNT;
static uint32_t PatchOffset = USER_MEM_STANDARD + SCRATCH_MEM_COUNT + REGISTER_MEM_COUNT;
static uint32_t InvalidAddress = USER_MEM_STANDARD + SCRATCH_MEM_COUNT +
		REGISTER_MEM_COUNT + PATCH_SHADOW_COUNT;

static unsigned pgxp_memory_pages(void)
{
	return InvalidAddress / PGXP_MEMORY_WORDS;
}

static size_t pgxp_memory_table_entries(void)
{
	return (pgxp_memory_pages() + 7) & ~7u;
}

static uint16_t *pgxp_memory_state_table(unsigned slot)
{
	return memory_states + slot * pgxp_memory_table_entries();
}

bool PGXP_MemorySetRAMSize(uint32_t ram_size)
{
	uint32_t words = ram_size / 4;
	PGXP_value *shadow = StandardUserMem;

	if (ram_size != PSX_RAM_SIZE_STANDARD && ram_size != PSX_RAM_WINDOW_SIZE)
		return false;
	if (words == ScratchOffset)
		return true;

	if (words > USER_MEM_STANDARD)
	{
		shadow = (PGXP_value *)calloc(words, sizeof(*shadow));
		if (!shadow)
			return false;
	}

	if (UserMem != StandardUserMem)
		free(UserMem);
	UserMem = shadow;
	UserMemMask = words - 1;
	ScratchOffset = words;
	RegisterOffset = words + SCRATCH_MEM_COUNT;
	PatchOffset    = RegisterOffset + REGISTER_MEM_COUNT;
	InvalidAddress = PatchOffset + PATCH_SHADOW_COUNT;
	return true;
}


static inline int MemBitTest(uint32_t paddr)
{
	return (MemEverWritten[paddr >> 5] >> (paddr & 31)) & 1;
}

static inline void MemBitSet(uint32_t paddr)
{
	MemEverWritten[paddr >> 5] |= (uint32_t)1 << (paddr & 31);
	if (memory_tracking)
		memory_dirty[paddr / PGXP_MEMORY_WORDS] = 1;
}

/* Resolve an already-converted (packed) address to its entry.
 * Caller guarantees paddr < InvalidAddress. */
static inline PGXP_value* PtrFromPacked(uint32_t paddr)
{
	if (paddr < ScratchOffset)
		return &UserMem[paddr];
	if (paddr < RegisterOffset)
		return &ScratchMem[paddr - ScratchOffset];
	if (paddr < PatchOffset)
		return &RegisterMem[paddr - RegisterOffset];
	return &pgxp_patch_shadow[paddr - PatchOffset];
}

static PGXP_value *pgxp_memory_page_address(unsigned page)
{
	return PtrFromPacked(page * PGXP_MEMORY_WORDS);
}

static unsigned pgxp_memory_page_get(void)
{
	if (memory_free_count)
		return memory_free[--memory_free_count];
	if (memory_bumped < 2 * pgxp_memory_pages())
		return ++memory_bumped;
	return 0;
}

static void pgxp_memory_page_release(unsigned page)
{
	if (page && !--memory_refs[page])
		memory_free[memory_free_count++] = (uint16_t)page;
}

static void pgxp_memory_state_clear(uint16_t *pages)
{
	unsigned i;
	for (i = 0; i < pgxp_memory_pages(); i++)
		pgxp_memory_page_release(pages[i]);
	memset(pages, 0, pgxp_memory_table_entries() * sizeof(*pages));
}

void PGXP_MemoryStopTracking(void)
{
	unsigned i;
	if (!memory_tracking)
		return;
	for (i = 0; i < pgxp_memory_pages(); i++)
		pgxp_memory_page_release(memory_pages[i]);
	memset(memory_pages, 0, sizeof(memory_pages));
	memory_tracking = false;
}

bool PGXP_MemoryStateReserve(unsigned slots)
{
	unsigned pool_pages = 2 * pgxp_memory_pages();

	if (memory_states)
		return true;
	memory_states = (uint16_t *)calloc(slots * pgxp_memory_table_entries(),
			sizeof(*memory_states));
	/* Untouched until used: pages are handed out from the bottom up. */
	memory_pool = (struct pgxp_memory_page *)malloc(
			(pool_pages + 1) * sizeof(*memory_pool));
	memory_refs = (uint16_t *)calloc(pool_pages + 1, sizeof(*memory_refs));
	memory_free = (uint16_t *)malloc(pool_pages * sizeof(*memory_free));
	memory_free_count = 0;
	memory_bumped     = 0;
	if (!memory_states || !memory_pool || !memory_refs || !memory_free)
	{
		PGXP_MemoryStateRelease();
		return false;
	}
	memory_state_count = slots;
	return true;
}

void PGXP_MemoryStateRelease(void)
{
	unsigned i;
	if (memory_refs)
	{
		for (i = 0; i < memory_state_count; i++)
			pgxp_memory_state_clear(pgxp_memory_state_table(i));
		PGXP_MemoryStopTracking();
	}
	free(memory_states);
	free(memory_pool);
	free(memory_refs);
	free(memory_free);
	memory_states      = NULL;
	memory_pool        = NULL;
	memory_refs        = NULL;
	memory_free        = NULL;
	memory_state_count = 0;
	memory_free_count  = 0;
	memory_bumped      = 0;
	memory_tracking    = false;
	memset(memory_pages, 0, sizeof(memory_pages));
}

void PGXP_MemoryStateFree(unsigned slot)
{
	if (slot < memory_state_count)
		pgxp_memory_state_clear(pgxp_memory_state_table(slot));
}

bool PGXP_MemoryStateSave(unsigned slot)
{
	static const PGXP_value zero[PGXP_MEMORY_WORDS];
	static const uint32_t zero_bits[PGXP_MEMORY_BITS];
	uint16_t *pages;
	unsigned i;

	if (slot >= memory_state_count)
		return false;
	pages = pgxp_memory_state_table(slot);
	if (!memory_tracking)
	{
		memset(memory_dirty, 1, sizeof(memory_dirty));
		memory_tracking = true;
	}

	/* Only dirty pages are looked at. Each gets a private copy if any
	 * state still needs the previous contents. */
	for (i = 0; i < pgxp_memory_pages(); i++)
	{
		const PGXP_value *src;
		const uint32_t *bits;
		unsigned page;
		if (!(i & 7))
		{
			uint64_t group;
			memcpy(&group, &memory_dirty[i], sizeof(group));
			if (!group)
			{
				i += 7;
				continue;
			}
		}
		if (!memory_dirty[i])
			continue;
		memory_dirty[i] = 0;
		src  = pgxp_memory_page_address(i);
		bits = &MemEverWritten[i * PGXP_MEMORY_BITS];
		page = memory_pages[i];
		if (!memcmp(src, zero, sizeof(zero)) &&
		    !memcmp(bits, zero_bits, sizeof(zero_bits)))
		{
			pgxp_memory_page_release(page);
			page = 0;
		}
		else
		{
			if (!page || memory_refs[page] != 1)
			{
				unsigned next = pgxp_memory_page_get();
				if (!next)
				{
					/* The live table stays consistent; this page is
					 * taken again by the next save. */
					memory_dirty[i] = 1;
					return false;
				}
				memory_refs[next] = 1;
				pgxp_memory_page_release(page);
				page = next;
			}
			memcpy(memory_pool[page].words, src, sizeof(zero));
			memcpy(memory_pool[page].written, bits, sizeof(zero_bits));
		}
		memory_pages[i] = (uint16_t)page;
	}

	memcpy(pages, memory_pages, pgxp_memory_table_entries() * sizeof(*pages));
	for (i = 0; i < pgxp_memory_pages(); i++)
		if (memory_pages[i])
			memory_refs[memory_pages[i]]++;
	return true;
}

void PGXP_MemoryStateLoad(unsigned slot)
{
	const uint16_t *pages;
	unsigned i;
	if (slot >= memory_state_count)
		return;
	pages = pgxp_memory_state_table(slot);
	for (i = 0; i < pgxp_memory_pages(); i++)
	{
		unsigned page;
		if (!(i & 7) && memory_tracking)
		{
			uint64_t group;
			memcpy(&group, &memory_dirty[i], sizeof(group));
			if (!group && !memcmp(&memory_pages[i], &pages[i],
					8 * sizeof(memory_pages[0])))
			{
				i += 7;
				continue;
			}
		}
		page = pages[i];
		if (!memory_tracking || memory_dirty[i] || memory_pages[i] != page)
		{
			PGXP_value *dst = pgxp_memory_page_address(i);
			uint32_t *bits  = &MemEverWritten[i * PGXP_MEMORY_BITS];
			if (page)
			{
				memcpy(dst, memory_pool[page].words, sizeof(memory_pool[page].words));
				memcpy(bits, memory_pool[page].written, sizeof(memory_pool[page].written));
			}
			else
			{
				memset(dst, 0, PGXP_MEMORY_WORDS * sizeof(*dst));
				memset(bits, 0, PGXP_MEMORY_BITS * sizeof(*bits));
			}
		}
		if (memory_pages[i] != page)
		{
			if (page)
				memory_refs[page]++;
			pgxp_memory_page_release(memory_pages[i]);
			memory_pages[i] = (uint16_t)page;
		}
		memory_dirty[i] = 0;
	}
	memory_tracking = true;
}

void PGXP_InitMem()
{
	PGXP_MemoryStopTracking();
	memset(UserMem,     0, ScratchOffset * sizeof(*UserMem));
	memset(ScratchMem,  0, sizeof(ScratchMem));
	memset(RegisterMem, 0, sizeof(RegisterMem));
	if (pgxp_patch_shadow_used)
		memset(pgxp_patch_shadow, 0, sizeof(pgxp_patch_shadow));
	pgxp_patch_shadow_used = false;
	memset(MemEverWritten, 0, ((InvalidAddress + 31) / 32) * sizeof(*MemEverWritten));
}

/*  Playstation Memory Map (from Playstation doc by Joshua Walker)
0x0000_0000-0x0000_ffff		Kernel (64K)
0x0001_0000-0x001f_ffff		User Memory (1.9 Meg)

0x1f00_0000-0x1f00_ffff		Parallel Port (64K)

0x1f80_0000-0x1f80_03ff		Scratch Pad (1024 bytes)

0x1f80_1000-0x1f80_2fff		Hardware Registers (8K)

0x1fc0_0000-0x1fc7_ffff		BIOS (512K)

0x8000_0000-0x801f_ffff		Kernel and User Memory Mirror (2 Meg) Cached
0x9fc0_0000-0x9fc7_ffff		BIOS Mirror (512K) Cached

0xa000_0000-0xa01f_ffff		Kernel and User Memory Mirror (2 Meg) Uncached
0xbfc0_0000-0xbfc7_ffff		BIOS Mirror (512K) Uncached
*/
void ValidateAddress(uint32_t addr)
{
	if ((addr >= 0x00000000) && (addr <= 0x007fffff)) {}	/* Kernel + User Memory x 8 */
	else if ((addr >= 0x1f000000) && (addr <= 0x1f00ffff)) {}	/* Parallel Port */
	else if ((addr >= 0x1f800000) && (addr <= 0x1f8003ff)) {}	/* Scratch Pad */
	else if ((addr >= 0x1f801000) && (addr <= 0x1f802fff)) {}	/* Hardware Registers */
	else if ((addr >= 0x1fc00000) && (addr <= 0x1fc7ffff)) {}	/* Bios */
	else if ((addr >= 0x80000000) && (addr <= 0x807fffff)) {}	/* Kernel + User Memory x 8 Cached mirror */
	else if ((addr >= 0x9fc00000) && (addr <= 0x9fc7ffff)) {}	/* Bios Cached Mirror */
	else if ((addr >= 0xa0000000) && (addr <= 0xa07fffff)) {}	/* Kernel + User Memory x 8 Uncached mirror */
	else if ((addr >= 0xbfc00000) && (addr <= 0xbfc7ffff)) {}	/* Bios Uncached Mirror */
	else if (addr == 0xfffe0130) {}								/* Used for cache flushing */
	else
	{
		/* Unrecognized address - debug breakpoint hook would go here */
	}

}

uint32_t PGXP_ConvertAddress(uint32_t addr)
{
	uint32_t paddr = addr;

	switch (paddr >> 24)
	{
	case 0x80:
	case 0xa0:
	case 0x00:
		/* Patch memory (mapped just past the RAM mirrors only while
		 * a Patch Manager game is loaded): its own shadow, not RAM's
		 * through the mirror mask below */
		if ((paddr & 0x800000) && PATCH_MEM_HAS(paddr))
		{
			pgxp_patch_shadow_used = true;
			paddr = PatchOffset + (PATCH_MEM_OFFSET(paddr) >> 2);
			break;
		}
		paddr = (paddr >> 2) & UserMemMask;
		break;
	default:
		if ((paddr >> 20) == 0x1f8)
		{
			if (paddr >= 0x1f801000)
			{
				paddr = ((paddr & 0xFFFF) - 0x1000) >> 2;
				paddr = RegisterOffset + paddr;
				break;
			}
			else
			{
				paddr = (paddr & 0x3FF) >> 2;
				paddr = ScratchOffset + paddr;
				break;
			}
		}

		paddr = InvalidAddress;
		break;
	}

	return paddr;
}

PGXP_value* GetPtr(uint32_t addr)
{
	addr = PGXP_ConvertAddress(addr);

	if (addr < InvalidAddress)
		return PtrFromPacked(addr);
	return NULL;
}

/* NULL too for an entry never written: the zero it holds is no value,
 * and the GPU, which asks for every word it is sent, most of them colours
 * and texture coordinates that no one stored a value with, is spared the
 * entry's cache line */
PGXP_value* ReadMem(uint32_t addr)
{
	addr = PGXP_ConvertAddress(addr);

	if (addr < InvalidAddress && MemBitTest(addr))
		return PtrFromPacked(addr);
	return NULL;
}

static const PGXP_value pgxp_mem_zero;

const PGXP_value* ValidateAndBorrowMem(uint32_t addr, uint32_t value)
{
	uint32_t paddr = PGXP_ConvertAddress(addr);
	if (paddr < InvalidAddress)
	{
		PGXP_value* pMem;
		uint32_t flags;
		/* Entry is provably the InitMem memset zero: Validate() on a
		 * zero entry is a no-op.  Lend a zero without touching the
		 * entry's cache line. */
		if (!MemBitTest(paddr))
			return &pgxp_mem_zero;

		pMem = PtrFromPacked(paddr);
		flags = pMem->flags;
		Validate(pMem, value);
		if (memory_tracking && flags != pMem->flags)
			memory_dirty[paddr / PGXP_MEMORY_WORDS] = 1;
		return pMem;
	}

	return &PGXP_value_invalid_address;
}

void ValidateAndCopyMem(PGXP_value* dest, uint32_t addr, uint32_t value)
{
	*dest = *ValidateAndBorrowMem(addr, value);
}

void ValidateAndCopyMem16(PGXP_value* dest, uint32_t addr, uint32_t value, int sign)
{
	uint32_t validMask = 0;
	psx_value val, mask;
	PGXP_value zero_local;
	PGXP_value* pMem = NULL;
	uint32_t paddr = PGXP_ConvertAddress(addr);

	if (paddr < InvalidAddress)
	{
		if (!MemBitTest(paddr))
		{
			/* Never-written entry is the memset zero; run the
			 * identical merge/truncate body below against a local
			 * zero so the result is bit-for-bit what reading the
			 * array would produce, without touching its cache
			 * line.  MaskValidate's writeback lands in the
			 * throwaway. */
			memset(&zero_local, 0, sizeof(zero_local));
			pMem = &zero_local;
		}
		else
			pMem = PtrFromPacked(paddr);
	}

	if (pMem != NULL)
	{
		mask.d = val.d = 0;
		/* determine if high or low word */
		if ((addr % 4) == 2)
		{
			val.w.h = value;
			mask.w.h = 0xFFFF;
			validMask = VALID_1;
		}
		else
		{
			val.w.l = value;
			mask.w.l = 0xFFFF;
			validMask = VALID_0;
		}

		/* validate and copy whole value */
		{
			uint32_t flags = pMem->flags;
			MaskValidate(pMem, val.d, mask.d, validMask);
			if (memory_tracking && pMem != &zero_local && flags != pMem->flags)
				memory_dirty[paddr / PGXP_MEMORY_WORDS] = 1;
		}
		*dest = *pMem;

		/* if high word then shift */
		if ((addr % 4) == 2)
		{
			dest->x = dest->y;
			dest->lFlags = dest->hFlags;
			dest->compFlags[0] = dest->compFlags[1];
		}

		/* truncate value */
		dest->y = (dest->x < 0) ? -1.f * sign : 0.f;/* 0.f; */
		dest->hFlags = 0;
		dest->value = value;
		dest->compFlags[1] = VALID;	/* iCB: High word is valid, just 0 */
		return;
	}

	*dest = PGXP_value_invalid_address;
}

void WriteMem(PGXP_value* value, uint32_t addr)
{
	uint32_t paddr = PGXP_ConvertAddress(addr);

	if (paddr < InvalidAddress)
	{
		MemBitSet(paddr);
		*PtrFromPacked(paddr) = *value;
	}
}

void WriteMem16(PGXP_value* src, uint32_t addr)
{
	PGXP_value* dest = NULL;
	uint32_t paddr = PGXP_ConvertAddress(addr);

	if (paddr < InvalidAddress)
	{
		/* The halfword merge below reads the entry's other half, so
		 * the bit must be set even though a never-written entry is
		 * still all-zero at this point - reading zeros from the
		 * array here is exactly the pre-bitmap behaviour. */
		MemBitSet(paddr);
		dest = PtrFromPacked(paddr);
	}

	if (dest)
	{
		/* Load dest->value into a local psx_value, manipulate, store
		 * back.  The previous code aliased dest->value (a u32) through
		 * a psx_value pointer, which is a strict-aliasing violation
		 * (u32 and psx_value are not compatible types in C's effective
		 * type rules).  The round-trip through a local is bit-exact,
		 * defined behaviour, and the compiler optimises it identically
		 * on every backend we ship. */
		psx_value pVal;
		pVal.d = dest->value;

		/* determine if high or low word */
		if ((addr % 4) == 2)
		{
			dest->y = src->x;
			dest->hFlags = src->lFlags;
			dest->compFlags[1] = src->compFlags[0];
			pVal.w.h = (uint16_t)src->value;
		}
		else
		{
			dest->x = src->x;
			dest->lFlags = src->lFlags;
			dest->compFlags[0] = src->compFlags[0];
			pVal.w.l = (uint16_t)src->value;
		}

		dest->value = pVal.d;

		/* overwrite z/w if valid */
		if (src->compFlags[2] == VALID)
		{
			dest->z = src->z;
			dest->compFlags[2] = src->compFlags[2];
		}


		/*dest->valid = dest->valid && src->valid; */
		dest->gFlags |= src->gFlags;				/* inherit flags from both values (?) */
	}
}
