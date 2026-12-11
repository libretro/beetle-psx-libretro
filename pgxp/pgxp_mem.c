#include <string.h>

#include "pgxp_mem.h"
#include <stdlib.h>
#include "pgxp_state.h"
#include "pgxp_main.h"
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
 * initialized on first access. */
#define PATCH_SHADOW_COUNT (PSX_PATCH_MEM_SIZE / 4)

static PGXP_value StandardUserMem[USER_MEM_STANDARD];
static PGXP_value *UserMem = StandardUserMem;
static PGXP_value ScratchMem[SCRATCH_MEM_COUNT];
static PGXP_value RegisterMem[REGISTER_MEM_COUNT];
static PGXP_value pgxp_patch_shadow[PATCH_SHADOW_COUNT];

#define PGXP_MEM_TOTAL_MAX (USER_MEM_MAX + SCRATCH_MEM_COUNT + \
		REGISTER_MEM_COUNT + PATCH_SHADOW_COUNT)

/* One bit per initialized shadow word. Reset and state restore retire all
 * entries by clearing this bitmap. Copy-only readers can synthesize zero;
 * pointer readers and halfword merges materialize a zero entry on first use.
 * Full-word writes initialize the entire entry without reading the old bytes. */
uint32_t PGXP_MemInitialized[(PGXP_MEM_TOTAL_MAX + 31) / 32];

#ifdef HAVE_LIGHTREC
static void MarkDirtyRange(uint32_t first, uint32_t end);

/* Match Lightrec's temporary first64KB RAM window. Already consumed register
 * and command copies remain independent owners when RAM is restored. */
#define ISOLATED_RAM_WORDS (64 * 1024 / 4)
static PGXP_value isolated_ram[ISOLATED_RAM_WORDS];
static uint32_t isolated_initialized[ISOLATED_RAM_WORDS / 32];
int PGXP_IsolatedRAMValid;

/* Copy the entries of the first `words` words whose ownership bit is set.
 * An entry whose bit is clear is logically zero whatever its bytes hold, so
 * the rest of the window (usually nearly all of it) is never touched. */
static void CopyInitializedWords(PGXP_value *dst, const PGXP_value *src,
		const uint32_t *bits, uint32_t words)
{
	uint32_t i;
	for (i = 0; i < words / 32; i++)
	{
		uint32_t m = bits[i];
		uint32_t w = i * 32;
		for (; m; m >>= 1, w++)
			if (m & 1)
				dst[w] = src[w];
	}
}

void PGXP_CacheIsolation(int isolated)
{
	if (isolated)
	{
		PGXP_IsolatedRAMValid = 0;
		if (PGXP_GetModes() & (PGXP_MODE_MEMORY | PGXP_MODE_GTE))
		{
			memcpy(isolated_initialized, PGXP_MemInitialized,
				sizeof(isolated_initialized));
			CopyInitializedWords(isolated_ram, UserMem, isolated_initialized,
				ISOLATED_RAM_WORDS);
			PGXP_IsolatedRAMValid = 1;
		}
	}
	else
	{
		if (PGXP_IsolatedRAMValid)
		{
			CopyInitializedWords(UserMem, isolated_ram, isolated_initialized,
				ISOLATED_RAM_WORDS);
			memcpy(PGXP_MemInitialized, isolated_initialized,
				sizeof(isolated_initialized));
		}
		else
			/* Reset or a mode change retired the original timeline. */
			memset(PGXP_MemInitialized, 0, sizeof(isolated_initialized));
		MarkDirtyRange(0, ISOLATED_RAM_WORDS);
		PGXP_IsolatedRAMValid = 0;
	}
}

void PGXP_InvalidateIsolatedRAMWord(uint32_t addr)
{
	uint32_t word = addr >> 2;
	if (word < ISOLATED_RAM_WORDS)
		isolated_initialized[word >> 5] &= ~((uint32_t)1 << (word & 31));
}
#endif

#define PGXP_MEMORY_WORDS 128
#define PGXP_MEMORY_PAGES_MAX (PGXP_MEM_TOTAL_MAX / PGXP_MEMORY_WORDS)

/* Shared pages hold one 128-entry stretch of the shadow with its
 * PGXP_MemInitialized bits, which change only with the page; a page no state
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
#ifdef HAVE_LIGHTREC
struct pgxp_isolated_state
{
	int valid;
	PGXP_value words[ISOLATED_RAM_WORDS];
	uint32_t bits[ISOLATED_RAM_WORDS / 32];
};
static struct pgxp_isolated_state *memory_isolated;
#endif
static unsigned memory_state_count;
static uint16_t memory_pages[PGXP_MEMORY_PADDED_PAGES];
static uint8_t memory_dirty[PGXP_MEMORY_PADDED_PAGES];
static bool memory_tracking;

static uint32_t UserMemMask = USER_MEM_STANDARD - 1;
uint32_t PGXP_RAMWordCount = USER_MEM_STANDARD;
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
	if (words == PGXP_RAMWordCount)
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
	PGXP_RAMWordCount = words;
	RegisterOffset = words + SCRATCH_MEM_COUNT;
	PatchOffset    = RegisterOffset + REGISTER_MEM_COUNT;
	InvalidAddress = PatchOffset + PATCH_SHADOW_COUNT;
	return true;
}


/* Everything but RAM: kept out of line so the RAM case inlines small. */
static uint32_t pgxp_mem_convert_other(uint32_t addr)
{
	if (addr >= PSX_PATCH_MEM_BASE && addr - PSX_PATCH_MEM_BASE < PSX_PATCH_MEM_SIZE && PatchMem)
		return PatchOffset + (PATCH_MEM_OFFSET(addr) >> 2);
	if (addr >= 0x1f800000u && addr < 0x1f800400u)
		return PGXP_RAMWordCount + ((addr - 0x1f800000u) >> 2);
	if (addr >= 0x1f801000u && addr < 0x1f803000u)
		return RegisterOffset + ((addr - 0x1f801000u) >> 2);
	return InvalidAddress;
}

/* Every guest load and store the shadow follows comes through here. */
static inline uint32_t pgxp_mem_convert_address(uint32_t addr)
{
	/* KSEG0 and KSEG1 alias the physical bus; other segments do not. */
	if ((addr & 0xc0000000u) == 0x80000000u)
		addr &= 0x1fffffffu;
	if (addr < PSX_RAM_WINDOW_SIZE)
		return (addr >> 2) & UserMemMask;
	return pgxp_mem_convert_other(addr);
}

static inline int MemBitTest(uint32_t paddr)
{
	return (PGXP_MemInitialized[paddr >> 5] >> (paddr & 31)) & 1;
}

static inline void MemBitSet(uint32_t paddr)
{
	PGXP_MemInitialized[paddr >> 5] |= (uint32_t)1 << (paddr & 31);
	if (memory_tracking)
		memory_dirty[paddr / PGXP_MEMORY_WORDS] = 1;
}

/* Resolve an already-converted (packed) address to its entry.
 * Caller guarantees paddr < InvalidAddress. */
static inline PGXP_value* MemSlot(uint32_t paddr)
{
	if (paddr < PGXP_RAMWordCount)
		return &UserMem[paddr];
	if (paddr < RegisterOffset)
		return &ScratchMem[paddr - PGXP_RAMWordCount];
	if (paddr < PatchOffset)
		return &RegisterMem[paddr - RegisterOffset];
	return &pgxp_patch_shadow[paddr - PatchOffset];
}

static inline PGXP_value* PtrFromPacked(uint32_t paddr)
{
	PGXP_value *value = MemSlot(paddr);
	if (!MemBitTest(paddr))
	{
		memset(value, 0, sizeof(*value));
		MemBitSet(paddr);
	}
	return value;
}

static PGXP_value *pgxp_memory_page_address(unsigned page)
{
	return MemSlot(page * PGXP_MEMORY_WORDS);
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
#ifdef HAVE_LIGHTREC
	memory_isolated = (struct pgxp_isolated_state *)calloc(slots,
			sizeof(*memory_isolated));
#endif
	memory_free_count = 0;
	memory_bumped     = 0;
	if (!memory_states || !memory_pool || !memory_refs || !memory_free
#ifdef HAVE_LIGHTREC
			|| !memory_isolated
#endif
	   )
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
#ifdef HAVE_LIGHTREC
	free(memory_isolated);
	memory_isolated = NULL;
#endif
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
		bits = &PGXP_MemInitialized[i * PGXP_MEMORY_BITS];
		page = memory_pages[i];
		if (!memcmp(bits, zero_bits, sizeof(zero_bits)))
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

#ifdef HAVE_LIGHTREC
	memory_isolated[slot].valid = PGXP_IsolatedRAMValid;
	if (PGXP_IsolatedRAMValid)
	{
		memcpy(memory_isolated[slot].bits, isolated_initialized, sizeof(isolated_initialized));
		CopyInitializedWords(memory_isolated[slot].words, isolated_ram,
			isolated_initialized, ISOLATED_RAM_WORDS);
	}
#endif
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
			uint32_t *bits  = &PGXP_MemInitialized[i * PGXP_MEMORY_BITS];
			if (page)
			{
				memcpy(dst, memory_pool[page].words, sizeof(memory_pool[page].words));
				memcpy(bits, memory_pool[page].written, sizeof(memory_pool[page].written));
			}
			else
			{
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
#ifdef HAVE_LIGHTREC
	PGXP_IsolatedRAMValid = memory_isolated[slot].valid;
	if (PGXP_IsolatedRAMValid)
	{
		memcpy(isolated_initialized, memory_isolated[slot].bits, sizeof(isolated_initialized));
		CopyInitializedWords(isolated_ram, memory_isolated[slot].words,
			isolated_initialized, ISOLATED_RAM_WORDS);
	}
#endif
}

void PGXP_InitMem()
{
	PGXP_MemoryStopTracking();
	/* Untouched entries are logically zero and initialized on pointer access.
	 * State restore only clears this small bitmap, not the full shadow RAM. */
	memset(PGXP_MemInitialized, 0, sizeof(PGXP_MemInitialized));
#ifdef HAVE_LIGHTREC
	PGXP_IsolatedRAMValid = 0;
#endif
}

/* Retire exactly [first, end), preserving adjacent words in the bitmap. */
static void InvalidateBitmapRange(uint32_t *bitmap, uint32_t first, uint32_t end)
{
	uint32_t first_bit = UINT32_MAX << (first & 31);
	uint32_t last_bit = UINT32_MAX >> (31 - ((end - 1) & 31));
	uint32_t first_index = first >> 5;
	uint32_t last_index = (end - 1) >> 5;
	if (first_index == last_index)
		bitmap[first_index] &= ~(first_bit & last_bit);
	else
	{
		bitmap[first_index] &= ~first_bit;
		memset(&bitmap[first_index + 1], 0,
			(last_index - first_index - 1) * sizeof(uint32_t));
		bitmap[last_index] &= ~last_bit;
	}
}

static void MarkDirtyRange(uint32_t first, uint32_t end)
{
	if (memory_tracking)
		memset(&memory_dirty[first / PGXP_MEMORY_WORDS], 1,
			(end - 1) / PGXP_MEMORY_WORDS - first / PGXP_MEMORY_WORDS + 1);
}

void PGXP_MarkRAMWordDirty(uint32_t word)
{
	if (memory_tracking)
		memory_dirty[word / PGXP_MEMORY_WORDS] = 1;
}

static void InvalidateRange(uint32_t first, uint32_t end)
{
	MarkDirtyRange(first, end);
	InvalidateBitmapRange(PGXP_MemInitialized, first, end);
#ifdef HAVE_LIGHTREC
	/* External DMA must not revive an overwritten owner when the isolated
	 * window ends. CPU stores use the active window, not this DMA entry. */
	if (PGXP_IsolatedRAMValid && first < ISOLATED_RAM_WORDS)
		InvalidateBitmapRange(isolated_initialized, first,
			end < ISOLATED_RAM_WORDS ? end : ISOLATED_RAM_WORDS);
#endif
}

void PGXP_InvalidateRAM(uint32_t addr, uint32_t words, int decrement)
{
	uint32_t first = pgxp_mem_convert_address(addr);
	if (!words || first >= PGXP_RAMWordCount)
		return;
	if (words >= PGXP_RAMWordCount)
		InvalidateRange(0, PGXP_RAMWordCount);
	else if (decrement)
	{
		if (words <= first + 1)
			InvalidateRange(first + 1 - words, first + 1);
		else
		{
			InvalidateRange(0, first + 1);
			InvalidateRange(PGXP_RAMWordCount - (words - first - 1), PGXP_RAMWordCount);
		}
	}
	else if (words <= PGXP_RAMWordCount - first)
		InvalidateRange(first, first + words);
	else
	{
		InvalidateRange(first, PGXP_RAMWordCount);
		InvalidateRange(0, words - (PGXP_RAMWordCount - first));
	}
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
	return pgxp_mem_convert_address(addr);
}

PGXP_value* GetPtr(uint32_t addr)
{
	addr = pgxp_mem_convert_address(addr);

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
	addr = pgxp_mem_convert_address(addr);

	if (addr < InvalidAddress && MemBitTest(addr))
		return PtrFromPacked(addr);
	return NULL;
}

PGXP_value* PGXP_GetMemForWrite(uint32_t addr)
{
	uint32_t paddr = pgxp_mem_convert_address(addr);
	if (paddr >= InvalidAddress)
		return NULL;
	PGXP_MarkRAMWordDirty(paddr);
	return PtrFromPacked(paddr);
}

void PGXP_InvalidateMem(uint32_t addr)
{
	uint32_t paddr = pgxp_mem_convert_address(addr);
	if (paddr < InvalidAddress && MemBitTest(paddr))
	{
		PGXP_MemInitialized[paddr >> 5] &= ~((uint32_t)1 << (paddr & 31));
		PGXP_MarkRAMWordDirty(paddr);
	}
}

static const PGXP_value pgxp_mem_zero;

const PGXP_value* ValidateAndBorrowMem(uint32_t addr, uint32_t value)
{
	uint32_t paddr = pgxp_mem_convert_address(addr);
	if (paddr < InvalidAddress)
	{
		PGXP_value* pMem;
		uint32_t flags;
		/* An uninitialized entry is logically zero: Validate() on a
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

#if defined(__ANDROID__) && defined(__aarch64__)
/* Keep the CPU load with its copy so the register and memory owners can
 * be resolved once. Color filtering applies only to the register copy. */
void PGXP_CPU_LW(uint32_t instr, uint32_t value, uint32_t addr)
{
	uint32_t reg = (instr >> 16) & 31;
	if (reg)
	{
		CPU_reg[reg] = *ValidateAndBorrowMem(addr, value);
		PGXP_CPU_ValidateColor(&CPU_reg[reg]);
	}
}
#endif

void ValidateAndCopyMem16(PGXP_value* dest, uint32_t addr, uint32_t value, int sign)
{
	uint32_t validMask = 0;
	psx_value val, mask;
	PGXP_value zero_local;
	PGXP_value* pMem = NULL;
	uint32_t paddr = pgxp_mem_convert_address(addr);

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
		dest->flags &= ~(PGXP_COLOR | PGXP_DEPTH_TAGS);
		if ((addr % 4) == 2)
		{
			dest->x = dest->y;
			dest->lFlags = dest->hFlags;
			dest->compFlags[0] = dest->compFlags[1];
		}

		/* truncate value */
		dest->y = (sign && (value & 0x8000u)) ? -1.f : 0.f;
		dest->hFlags = 0;
		dest->value = value;
		dest->compFlags[1] = VALID;	/* iCB: High word is valid, just 0 */
		return;
	}

	*dest = PGXP_value_invalid_address;
}

void WriteMem(PGXP_value* value, uint32_t addr)
{
	uint32_t paddr = pgxp_mem_convert_address(addr);

	if (paddr < InvalidAddress)
	{
		MemBitSet(paddr);
		*MemSlot(paddr) = *value;
	}
}

void WriteMem16(PGXP_value* src, uint32_t addr)
{
	PGXP_value* dest = NULL;
	uint32_t paddr = pgxp_mem_convert_address(addr);

	if (paddr < InvalidAddress)
	{
		/* Materialize both halves before preserving the untouched half. */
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
		dest->flags &= ~(PGXP_COLOR | PGXP_DEPTH_TAGS);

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
