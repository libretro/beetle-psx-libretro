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
*	pgxp_gpu.c
*	PGXP - Parallel/Precision Geometry Xform Pipeline
*
*	Created on: 25 Mar 2016
*      Author: iCatButler
***************************************************************************/
#include "pgxp_gpu.h"
#include "pgxp_gte.h"
#include "pgxp_main.h"
#include "pgxp_mem.h"
#include "pgxp_state.h"
#include "pgxp_value.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <assert.h>

#include <libretro.h>
#ifdef __SSE2__
#include <emmintrin.h>
#endif

extern retro_log_printf_t log_cb;

/* ============================================================
 * Partial FIFO and Command Buffer implementation
 * ============================================================ */

/* One bank per GPU lane: a lane swap flips the bank in use instead of
 * copying the slots out and back. */
static PGXP_value fifo_banks[2][32];
static PGXP_value *FIFO = fifo_banks[0];

/* The command buffer borrows FIFO slots rather than copying them: a
 * command runs as soon as its words are read, before any write can
 * reuse a slot. Unlent slots point at an invalid value. */
static PGXP_value pgxp_cb_none;
static PGXP_value *CB[16] = {
	&pgxp_cb_none, &pgxp_cb_none, &pgxp_cb_none, &pgxp_cb_none,
	&pgxp_cb_none, &pgxp_cb_none, &pgxp_cb_none, &pgxp_cb_none,
	&pgxp_cb_none, &pgxp_cb_none, &pgxp_cb_none, &pgxp_cb_none,
	&pgxp_cb_none, &pgxp_cb_none, &pgxp_cb_none, &pgxp_cb_none
};

static void pgxp_picture_reset(void);

void PGXP_InitGPU(void)
{
	unsigned i;
	memset(fifo_banks, 0, sizeof(fifo_banks));
	for (i = 0; i < sizeof(CB) / sizeof(CB[0]); i++)
		CB[i] = &pgxp_cb_none;
	PGXP_InvalidateVertexCache();
	if (PGXP_PrecisePicture())
		pgxp_picture_reset();
}

void PGXP_WriteFIFO(PGXP_value* pV, uint32_t pos)
{
	assert(pos < 32);
	FIFO[pos] = *pV;
}

/* A word with no shadow: only the flags are read before a rewrite. */
void PGXP_InvalidateFIFO(uint32_t pos)
{
	assert(pos < 32);
	FIFO[pos].flags = 0;
}

void PGXP_SwapFIFO(void)
{
	FIFO = FIFO == fifo_banks[0] ? fifo_banks[1] : fifo_banks[0];
}

PGXP_value* PGXP_ReadFIFO(uint32_t pos)
{
	assert(pos < 32);
	return &FIFO[pos];
}

void PGXP_WriteCB(PGXP_value* pV, uint32_t pos)
{
	assert(pos < 16);
	CB[pos] = pV;
}

/* A command that runs from where its words lie borrows what is kept there */
void PGXP_LendCB(PGXP_value* pV, uint32_t pos)
{
	assert(pos < 16);
	CB[pos] = pV ? pV : &pgxp_cb_none;
}

PGXP_value* PGXP_ReadCB(uint32_t pos)
{
	assert(pos < 16);
	return CB[pos];
}


uint32_t PGXP_tDebug = 0;
/* ============================================================
 * Blade_Arma's Vertex Cache (CatBlade?)
 *
 * vertexCache is a 2048x2048 grid of 16-byte entries (64 MiB) indexed
 * by the GTE's screen coordinates, which Lm_G clamps to -1024..1023:
 * only the GTE push writes the cache, so no cell outside that range
 * could ever be written. A read outside it misses, as an unwritten
 * cell would.
 *
 * It is allocated when the PGXP_VERTEX_CACHE mode is turned on (at
 * load or on an option change, never during play) and freed when the
 * mode is turned off and in PGXP_Shutdown().
 *
 * False positives.  This is the defect the core option warns about
 * ("false positives when querying the cache may produce graphical
 * glitches. It is currently recommended to leave this option
 * disabled"), and it had two distinct sources, both of which returned
 * a confidently wrong vertex rather than declining:
 *
 *   1. Staleness.  The old gFlags was set to 1 on write and never
 *      cleared by anything - not per frame, not per session, not on
 *      savestate load.  "Valid this session" was aspirational; an
 *      entry written hundreds of frames ago stayed valid forever, so
 *      a lookup could be answered with the precise position of
 *      geometry that had long since moved or been discarded.
 *   2. Collision.  The key is the *integer* screen position, so two
 *      distinct vertices in the same frame that project to the same
 *      pixel share a cell.  The second write silently overwrote the
 *      first and the reader had no way to tell.  The gFlags == 5
 *      "ambiguous" encoding the original author left behind was the
 *      intended guard for this, but the branch that would have set it
 *      was disabled, so nothing ever produced that value.
 *
 * Both are now refused rather than answered.  A refusal costs nothing:
 * PGXP_GetVertex simply falls through to the native PSX vertex, which
 * is precisely what the (recommended, default) cache-disabled setting
 * yields.  Over-refusal therefore degrades to the current default,
 * while under-refusal is the glitch source - so the policy here is
 * deliberately conservative.
 *
 * Determinism note: the generation counter is render-side state and is
 * not serialized, exactly as the cache contents were not serialized
 * before.  This is not a regression, and it is arguably a small
 * improvement: after a savestate load the game's next transform batch
 * opens a new generation, which retires every pre-load entry instead
 * of leaving it live.
 * ============================================================ */
typedef struct
{
	float    x;
	float    y;
	float    z;
	/* Validity tag, replacing the old uint8_t gFlags plus its 3 bytes of
	 * tail padding.  The struct stays 16 bytes.
	 *
	 *   0                     : empty, never written
	 *   bit 0                 : ambiguous - two different vertices landed
	 *                           on this cell in the same write session
	 *   bits 1..31            : generation in which the cell was written
	 *
	 * Generations start at 1, so a zeroed (calloc'd) buffer reads as
	 * entirely empty without a separate init pass. */
	uint32_t tag;
} PGXP_cache_entry;

#define PGXP_TAG_MAKE(gen)   (((uint32_t)(gen) << 1))
#define PGXP_TAG_GEN(tag)    ((tag) >> 1)
#define PGXP_TAG_AMBIGUOUS   (1u)

const uint32_t mode_init = 0;
const uint32_t mode_write = 1;
const uint32_t mode_read = 2;

#define VERTEX_CACHE_BIAS	0x400
#define VERTEX_CACHE_DIM	(VERTEX_CACHE_BIAS * 2)
#define VERTEX_CACHE_SIZE	(VERTEX_CACHE_DIM * VERTEX_CACHE_DIM)
#define VERTEX_CACHE_INDEX(sx, sy) \
	((unsigned)((sy) + VERTEX_CACHE_BIAS) * VERTEX_CACHE_DIM + \
	 (unsigned)((sx) + VERTEX_CACHE_BIAS))
#define VERTEX_CACHE_IN_RANGE(sx, sy) \
	((unsigned)((sx) + VERTEX_CACHE_BIAS) < VERTEX_CACHE_DIM && \
	 (unsigned)((sy) + VERTEX_CACHE_BIAS) < VERTEX_CACHE_DIM)

static PGXP_cache_entry *vertexCache = NULL;

#define PGXP_VERTEX_PAGE_ENTRIES 256
#define PGXP_VERTEX_PAGES (VERTEX_CACHE_SIZE / PGXP_VERTEX_PAGE_ENTRIES)
/* Live vertices one state keeps: past this the state restores an empty
 * cache, every lookup then missing as with the cache off. */
#define PGXP_VERTEX_STATE_CAPACITY 16384
static uint32_t vertex_page_gen[PGXP_VERTEX_PAGES];

uint32_t cacheMode = 0;

/* Current write generation.  Bumped when a write session opens (i.e. on
 * every read -> write transition), which is what retires the previous
 * session's entries.
 *
 * It is only ever reset to 1 alongside a fresh calloc, never on its own:
 * resetting the counter while the buffer still holds tags from earlier
 * generations would make those stale entries validate again, which is
 * exactly the bug being fixed.  31 bits at one bump per frame is over a
 * year of continuous play, so the wrap is not reachable in practice; the
 * saturating guard below makes it a permanent refusal rather than a
 * wrap-to-collision if it ever were. */
static uint32_t cacheGen = 1;

/* Instrumentation, mirroring the PGXP_GetColorStats idiom.  Indices:
 *   0 writes                    3 read attempts
 *   1 writes marked ambiguous   4 read hits
 *   2 writes retiring an older  5 reads refused: stale generation
 *     generation                6 reads refused: ambiguous cell
 *
 * Behind PGXP_DIAG and compiled out otherwise; see pgxp_gte.h.  These
 * shipped unconditional in c478571d, which was wrong for the same reason
 * the transform counters were: [0] and [3] are per-vertex on a live
 * feature path, and a counter nobody reads in a shipping build has no
 * business costing anything there. */
#if PGXP_DIAG
static uint32_t vcache_stats[7];
#define VCACHE_STAT(i) (vcache_stats[i]++)

#else
#define VCACHE_STAT(i) ((void)0)
#endif

void PGXP_GetVertexCacheStats(uint32_t stats[7])
{
	unsigned i;
	for (i = 0; i < 7; i++)
#if PGXP_DIAG
		stats[i] = vcache_stats[i];
#else
		/* Callable in every build so consumers need no ifdef of their
		 * own; a non-PGXP_DIAG build simply has nothing to report. */
		stats[i] = 0;
#endif
}

/* Allocate the vertex cache when its mode is turned on. On failure
 * the cache stays NULL and every lookup misses. */
void PGXP_AllocVertexCache(void)
{
	if (vertexCache)
		return;
	vertexCache = (PGXP_cache_entry*)calloc(VERTEX_CACHE_SIZE, sizeof(PGXP_cache_entry));
	/* Zeroed, so every tag reads as empty and restarting the
	 * generation counter cannot resurrect anything. */
	cacheGen  = 1;
	cacheMode = mode_init;
	memset(vertex_page_gen, 0, sizeof(vertex_page_gen));
#if PGXP_DIAG
	memset(vcache_stats, 0, sizeof(vcache_stats));
#endif
}

size_t PGXP_VertexCacheBytes(void)
{
	return vertexCache ? VERTEX_CACHE_SIZE * sizeof(PGXP_cache_entry) : 0;
}

/* Free the heap-allocated vertex cache.  Safe to call when the
 * cache was never allocated (e.g. PGXP_VERTEX_CACHE was never on).
 * Called from PGXP_Shutdown (retro_deinit) and from the mode-toggle
 * path in pgxp_main.c when the vertex cache bit is cleared. */
void PGXP_FreeVertexCache(void)
{
	if (vertexCache)
	{
		free(vertexCache);
		vertexCache = NULL;
	}
	cacheMode = mode_init;
	/* No allocation retains old tags, so this epoch can safely restart. */
	cacheGen = 0;
}

void PGXP_InvalidateVertexCache(void)
{
	if (cacheGen == 0x7fffffffu && vertexCache)
	{
		memset(vertexCache, 0, VERTEX_CACHE_SIZE * sizeof(*vertexCache));
		memset(vertex_page_gen, 0, sizeof(vertex_page_gen));
		cacheGen = 0;
	}
	cacheGen++;
	cacheMode = mode_init;
}

void PGXP_CacheVertex(int16_t sx, int16_t sy, const PGXP_value* _pVertex)
{
	const PGXP_value*	pNewVertex = (const PGXP_value*)_pVertex;
	PGXP_cache_entry*	pOldVertex = NULL;

	if (!vertexCache)
		return;

	if (cacheMode != mode_write)
	{
		/* First vertex of write session (frame?).
		 *
		 * Opening a generation here is what retires the previous
		 * session's entries.  Note the asymmetry with a naive
		 * "clear the cache each frame": a game that transforms its
		 * geometry once and then re-draws the same display list for
		 * many frames issues no writes in those frames, so no
		 * generation opens and its entries stay legitimately live.
		 * Only a fresh transform batch retires the old one. */
		PGXP_InvalidateVertexCache();
		cacheMode = mode_write;
	}

	if (VERTEX_CACHE_IN_RANGE(sx, sy))
	{
		uint32_t tag = PGXP_TAG_MAKE(cacheGen);

		pOldVertex = &vertexCache[VERTEX_CACHE_INDEX(sx, sy)];

		VCACHE_STAT(0);

		if (PGXP_TAG_GEN(pOldVertex->tag) == cacheGen)
		{
			/* Something already claimed this cell this generation.
			 * If it is bit-identical the game simply transformed the
			 * same vertex twice (RTPT overlap, a redundant RTPS) and
			 * there is nothing ambiguous about it - the transform is
			 * deterministic, so equal inputs give equal bits and an
			 * exact compare is the right test.  Otherwise two
			 * distinct vertices project to the same pixel and the
			 * cell can no longer answer for either of them. */
			if (pOldVertex->x != pNewVertex->x ||
			    pOldVertex->y != pNewVertex->y ||
			    pOldVertex->z != pNewVertex->z)
			{
				pOldVertex->tag |= PGXP_TAG_AMBIGUOUS;
				VCACHE_STAT(1);
				return;
			}
			/* Identical rewrite: nothing to do, and in particular do
			 * not clear an ambiguous mark already set this
			 * generation. */
			return;
		}

		if (pOldVertex->tag != 0)
			VCACHE_STAT(2);

		/* Write vertex into cache */
		pOldVertex->x   = pNewVertex->x;
		pOldVertex->y   = pNewVertex->y;
		pOldVertex->z   = pNewVertex->z;
		pOldVertex->tag = tag;
		vertex_page_gen[(pOldVertex - vertexCache) / PGXP_VERTEX_PAGE_ENTRIES] = cacheGen;
	}
}

struct pgxp_live_vertex
{
	uint32_t index;
	PGXP_cache_entry value;
};

struct pgxp_vertex_state
{
	size_t count;
};

static struct pgxp_vertex_state *vertex_states;
static struct pgxp_live_vertex *vertex_state_data;
static unsigned vertex_state_count;

/* Writes at most max entries to out; returns the live count. */
static size_t pgxp_live_vertices(struct pgxp_live_vertex *out, size_t max)
{
	size_t count = 0;
	unsigned page, i;

	for (page = 0; page < PGXP_VERTEX_PAGES; page++)
	{
		unsigned start = page * PGXP_VERTEX_PAGE_ENTRIES;
		if (vertex_page_gen[page] != cacheGen)
			continue;
		for (i = start; i < start + PGXP_VERTEX_PAGE_ENTRIES; i++)
			if (PGXP_TAG_GEN(vertexCache[i].tag) == cacheGen)
			{
				if (count < max)
				{
					out[count].index = i;
					out[count].value = vertexCache[i];
				}
				count++;
			}
	}
	return count;
}

bool PGXP_VertexStateReserve(unsigned slots)
{
	if (vertex_states)
		return true;
	vertex_states = (struct pgxp_vertex_state *)calloc(slots,
			sizeof(*vertex_states));
	vertex_state_data = (struct pgxp_live_vertex *)malloc((size_t)slots *
			PGXP_VERTEX_STATE_CAPACITY * sizeof(*vertex_state_data));
	if (!vertex_states || !vertex_state_data)
	{
		PGXP_VertexStateRelease();
		return false;
	}
	vertex_state_count = slots;
	return true;
}

void PGXP_VertexStateRelease(void)
{
	free(vertex_states);
	free(vertex_state_data);
	vertex_states      = NULL;
	vertex_state_data  = NULL;
	vertex_state_count = 0;
}

void PGXP_VertexStateSave(unsigned slot)
{
	struct pgxp_vertex_state *state;
	if (slot >= vertex_state_count)
		return;
	state = &vertex_states[slot];
	state->count = 0;
	if (!vertexCache)
		return;
	state->count = pgxp_live_vertices(vertex_state_data +
			(size_t)slot * PGXP_VERTEX_STATE_CAPACITY,
			PGXP_VERTEX_STATE_CAPACITY);
	if (state->count > PGXP_VERTEX_STATE_CAPACITY)
		state->count = 0;
}

void PGXP_VertexStateLoad(unsigned slot)
{
	const struct pgxp_vertex_state *state;
	const struct pgxp_live_vertex *vertices;
	size_t i;

	if (slot >= vertex_state_count || !vertexCache)
		return;
	state    = &vertex_states[slot];
	vertices = vertex_state_data + (size_t)slot * PGXP_VERTEX_STATE_CAPACITY;
	/* A new generation retires every entry; the live ones are retagged. */
	if (cacheGen == 0x7FFFFFFFu)
	{
		memset(vertexCache, 0, VERTEX_CACHE_SIZE * sizeof(*vertexCache));
		memset(vertex_page_gen, 0, sizeof(vertex_page_gen));
		cacheGen = 1;
	}
	cacheGen++;
	for (i = 0; i < state->count; i++)
	{
		unsigned index = vertices[i].index;
		vertexCache[index] = vertices[i].value;
		vertexCache[index].tag = PGXP_TAG_MAKE(cacheGen) |
				(vertices[i].value.tag & PGXP_TAG_AMBIGUOUS);
		vertex_page_gen[index / PGXP_VERTEX_PAGE_ENTRIES] = cacheGen;
	}
}

static PGXP_cache_entry* PGXP_GetCachedVertex(int16_t sx, int16_t sy)
{
	if (!vertexCache)
		return NULL;

	/* First vertex of read session (frame?) */
	cacheMode = mode_read;

	if (VERTEX_CACHE_IN_RANGE(sx, sy))
	{
		PGXP_cache_entry *e = &vertexCache[VERTEX_CACHE_INDEX(sx, sy)];

		VCACHE_STAT(3);

		/* The accept decision lives here rather than at the call site.
		 * Previously the caller had to remember to test gFlags == 1
		 * itself, which is the kind of check that gets dropped when a
		 * second consumer is added; returning NULL for anything we
		 * will not stand behind makes the refusal unskippable. */
		if (e->tag == 0)
			return NULL;                       /* never written */

		if (PGXP_TAG_GEN(e->tag) != cacheGen)
		{
			VCACHE_STAT(5);                 /* retired generation */
			return NULL;
		}

		if (e->tag & PGXP_TAG_AMBIGUOUS)
		{
			VCACHE_STAT(6);                 /* pixel claimed twice */
			return NULL;
		}

		VCACHE_STAT(4);
		return e;
	}

	return NULL;
}


/* ============================================================
 * PGXP Implementation
 * ============================================================ */

const uint32_t primStrideTable[] = { 1, 2, 1, 2, 2, 3, 2, 3, 0 };
const uint32_t primCountTable[] = { 3, 3, 4, 4, 3, 3, 4, 4, 0 };

PGXP_value*	PGXP_Mem = NULL;	/* pointer to parallel memory */
uint32_t	currentAddr = 0;	/* address of current DMA */

uint32_t	numVertices = 0;	/* iCB: Used for glVertex3fv fix */
uint32_t	vertexIdx = 0;

/* Set current DMA address and pointer to parallel memory */
void GPUpgxpMemory(uint32_t addr, uint8_t* pVRAM)
{
	PGXP_Mem = (PGXP_value*)(pVRAM);
	currentAddr = addr;
}

/* Set current DMA address */
void PGXP_SetAddress(uint32_t addr)
{
	currentAddr = addr;
}

/* Get single parallel vertex value */
/* Same treatment as the vertex cache counters above: measurement only,
 * so it is compiled out of a shipping build.  Pre-dates PGXP_DIAG; folded
 * in here so the tree has one convention for instrumentation rather than
 * two.  tools/pgxp_color builds with -DPGXP_DIAG=1, which is what its
 * range harness needs to read these back. */
#if PGXP_DIAG
static uint32_t color_stats[4]; /* attempts, hits, value miss, quant miss */
#define COLOR_STAT(i) (color_stats[i]++)
#else
#define COLOR_STAT(i) ((void)0)
#endif

/* Over-range measurement.
 *
 * The hit rate answers "can the precise colour be recovered". It does not
 * answer "is there anything above white to recover", and for the HDR
 * renderer slice that second question is the one that decides the feature:
 * a high hit rate over content whose lighting never exceeds the Color FIFO
 * ceiling buys exactly nothing, because every recovered value requantizes to
 * the byte the architectural path already had.
 *
 * Only accepted words are counted -- a shadow that was refused cannot be
 * used no matter how bright it is. Buckets are on the peak channel relative
 * to the 255 ceiling, so bucket 0 is a colour that would clip slightly and
 * bucket 3 is one the GTE computed at more than twice white. */
#if PGXP_DIAG
static uint32_t color_over;          /* accepted words with any channel > 255 */
static uint32_t color_over_bucket[4];/* (1,1.25] (1.25,1.5] (1.5,2] (2,inf) */
static float    color_peak;          /* largest channel seen, 8-bit scale */

static void color_note_range(float r, float g, float b)
{
   float peak = r;
   float ratio;

   if (g > peak) peak = g;
   if (b > peak) peak = b;

   if (peak > color_peak)
      color_peak = peak;

   if (!(peak > 255.0f))
      return;

   color_over++;
   ratio = peak / 255.0f;
   if (ratio <= 1.25f)      color_over_bucket[0]++;
   else if (ratio <= 1.5f)  color_over_bucket[1]++;
   else if (ratio <= 2.0f)  color_over_bucket[2]++;
   else                     color_over_bucket[3]++;
}
#endif

/* Requantize a shadow channel exactly as gte.c's MAC_to_RGB_FIFO did:
 * MACn >> 4 is an arithmetic shift (floor), then Lm_C saturates to
 * 0..0xFF.  The shadow holds MACn/16.0f, so floor+saturate here inverts
 * it bit-exactly wherever the result is not saturated (the float is
 * exact below 2^24, see the push site), and saturation absorbs any
 * conversion rounding above that.  Returns -1 for non-finite input so
 * a corrupt shadow can never match. */
static int32_t pgxp_requant8(float f)
{
	int32_t q;
	if (!(f >= -2147483648.0f && f < 2147483648.0f))
		return -1;
	q = (int32_t)floor((double)f);
	if (q < 0)
		return 0;
	if (q > 0xFF)
		return 0xFF;
	return q;
}

const PGXP_value *PGXP_AcceptColor(const uint32_t offset, const uint32_t* addr)
{
	const PGXP_value* col = PGXP_ReadCB(offset);
	uint32_t word         = *addr;

	COLOR_STAT(0);

	if (col && (col->flags & PGXP_COLOR) &&
	    (((col->value ^ word) & 0x00FFFFFFu) == 0))
	{
		/* Byte 3 is the GP0 command code and is excluded from the value
		 * match: the swc2-$22 idiom carries it through the GTE CD field
		 * (full-word match), while the mfc2+or idiom rewrites it on the
		 * CPU.  The requantization test below is the actual guarantee
		 * either way. */
		if (pgxp_requant8(col->x) == (int32_t)(word & 0xFF) &&
		    pgxp_requant8(col->y) == (int32_t)((word >> 8) & 0xFF) &&
		    pgxp_requant8(col->z) == (int32_t)((word >> 16) & 0xFF))
		{
#if PGXP_DIAG
			color_note_range(col->x, col->y, col->z);
#endif
			COLOR_STAT(1);
			return col;
		}
		COLOR_STAT(3);
	}
	else
		COLOR_STAT(2);
	return NULL;
}

int PGXP_GetColor(const uint32_t offset, const uint32_t* addr, float* out_rgb)
{
	const PGXP_value *col = PGXP_AcceptColor(offset, addr);
	if (!col)
		return 0;
	if (out_rgb)
	{
		out_rgb[0] = col->x;
		out_rgb[1] = col->y;
		out_rgb[2] = col->z;
	}
	return 1;
}

const PGXP_fog *PGXP_FogOf(const PGXP_value *col)
{
	return PGXP_GTE_FogOf(col->count);
}

int PGXP_GetFog(const uint32_t offset, const uint32_t* addr,
		float out_pre[3], float out_fc[3], float* out_t)
{
	const PGXP_value *col = PGXP_AcceptColor(offset, addr);
	const PGXP_fog   *fog = col ? PGXP_FogOf(col) : NULL;
	if (!fog)
		return 0;
	out_pre[0] = fog->pre[0]; out_pre[1] = fog->pre[1]; out_pre[2] = fog->pre[2];
	out_fc[0]  = fog->fc[0];  out_fc[1]  = fog->fc[1];  out_fc[2]  = fog->fc[2];
	*out_t     = fog->t;
	return 1;
}

void PGXP_GetColorRangeStats(uint32_t *over, uint32_t buckets[4], float *peak)
{
#if PGXP_DIAG
	if (over)
		*over = color_over;
	if (buckets)
	{
		buckets[0] = color_over_bucket[0];
		buckets[1] = color_over_bucket[1];
		buckets[2] = color_over_bucket[2];
		buckets[3] = color_over_bucket[3];
	}
	if (peak)
		*peak = color_peak;
#else
	if (over)
		*over = 0;
	if (buckets)
		memset(buckets, 0, 4 * sizeof(*buckets));
	if (peak)
		*peak = 0.f;
#endif
}

void PGXP_GetColorStats(uint32_t stats[4])
{
#if PGXP_DIAG
	stats[0] = color_stats[0];
	stats[1] = color_stats[1];
	stats[2] = color_stats[2];
	stats[3] = color_stats[3];
#else
	/* Kept callable so consumers need no ifdef of their own; a
	 * non-PGXP_DIAG build simply has nothing to report. */
	stats[0] = stats[1] = stats[2] = stats[3] = 0;
#endif
}

#include "pgxp_picture.h"

static pgxp_picture_state pgxp_pictures;

void PGXP_AllocPictures(void)
{
	if (!pgxp_picture_alloc(&pgxp_pictures))
		pgxp_picture_free(&pgxp_pictures);
	if (PGXP_PrecisePicture())
		pgxp_picture_reset();
}

void PGXP_FreePictures(void)
{
	pgxp_picture_free(&pgxp_pictures);
}

/* The factor the depths projected now are to the game's own view's
 * (PATCH_MANAGER_GEOMETRY_SCALE_PORT); 1 at each picture's start */
static float pgxp_picture_scale = 1.0f;

/* the depth it is kept with */
float PGXP_PictureVertex(uint32_t value, float x, float y, float z)
{
	z *= pgxp_picture_scale;
	pgxp_picture_put(&pgxp_pictures, value, x, y, z);
	return z;
}

void PGXP_PictureScale(uint32_t factor)
{
	pgxp_picture_scale = (factor > 1 && factor <= 16) ? (float)factor : 1.0f;
}

int PGXP_PictureLatest(uint32_t value, float *x, float *y, float *z)
{
	pgxp_picture_cand c;
	if (!pgxp_picture_latest(&pgxp_pictures, value, &c))
		return 0;
	*x = c.x;
	*y = c.y;
	*z = c.z;
	return 1;
}

/* How many vertices had been projected when each of the last pictures
 * was sent, newest first, a picture with no vertex of its own not
 * counted. A vertex that came with its word from memory is the
 * picture's own when it was projected since the oldest: older, it was
 * left behind where something else has since put the same word */
#define PGXP_PICTURE_SENT 3
static uint32_t pgxp_picture_sent[PGXP_PICTURE_SENT];

int PGXP_PictureFresh(uint32_t count)
{
	uint32_t now = PGXP_VertexPushCount();
	return (now - count) <= (now - pgxp_picture_sent[PGXP_PICTURE_SENT - 1]);
}

void PGXP_PictureEnd(void)
{
	uint32_t now = PGXP_VertexPushCount();
	if (now != pgxp_picture_sent[0])
	{
		unsigned i;
		for (i = PGXP_PICTURE_SENT - 1; i > 0; i--)
			pgxp_picture_sent[i] = pgxp_picture_sent[i - 1];
		pgxp_picture_sent[0] = now;
	}
	pgxp_picture_scale = 1.0f;
	pgxp_picture_end(&pgxp_pictures);
}

void PGXP_PictureBegin(void)
{
	pgxp_picture_scale = 1.0f;
	if (PGXP_GetModes() & PGXP_MODE_PATCH)
		pgxp_picture_begin(&pgxp_pictures);
}

/* The order of the vertex last given out: what a vertex word with more
 * than one candidate is matched against first */
static uint32_t pgxp_picture_last_seq;

/* Ordinary states have no projection history. Never use candidates or
 * freshness bounds from a picture that followed the restored one. */
static void pgxp_picture_reset(void)
{
	unsigned i;
	for (i = 0; i < PGXP_PICTURE_SENT; i++)
		pgxp_picture_sent[i] = PGXP_VertexPushCount();
	pgxp_picture_empty(&pgxp_pictures.table[0]);
	pgxp_picture_empty(&pgxp_pictures.table[1]);
	pgxp_pictures.build = pgxp_pictures.held = 0;
	pgxp_picture_last_seq = 0;
	pgxp_picture_scale = 1.0f;
}

/* projected within this many vertices of it: the same mesh */
#define PGXP_PICTURE_NEAR 64u

/* Whether the triangle whose command has the vertex word at offset words
 * (a quadrangle comes as two) may take vertices from the picture's
 * table. What the game laid out itself (its texts, its gauges) was not
 * projected, and where a corner of it falls on a pixel a projected
 * vertex lies in, that vertex is not the corner's: taken for it, it
 * would pull that corner alone off its pixel and give it a depth, and
 * the text would bend. Such a triangle is half an upright rectangle,
 * and some corner of it has no precise vertex at all, neither stored
 * with it nor in the table; what the game projected is not both (a face
 * it split has corners it made itself, but does not stand upright on
 * its pixels) */
static int pgxp_picture_projected(uint32_t offset, const uint32_t *addr)
{
	const uint32_t *base = addr - offset;
	uint32_t cmd = offset ? base[0] >> 24 : 0;
	unsigned stride, j;
	int16_t px[3], py[3];
	if (cmd < 0x20 || cmd > 0x3f)
		return 1;
	stride = 1 + ((cmd & 0x04) ? 1 : 0) + ((cmd & 0x10) ? 1 : 0);
	if ((offset - 1) % stride || (offset - 1) / stride >= 3)
		return 1;
	for (j = 0; j < 3; j++)
	{
		px[j] = (int16_t)(base[1 + j * stride] & 0xFFFFu);
		py[j] = (int16_t)(base[1 + j * stride] >> 16);
	}
	if (!pgxp_picture_upright(px, py))
		return 1;
	for (j = 0; j < 3; j++)
	{
		pgxp_picture_cand c[PGXP_PICTURE_CANDS];
		const PGXP_value *v = PGXP_ReadCB(1 + j * stride);
		if (v && (v->flags & VALID_01) == VALID_01
				&& v->value == base[1 + j * stride]
				&& !(v->flags & PGXP_HALF_DEPTH)
				&& PGXP_PictureFresh(v->count))
			continue;
		if (!pgxp_picture_get(&pgxp_pictures, base[1 + j * stride], c))
			return 0;
	}
	return 1;
}

/* The picture's own vertex for a polygon's vertex word, at offset words
 * into the polygon's command. Where the word has more than one candidate
 * the one projected nearest the polygon's other corners is it: a mesh's
 * corners are projected together, another object's that lands on the
 * same pixel at another time */
static int pgxp_picture_vertex(uint32_t offset, const uint32_t *addr,
		float *x, float *y, float *z)
{
	pgxp_picture_cand c[PGXP_PICTURE_CANDS];
	unsigned n = pgxp_picture_get(&pgxp_pictures, *addr, c);
	unsigned k = 0;
	if (!n || !pgxp_picture_projected(offset, addr))
		return 0;
	/* a polygon's corners, where its command shows them, are chosen
	 * together */
	if (n > 1 && offset)
	{
		const uint32_t *base = addr - offset;
		uint32_t cmd = base[0] >> 24;
		if (cmd >= 0x20 && cmd <= 0x3f)
		{
			unsigned stride = 1 + ((cmd & 0x04) ? 1 : 0) + ((cmd & 0x10) ? 1 : 0);
			unsigned nv     = (cmd & 0x08) ? 4 : 3;
			unsigned me     = (offset - 1) / stride;
			if ((offset - 1) % stride == 0 && me < nv)
			{
				pgxp_picture_cand cc[4][PGXP_PICTURE_CANDS];
				uint32_t words[4];
				unsigned cn[4], idx[4], j;
				for (j = 0; j < nv; j++)
				{
					words[j] = base[1 + j * stride];
					cn[j]    = pgxp_picture_get(&pgxp_pictures, words[j], cc[j]);
				}
				if (pgxp_picture_corners(words, cc, cn, nv, idx))
				{
					k = idx[me];
					pgxp_picture_last_seq = cc[me][k].seq;
					*x = cc[me][k].x;
					*y = cc[me][k].y;
					*z = cc[me][k].z;
					return 1;
				}
			}
		}
	}
	if (n > 1)
		k = pgxp_picture_nearest(c, n, &pgxp_picture_last_seq, 1);
	/* the vertex given out before is mostly a corner of the same polygon:
	 * a candidate projected near it is the one. Else the polygon's own
	 * corners decide */
	if (n > 1 && (c[k].seq > pgxp_picture_last_seq
				? c[k].seq - pgxp_picture_last_seq
				: pgxp_picture_last_seq - c[k].seq) > PGXP_PICTURE_NEAR)
	{
		uint32_t ref[2 * PGXP_PICTURE_CANDS + 1];
		unsigned nref = 0;
		const uint32_t *base = addr - offset;
		uint32_t cmd = offset ? base[0] >> 24 : 0;
		/* a polygon (GP0 0x20..0x3f): its vertex words a stride apart
		 * after the command, a colour before each with Gouraud
		 * shading, a texture word after each when textured */
		if (cmd >= 0x20 && cmd <= 0x3f)
		{
			unsigned stride = 1 + ((cmd & 0x04) ? 1 : 0) + ((cmd & 0x10) ? 1 : 0);
			unsigned nv     = (cmd & 0x08) ? 4 : 3;
			if ((offset - 1) % stride == 0 && (offset - 1) / stride < nv)
			{
				pgxp_picture_cand o[PGXP_PICTURE_CANDS];
				unsigned j, m, pass;
				/* the corners with one vertex; if none has, all of
				 * the corners' candidates */
				for (pass = 0; pass < 2 && !nref; pass++)
					for (j = 0; j < nv; j++)
					{
						const uint32_t *w = base + 1 + j * stride;
						unsigned i;
						if (w == addr)
							continue;
						m = pgxp_picture_get(&pgxp_pictures, *w, o);
						if (!pass && m == 1)
							ref[nref++] = o[0].seq;
						else if (pass)
							for (i = 0; i < m && nref < 2 * PGXP_PICTURE_CANDS; i++)
								ref[nref++] = o[i].seq;
					}
			}
		}
		if (!nref)
			ref[nref++] = pgxp_picture_last_seq;
		k = pgxp_picture_nearest(c, n, ref, nref);
	}
	pgxp_picture_last_seq = c[k].seq;
	*x = c[k].x;
	*y = c[k].y;
	*z = c[k].z;
	return 1;
}

int PGXP_GetVertex(const uint32_t offset, const uint32_t* addr, OGLVertex* pOutput, int xOffs, int yOffs)
{
	PGXP_value* vert = PGXP_ReadCB(offset);          /* pointer to vertex */

	/* The GP0 vertex word packs sy in the high 16 bits and sx in
	 * the low 16 bits.  Unpack with shifts on the u32 rather than
	 * aliasing addr through `short*` (which is strict-aliasing UB
	 * since addr's effective type is `unsigned int`). */
	uint32_t psxWord = *addr;
	int16_t psxX = (int16_t)(psxWord & 0xFFFF);
	int16_t psxY = (int16_t)(psxWord >> 16);
	float x, y;

	/* Missing precision must still produce a completely initialized vertex. */
	pOutput->z = 0.95f;
	pOutput->w = 1.f;
	pOutput->valid_w = 0;

	/* Patch Manager uses the current picture's projected corner. For
	 * ordinary PGXP, limit unprojected CPU coordinates to nearby values. */
	if (vert && ((vert->flags & VALID_01) == VALID_01) && (vert->value == psxWord) &&
		isfinite(vert->x) && isfinite(vert->y) &&
		((PGXP_GetModes() & PGXP_MODE_PATCH) ?
		 (!(vert->flags & PGXP_HALF_DEPTH) && PGXP_PictureFresh(vert->count)) :
		 ((vert->flags & VALID_2) || (vert->count && !(vert->flags & PGXP_HALF_DEPTH)) ||
		  (fabsf(vert->x - psxX) <= 8.f && fabsf(vert->y - psxY) <= 8.f))))
	{
		/* There is a value here with valid X and Y coordinates */
		x = (vert->x + xOffs);
		y = (vert->y + yOffs);
		pOutput->z = 0.95f;
		if ((vert->flags & VALID_2) == VALID_2 && isfinite(vert->z))
		{
			pOutput->w = vert->z;
			pOutput->valid_w = 1;
		}
	}
	else if ((PGXP_GetModes() & PGXP_MODE_PATCH)
			&& pgxp_picture_vertex(offset, addr,
				&x, &y, &pOutput->w))
	{
		/* The picture's own vertex for this screen word */
		x      += xOffs;
		y      += yOffs;
		pOutput->z       = 0.95f;
		pOutput->valid_w = 1;
	}
	else
	{
		/* Look in cache for valid vertex.  The cache holds a smaller
		 * struct (just x/y/z/tag) than the FIFO/CB, so we use a
		 * separate local rather than aliasing `vert`.  A non-NULL
		 * return is already fully validated - current generation,
		 * unambiguous - so there is no flag test to repeat here. */
		PGXP_cache_entry* cache_vert = (PGXP_GetModes() & PGXP_VERTEX_CACHE) &&
			!(vert && vert->value == psxWord && (vert->flags & PGXP_COLOR))
			? PGXP_GetCachedVertex(psxX, psxY) : NULL;
		if (cache_vert && isfinite(cache_vert->x) && isfinite(cache_vert->y))
		{
			/* a value is found, it is from the current session and is unambiguous (there was only one value recorded at that position) */
			x = cache_vert->x + xOffs;
			y = cache_vert->y + yOffs;
			pOutput->z = 0.95f;
			pOutput->w = cache_vert->z;
			pOutput->valid_w = 0;	/* iCB: Getting the wrong w component causes too great an error when using perspective correction so disable it */
		}
		else
		{
			x = (float)psxX + xOffs;
			y = (float)psxY + yOffs;
			pOutput->valid_w = 0;
		}
	}

#ifdef __SSE2__
	/* In one: the caller reads both at once, which waits for two writes
	 * until they are in the cache */
	_mm_storel_pi((__m64*)&pOutput->x, PGXP_WrapScreenPair(x, y));
#else
	x = PGXP_WrapScreenCoordinate(x);
	y = PGXP_WrapScreenCoordinate(y);
	pOutput->x = x;
	pOutput->y = y;
#endif

	return 1;
}

size_t PGXP_GPUStateSize(void)
{
	size_t size = sizeof(fifo_banks[0]) + sizeof(cacheMode);
	if (PGXP_PrecisePicture())
		size += sizeof(pgxp_picture_sent) + sizeof(pgxp_picture_last_seq) +
			sizeof(pgxp_picture_scale) + sizeof(pgxp_pictures.build) +
			sizeof(pgxp_pictures.held) + 2 * (sizeof(uint32_t) +
			PGXP_PICTURE_SLOTS * sizeof(uint16_t) +
			PGXP_PICTURE_FULL * sizeof(pgxp_picture_entry));
	return size;
}

void PGXP_GPUState(uint8_t *data, bool load)
{
	pgxp_state_copy(&data, FIFO, sizeof(fifo_banks[0]), load);
	pgxp_state_copy(&data, &cacheMode, sizeof(cacheMode), load);
	if (PGXP_PrecisePicture())
	{
		unsigned i;
		/* In-process snapshots need both the picture being drawn and the
		 * one being built. Copy only live entries and no host pointers. */
		pgxp_state_copy(&data, pgxp_picture_sent, sizeof(pgxp_picture_sent), load);
		pgxp_state_copy(&data, &pgxp_picture_last_seq, sizeof(pgxp_picture_last_seq), load);
		pgxp_state_copy(&data, &pgxp_picture_scale, sizeof(pgxp_picture_scale), load);
		pgxp_state_copy(&data, &pgxp_pictures.build, sizeof(pgxp_pictures.build), load);
		pgxp_state_copy(&data, &pgxp_pictures.held, sizeof(pgxp_pictures.held), load);
		for (i = 0; i < 2; i++)
		{
			pgxp_picture_table *t = &pgxp_pictures.table[i];
			uint32_t count = t->count;
			pgxp_state_copy(&data, &count, sizeof(count), load);
			if (!t->entries)
			{
				if (count)
					data += PGXP_PICTURE_SLOTS * sizeof(*t->slots) +
						count * sizeof(*t->entries);
				continue;
			}
			if (count)
			{
				pgxp_state_copy(&data, t->slots, PGXP_PICTURE_SLOTS * sizeof(*t->slots), load);
				pgxp_state_copy(&data, t->entries, count * sizeof(*t->entries), load);
			}
			else if (load)
				pgxp_picture_empty(t);
			t->count = count;
		}
	}
}
