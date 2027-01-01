// SPDX-License-Identifier: LGPL-2.1-or-later
/*
 * Copyright (C) 2015-2021 Paul Cercueil <paul@crapouillou.net>
 */

#include "blockcache.h"
#include "debug.h"
#include "lightrec-private.h"
#include "memmanager.h"
#include "reaper.h"
#include "recompiler.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* Must be power of two */
#define LUT_SIZE 0x4000

#define RESET_MAX 1024

struct blockcache {
	struct lightrec_state *state;
	u32 max_block_ops;
	struct block * lut[LUT_SIZE];
	/* LUT entries the reaper reinstalls in one pass: their PCs, and a
	 * bit per entry (code_lut_size of them, patch memory's too) so a
	 * block run again before then is not queued twice */
	u32 reset_pc[RESET_MAX];
	unsigned int nb_reset;
	u32 reset_pending[];
};

u16 lightrec_get_lut_entry(const struct block *block)
{
	return (kunseg(block->pc) >> 2) & (LUT_SIZE - 1);
}

struct block * lightrec_find_block(struct blockcache *cache, u32 pc)
{
	struct block *block;

	pc = kunseg(pc);

	for (block = cache->lut[(pc >> 2) & (LUT_SIZE - 1)];
	     block; block = block->next)
		if (kunseg(block->pc) == pc)
			return block;

	return NULL;
}

struct block * lightrec_find_block_from_lut(struct blockcache *cache,
					    u16 lut_entry, u32 addr_in_block)
{
	struct block *block;
	u32 pc;

	addr_in_block = kunseg(addr_in_block);

	for (block = cache->lut[lut_entry]; block; block = block->next) {
		pc = kunseg(block->pc);
		if (addr_in_block >= pc &&
		    addr_in_block < pc + (block->nb_ops << 2))
			return block;
	}

	return NULL;
}

void remove_from_code_lut(struct blockcache *cache, struct block *block)
{
	struct lightrec_state *state = cache->state;
	u32 offset = lut_offset(state, block->pc);

	if (block->function) {
		memset(lut_address(state, offset), 0,
		       block->nb_ops * lut_elm_size(state));
	}
}

static void lightrec_account_block_pages(struct blockcache *cache,
					 const struct block *block, s32 inc)
{
	struct lightrec_state *state = cache->state;
	u32 start, end, page;

	/* Patch memory keeps no page counts, only its per-word bits */
	if (cache->state->patch_code_map && is_patch_mem(kunseg(block->pc))) {
		if (inc > 0)
			lightrec_mark_block_pages(cache->state, block);
		return;
	}

	/* Only RAM (and its mirrors) can host self-modified code blocks
	 * that we track here; skip BIOS and other maps. */
	if (kunseg(block->pc) >= RAM_WINDOW_SIZE)
		return;

	start = (kunseg(block->pc) & (state->ram_size - 1)) >> CODE_PAGE_SHIFT;
	end = ((kunseg(block->pc) & (state->ram_size - 1))
	       + (block->nb_ops << 2) - 1) >> CODE_PAGE_SHIFT;

	for (page = start; page <= end && page < (state->ram_size >> CODE_PAGE_SHIFT); page++)
		cache->state->nb_blocks_in_page[page] += inc;

	if (inc > 0)
		lightrec_mark_block_pages(cache->state, block);
}

/* Set the per-word bits over the range of this block, so that stores
 * into it will trigger a re-validation walk. Must be called whenever the
 * block is (re-)installed in the code LUT. */
void lightrec_mark_block_pages(struct lightrec_state *state,
			       const struct block *block)
{
	u32 start, end, w;

	if (state->patch_code_map && is_patch_mem(kunseg(block->pc))) {
		start = (kunseg(block->pc) - PATCH_MEM_BASE) >> 2;
		end = start + block->nb_ops;
		for (w = start; w < end && w < PATCH_MEM_SIZE / 4; w++)
			state->patch_code_map[w] = 1;
		return;
	}

	if (kunseg(block->pc) >= RAM_WINDOW_SIZE)
		return;

	start = ((kunseg(block->pc) & (state->ram_size - 1)) >> 2);
	end = start + block->nb_ops;
	if (end > (state->ram_size >> 2))
		end = state->ram_size >> 2;

	for (w = start; w < end; w++)
		*lightrec_walk_word(state, w >> 5) |= BIT(w & 0x1f);
}

void lightrec_register_block(struct blockcache *cache, struct block *block)
{
	lightrec_account_block_pages(cache, block, 1);
	u32 pc = kunseg(block->pc);

	/* High-water mark of the longest block ever registered; bounds the
	 * lookback of the range walk in
	 * lightrec_invalidate_blocks_in_range(). */
	if (block->nb_ops > cache->max_block_ops)
		cache->max_block_ops = block->nb_ops;
	struct block *old;

	old = cache->lut[(pc >> 2) & (LUT_SIZE - 1)];
	if (old)
		block->next = old;

	cache->lut[(pc >> 2) & (LUT_SIZE - 1)] = block;

	remove_from_code_lut(cache, block);
}

/* lightrec_register_block() while there are free ranges
 * (lightrec_set_free_ranges): a block that starts in one is free. It is
 * compiled to count no cycles, and in free code for its C calls; until it
 * is compiled it is interpreted as a free block
 * (lightrec_emulate_block_free) */
void lightrec_register_block_free(struct blockcache *cache, struct block *block)
{
	if (lightrec_pc_is_free(cache->state, block->pc))
		block_set_flags(block, BLOCK_FREE);

	lightrec_register_block(cache, block);
}

void lightrec_unregister_block(struct blockcache *cache, struct block *block)
{
	lightrec_account_block_pages(cache, block, -1);
	u32 pc = kunseg(block->pc);
	struct block *old = cache->lut[(pc >> 2) & (LUT_SIZE - 1)];

	if (old == block) {
		cache->lut[(pc >> 2) & (LUT_SIZE - 1)] = old->next;
		return;
	}

	for (; old; old = old->next) {
		if (old->next == block) {
			old->next = block->next;
			return;
		}
	}

	pr_err("Block at "PC_FMT" is not in cache\n", block->pc);
}

static bool lightrec_block_is_old(const struct lightrec_state *state,
				  const struct block *block)
{
	u32 diff = state->current_cycle - block->precompile_date;

	return diff > (1 << 27); /* About 4 seconds */
}

static void lightrec_free_blocks(struct blockcache *cache,
				 const struct block *except, bool all)
{
	struct lightrec_state *state = cache->state;
	struct block *block, *next;
	bool outdated = all;
	unsigned int i;
	u8 old_flags;

	for (i = 0; i < LUT_SIZE; i++) {
		for (block = cache->lut[i]; block; block = next) {
			next = block->next;

			if (except && block == except)
				continue;

			if (!all) {
				outdated = lightrec_block_is_old(state, block) ||
					lightrec_block_is_outdated(state, block);
			}

			if (!outdated)
				continue;

			old_flags = block_set_flags(block, BLOCK_IS_DEAD);

			if (!(old_flags & BLOCK_IS_DEAD)) {
				if (ENABLE_THREADED_COMPILER)
					lightrec_recompiler_remove(state->rec, block);

				pr_debug("Freeing outdated block at "PC_FMT"\n", block->pc);
				remove_from_code_lut(cache, block);
				lightrec_unregister_block(cache, block);
				lightrec_free_block(state, block);
			}
		}
	}
}

/* Whether the bit of any word of RAM from first to last is set */
static bool lightrec_range_has_code(struct lightrec_state *state,
				    u32 first, u32 last)
{
	u32 i, bits, end = last >> 5;

	for (i = first >> 5; i <= end; i++) {
		bits = *lightrec_walk_word(state, i);
		if (i == first >> 5)
			bits &= 0xffffffffu << (first & 0x1f);
		if (i == end)
			bits &= 0xffffffffu >> (31 - (last & 0x1f));
		if (bits)
			return true;
	}

	return false;
}

/* Clear the code LUT over the whole range of every block of a bucket that
 * overlaps RAM from start to end */
static void lightrec_clear_bucket(struct blockcache *cache, u32 bucket,
				  u32 start, u32 end)
{
	struct lightrec_state *state = cache->state;
	struct block *block;
	u32 block_start, block_end;

	for (block = cache->lut[bucket]; block; block = block->next) {
		/* A RAM write cannot reach patch memory's code */
		if (state->patch_code_map && is_patch_mem(kunseg(block->pc)))
			continue;
		block_start = kunseg(block->pc);
		if (block_start >= RAM_WINDOW_SIZE)
			continue;
		block_start &= state->ram_size - 1;
		block_end = block_start + (block->nb_ops << 2);

		if (block_start < end && start < block_end)
			memset(lut_address(state, lut_offset(state, block->pc)),
			       0, block->nb_ops * lut_elm_size(state));
	}
}

void lightrec_invalidate_blocks_in_range(struct blockcache *cache,
					 u32 start, u32 len)
{
	struct lightrec_state *state = cache->state;
	u32 end;
	u32 page, first_page, last_page, lookback, w;
	bool has_code = false;

	/* The bitmap and page counters cover physical RAM only. */
	if (!len || start >= state->ram_size)
		return;
	if (len > state->ram_size - start)
		len = state->ram_size - start;
	end = start + len - 1;

	first_page = start >> CODE_PAGE_SHIFT;
	last_page = end >> CODE_PAGE_SHIFT;

	for (page = first_page;
	     page <= last_page && page < (state->ram_size >> CODE_PAGE_SHIFT); page++)
		has_code |= cache->state->nb_blocks_in_page[page] != 0;

	/* No cached block overlaps the written pages. This is the common
	 * case for data writes; clear only the per-word bits covering the
	 * written range itself (bits can be left set by freed blocks, and
	 * would otherwise keep tripping the emitted store check) and skip
	 * the page expansion, the code LUT clear and the block walk. */
	if (!has_code) {
		for (w = (start >> 2) & ~31u; w <= (end >> 2); w += 32)
			*lightrec_walk_word(state, w >> 5) = 0;
		return;
	}

	/* Nor does any that is installed cover a word that was written: each
	 * has the bits of all of its words set (lightrec_mark_block_pages).
	 * Data beside code, in the same page, leaves the code alone, as it
	 * does where compiled code stores it. */
	if (!lightrec_range_has_code(state, start >> 2, end >> 2))
		return;

	/* Clear the code LUT entries of the written words, so that block
	 * heads inside the range stop dispatching into stale code. (Moved
	 * from lightrec_invalidate(); only needed when code is present.) */
	memset(lut_address(state, lut_offset(state, start)), 0,
	       (((end - start) >> 2) + 1) * lut_elm_size(state));

	/* Expand to whole pages: every block head overlapping the window
	 * is cleared below, so the per-word bits of the whole window can
	 * be cleared as well. This makes bulk overwrites of cached code
	 * (e.g. an executable load) take this path once per page instead
	 * of once per word. */
	start = first_page << CODE_PAGE_SHIFT;
	end = ((last_page + 1) << CODE_PAGE_SHIFT);

	/* A block whose entry point precedes the written range will not be
	 * caught by clearing the LUT entries of the written words; its
	 * staleness check only looks at the entry-point LUT slot. Clear the
	 * code LUT over the whole range of every block overlapping the
	 * window, so that the next fetch re-validates the block against
	 * the current code in memory. Clearing the full range (and not
	 * just the entry slot) also drops the inner entry points that
	 * compilation may have installed for covered blocks; those would
	 * otherwise keep dispatching straight into the stale code.
	 *
	 * The hash of the block cache is address-local ((pc >> 2) masked),
	 * so every block whose start address lies in
	 * [start - longest_block, end] has its bucket inside a contiguous
	 * (modulo wrap-around) index range; blocks starting earlier cannot
	 * reach the written range. Walking that bucket range instead of
	 * the whole table makes invalidation cost proportional to the
	 * written size, not to the number of cached blocks.
	 *
	 * Of those, a block with anything in the code LUT has the bits of all
	 * of its words set, its first one's too: the buckets of the others
	 * are passed by, 32 at a time where none has its own. */
	lookback = cache->max_block_ops << 2;
	lookback = lookback < start ? start - lookback : 0;

	if ((end - lookback) >> 2 >= LUT_SIZE) {
		for (w = 0; w < LUT_SIZE; w++)
			lightrec_clear_bucket(cache, w, start, end);
	} else {
		for (w = lookback >> 2; w < (end >> 2); w++) {
			u32 bits = *lightrec_walk_word(state, w >> 5)
				>> (w & 0x1f);

			if (!bits)
				w |= 0x1f;
			else if (bits & 1)
				lightrec_clear_bucket(cache, w & (LUT_SIZE - 1),
						      start, end);
		}
	}

	for (w = start >> 2; w < (end >> 2); w += 32)
		*lightrec_walk_word(state, w >> 5) = 0;
}

void lightrec_remove_outdated_blocks(struct blockcache *cache,
				     const struct block *except)
{
	pr_info("Running out of code space. Cleaning block cache...\n");

	lightrec_free_blocks(cache, except, false);
}

void lightrec_free_all_blocks(struct blockcache *cache)
{
	lightrec_free_blocks(cache, NULL, true);
}

void lightrec_free_block_cache(struct blockcache *cache)
{
	lightrec_free_all_blocks(cache);
	cache->state->block_cache = NULL;
	lightrec_free(cache->state, MEM_FOR_LIGHTREC, sizeof(*cache) +
		      cache->state->code_lut_size / 8, cache);
}

struct blockcache * lightrec_blockcache_init(struct lightrec_state *state)
{
	struct blockcache *cache;

	cache = lightrec_calloc(state, MEM_FOR_LIGHTREC, sizeof(*cache) +
			       state->code_lut_size / 8);
	if (!cache)
		return NULL;

	cache->state = state;

	return cache;
}

static inline u32 hash_rotl(u32 x, unsigned int r)
{
	return (x << r) | (x >> (32 - r));
}

#define HASH_P1 0x9E3779B1u
#define HASH_P2 0x85EBCA77u
#define HASH_P3 0xC2B2AE3Du
#define HASH_P4 0x27D4EB2Fu

u32 lightrec_calculate_block_hash(const struct block *block)
{
	const u32 *code = block->code;
	unsigned int n = block->nb_ops, i = 0;
	u32 hash;

	/* xxHash32's rounds over whole words: four lanes that do not wait
	 * on each other, where Jenkins' one-at-a-time hash made each word
	 * wait on the one before. Only compared with itself, never kept */
	if (n >= 4) {
		u32 a = HASH_P1 + HASH_P2, b = HASH_P2, c = 0, d = 0 - HASH_P1;

		for (; i + 4 <= n; i += 4) {
			a = hash_rotl(a + code[i + 0] * HASH_P2, 13) * HASH_P1;
			b = hash_rotl(b + code[i + 1] * HASH_P2, 13) * HASH_P1;
			c = hash_rotl(c + code[i + 2] * HASH_P2, 13) * HASH_P1;
			d = hash_rotl(d + code[i + 3] * HASH_P2, 13) * HASH_P1;
		}
		hash = hash_rotl(a, 1) + hash_rotl(b, 7)
			+ hash_rotl(c, 12) + hash_rotl(d, 18);
	} else {
		hash = HASH_P4;
	}

	hash += n * 4;
	for (; i < n; i++)
		hash = hash_rotl(hash + code[i] * HASH_P3, 17) * HASH_P4;

	hash ^= hash >> 15;
	hash *= HASH_P2;
	hash ^= hash >> 13;
	hash *= HASH_P3;
	hash ^= hash >> 16;

	return hash;
}

static void lightrec_reset_lut_offsets(struct lightrec_state *state, void *d)
{
	struct blockcache *cache = state->block_cache;
	struct block *block;
	unsigned int i;
	u32 pc, offset;

	/* The cache is freed before the reaper's last pass */
	if (!cache)
		return;

	for (i = 0; i < cache->nb_reset; i++) {
		pc = cache->reset_pc[i];
		offset = lut_offset(state, pc);
		cache->reset_pending[offset / 32] &= ~BIT(offset % 32);

		block = lightrec_find_block(cache, pc);
		if (!block || block_has_flag(block, BLOCK_IS_DEAD))
			continue;

		/* This runs some time after the staleness check that queued
		 * it; the code may have been overwritten in between.
		 * Re-validate before reinstalling - blindly installing the
		 * compiled function here can resurrect stale code, and leaving
		 * the entry empty forces a full re-validation through the C
		 * path on every subsequent dispatch of the block. */
		if (block->hash != lightrec_calculate_block_hash(block))
			continue;

		/* A block to compile again keeps asking: the recompiler may
		 * have had no slot for it */
		if (block->function &&
		    !block_has_flag(block, BLOCK_SHOULD_RECOMPILE))
			lut_write(state, offset, block->function);
		else
			lut_write(state, offset, state->get_next_block);
		lightrec_mark_block_pages(state, block);
	}

	cache->nb_reset = 0;
}

bool lightrec_block_is_outdated(struct lightrec_state *state, struct block *block)
{
	u32 offset = lut_offset(state, block->pc);
	bool outdated;

	if (!pc_has_lut(state, block->pc))
		return block->hash != lightrec_calculate_block_hash(block);

	if (lut_read(state, offset))
		return false;

	outdated = block->hash != lightrec_calculate_block_hash(block);
	if (likely(!outdated)) {
		/* The block was marked as outdated, but the content is still
		 * the same */

		if (block_has_flag(block, BLOCK_NEVER_COMPILE)) {
			/* Never compiled, so never covered by a block the
			 * threaded compiler installs entry points for: the
			 * resolver goes in its slot at once, and the block is
			 * not hashed again until a write to its words empties
			 * the slot (the interpreted code of a free range,
			 * entered at every call and return, was hashed each
			 * time) */
			lut_write(state, offset, state->get_next_block);
			lightrec_mark_block_pages(state, block);
		} else if (ENABLE_THREADED_COMPILER) {
			/*
			 * When compiling a block that covers ours, the threaded
			 * compiler will set the LUT entries of the various
			 * entry points. Therefore we cannot write the LUT here,
			 * as we would risk overwriting the new entry points.
			 * Leave it to the reaper to re-install the LUT entries.
			 */

			struct blockcache *cache = state->block_cache;
			u32 *pending = &cache->reset_pending[offset / 32];

			/* Queue full: the entry stays empty, and the block is
			 * validated through C until a later pass */
			if (!(*pending & BIT(offset % 32))
			    && cache->nb_reset < RESET_MAX
			    && (cache->nb_reset
				|| !lightrec_reaper_add(state->reaper,
							lightrec_reset_lut_offsets,
							cache))) {
				cache->reset_pc[cache->nb_reset++] = block->pc;
				*pending |= BIT(offset % 32);
			}
		} else if (block->function) {
			lut_write(state, offset, block->function);
			lightrec_mark_block_pages(state, block);
		} else {
			lut_write(state, offset, state->get_next_block);
			lightrec_mark_block_pages(state, block);
		}
	}

	return outdated;
}
