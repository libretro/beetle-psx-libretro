/* blockcache_test: a block whose code is as it was keeps its entry in the code
 * LUT, or has it back.
 *
 * deps/lightrec/blockcache.c on its own, with blocks at the start and end of
 * RAM, in the BIOS and at the start and end of patch memory:
 *  - an entry that is empty (a block compiled over this one took it) is
 *    put back by the reaper's next pass, wherever the block is, asked for
 *    once however often the block is run until then, and a second time as
 *    the first;
 *  - a write beside a block in its page leaves the entry, whether the page
 *    is watched or not; one to any of its words, the first and last
 *    included, or a range over it, empties it;
 *  - a block whose code has changed is outdated, and does not have its
 *    entry back;
 *  - random writes to RAM with blocks of every length all over it, over one
 *    another and through each view of RAM: each empties the entries of every
 *    block that overlaps the pages written to, in all of its length, and
 *    those of no other, but where such a block is over them.
 *
 * Built with ENABLE_THREADED_COMPILER=1, which leaves it to the reaper.
 *
 * usage: blockcache_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../deps/lightrec/blockcache.c"

#define OPS  40
#define RAM  0x200000u
#define LUT  (((RAM + BIOS_SIZE) >> 2) + PATCH_LUT_SIZE)

static int failures;
retro_log_printf_t log_cb;
static int asked;
static reap_func_t job;
static void *job_data;

/* What it has from the rest of lightrec */
void *lightrec_calloc(struct lightrec_state *state, enum mem_type type,
		      unsigned int len)
{
	(void)state; (void)type;
	return calloc(1, len);
}
void lightrec_free(struct lightrec_state *state, enum mem_type type,
		   unsigned int len, void *ptr)
{
	(void)state; (void)type; (void)len;
	free(ptr);
}
void lightrec_free_block(struct lightrec_state *state, struct block *block)
{
	(void)state; (void)block;
}
void lightrec_recompiler_remove(struct recompiler *rec, struct block *block)
{
	(void)rec; (void)block;
}
bool lightrec_pc_is_free(const struct lightrec_state *state, u32 pc)
{
	(void)state; (void)pc;
	return false;
}
int lightrec_reaper_add(struct reaper *reaper, reap_func_t f, void *data)
{
	(void)reaper;
	job      = f;
	job_data = data;
	asked++;
	return 0;
}

static void check(int ok, const char *what, u32 pc)
{
	if (ok)
		return;
	printf("FAIL: %s (%08x)\n", what, (unsigned int)pc);
	failures++;
}

static void compiled(void) { }
static void resolver(void) { }

static void reap(struct lightrec_state *state)
{
	reap_func_t f = job;
	job = NULL;
	if (f)
		f(state, job_data);
}

#define MANY 700

static u32 seed = 2463534242u;
static u32 rnd(u32 below)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed % below;
}

static void random_writes(void)
{
	static const u32 view[] = { 0x80000000u, 0xA0000000u, 0, 0x80200000u };
	static struct block many[MANY];
	/* whose each entry is */
	static const struct block *owner[RAM >> 2];
	static u8 over[RAM >> 2];
	struct lightrec_state *state = calloc(1, sizeof(*state)
			+ LUT * sizeof(void *));
	unsigned int i, w, turn, cleared = 0;

	if (!state) {
		failures++;
		return;
	}
	state->ram_size          = RAM;
	state->code_lut_size     = LUT;
	state->code_walk_map     = calloc(1, RAM / 32);
	state->nb_blocks_in_page = calloc(RAM >> CODE_PAGE_SHIFT, 2);
	state->get_next_block    = resolver;
	state->block_cache       = lightrec_blockcache_init(state);

	for (i = 0; i < MANY; i++) {
		u32 ops = 1 + rnd(i % 50 ? 60 : 3000);
		u32 at  = i % 3 ? rnd(RAM / 4) : rnd(0x8000);
		if (at + ops > RAM / 4)
			at = RAM / 4 - ops;
		many[i].pc       = view[rnd(4)] + 4 * at;
		many[i].nb_ops   = ops;
		many[i].function = compiled;
		lightrec_register_block(state->block_cache, &many[i]);
	}

	for (turn = 0; turn < 6000; turn++) {
		u32 start, len, first, last;

		/* some are put in again, with entry points inside of them */
		for (i = 0; i < 40; i++) {
			struct block *block = &many[rnd(MANY)];
			u32 at = lut_offset(state, block->pc);

			lut_write(state, at, compiled);
			owner[at] = block;
			at += rnd(block->nb_ops);
			lut_write(state, at, compiled);
			owner[at] = block;
			lightrec_mark_block_pages(state, block);
		}

		start = turn & 1 ? rnd(RAM) : rnd(0x20000);
		len   = 1 + rnd(turn % 16 ? 64 : turn % 64 ? 0x3000 : 0x28000);
		last  = start + len > RAM ? RAM - 1 : start + len - 1;

		if (!lightrec_range_has_code(state, start >> 2, last >> 2))
			continue;
		cleared++;
		first = start & ~0xFFFu;

		/* (1: under a block that goes, or written to) */
		memset(over, 0, sizeof(over));
		memset(&over[start >> 2], 1, (last >> 2) - (start >> 2) + 1);
		for (i = 0; i < MANY; i++) {
			const u32 at = many[i].pc & (RAM - 1);

			many[i].reap_queued = at <= (last | 0xFFF) &&
				at + 4 * many[i].nb_ops > first;
			if (many[i].reap_queued)
				memset(&over[at >> 2], 1, many[i].nb_ops);
		}

		lightrec_invalidate_blocks_in_range(state->block_cache,
						    start, len);
		for (w = 0; w < RAM / 4; w++) {
			const bool there = lut_read(state, w) != NULL;

			if (owner[w] && there && owner[w]->reap_queued) {
				check(0, "a write leaves an entry", 4 * w);
				return;
			}
			if (owner[w] && !there && !over[w]) {
				check(0, "a write empties an entry of no "
				      "block of its pages", 4 * w);
				return;
			}
			if (!there)
				owner[w] = NULL;
		}
	}
	check(cleared > 1000, "few writes met a block", cleared);
}

int main(void)
{
	static const u32 at[] = {
		0x80000000u, 0x80010100u, 0x80200000u - 4 * OPS,
		0xBFC00400u, 0x80800000u, 0x80889304u,
		0x80A00000u - 4 * OPS
	};
	static u32 code[OPS];
	struct lightrec_state *state = calloc(1, sizeof(*state)
			+ LUT * sizeof(void *));
	struct block blocks[ARRAY_SIZE(at)];
	unsigned int i, pass;

	if (!state)
		return 1;
	state->ram_size          = RAM;
	state->code_lut_size     = LUT;
	state->code_walk_map     = calloc(1, RAM / 32);
	state->code_walk_kept    = calloc(1, RAM / 32);
	state->nb_blocks_in_page = calloc(RAM >> CODE_PAGE_SHIFT, 2);
	state->patch_code_map    = calloc(1, PATCH_MEM_SIZE / 4);
	state->get_next_block    = resolver;
	state->block_cache       = lightrec_blockcache_init(state);
	for (i = 0; i < OPS; i++)
		code[i] = i * 0x01000193u;

	memset(blocks, 0, sizeof(blocks));
	for (i = 0; i < ARRAY_SIZE(at); i++) {
		blocks[i].pc       = at[i];
		blocks[i].code     = code;
		blocks[i].nb_ops   = OPS;
		blocks[i].function = compiled;
		blocks[i].hash     = lightrec_calculate_block_hash(&blocks[i]);
		lightrec_register_block(state->block_cache, &blocks[i]);
	}

#define ENTRY(n) lut_read(state, lut_offset(state, at[n]))
	for (pass = 0; pass < 2; pass++) {
		asked = 0;
		for (i = 0; i < 3 * ARRAY_SIZE(at); i++)
			check(!lightrec_block_is_outdated(state,
						&blocks[i % ARRAY_SIZE(at)]),
			      "a block that is as it was is outdated",
			      at[i % ARRAY_SIZE(at)]);
		check(asked == 1,
		      "the reaper is not asked once", 0);
		reap(state);
		for (i = 0; i < ARRAY_SIZE(at); i++) {
			check(ENTRY(i) == (void *)compiled,
			      "an entry is not put back", at[i]);
			lut_write(state, lut_offset(state, at[i]), NULL);
		}
	}

	for (pass = 0; pass < 2; pass++) {
		static const u32 hits[][2] = {
			{ 0, 4 }, { 4 * OPS - 4, 4 }, { 4 * OPS - 1, 1 },
			{ 0u - 32, 36 }, { 0u - 32, 0x400 }, { 64, 8 }
		};
		const u32 pc = at[1] & (RAM - 1);

		/* as while a free section's stores are followed: the map
		 * the code tests is all ones, and the real one kept */
		if (pass) {
			memcpy(state->code_walk_kept, state->code_walk_map,
			       RAM / 32);
			memset(state->code_walk_map, 0xff, RAM / 32);
			memset(state->watched_pages, 0xff,
			       sizeof(state->watched_pages));
			state->ram_watched = 1;
		}
		for (i = 0; i < ARRAY_SIZE(hits); i++) {
			lut_write(state, lut_offset(state, at[1]), compiled);
			lightrec_mark_block_pages(state, &blocks[1]);
			lightrec_invalidate_blocks_in_range(state->block_cache,
					pc - 0x100, 0x100);
			lightrec_invalidate_blocks_in_range(state->block_cache,
					pc + 4 * OPS, 0x700);
			check(ENTRY(1) == (void *)compiled,
			      "a write beside a block empties its entry",
			      at[1]);
			lightrec_invalidate_blocks_in_range(state->block_cache,
					pc + hits[i][0], hits[i][1]);
			check(!ENTRY(1), "a write to a block leaves its entry",
			      at[1] + hits[i][0]);
		}
	}

	for (i = 0; i < ARRAY_SIZE(at); i++)
		lut_write(state, lut_offset(state, at[i]), NULL);
	for (i = 0; i < ARRAY_SIZE(at); i++)
		lightrec_block_is_outdated(state, &blocks[i]);
	code[7]++;
	reap(state);
	for (i = 0; i < ARRAY_SIZE(at); i++) {
		check(!ENTRY(i), "changed code has its entry back", at[i]);
		check(lightrec_block_is_outdated(state, &blocks[i]),
		      "changed code is not outdated", at[i]);
	}

	random_writes();

	if (failures)
		return 1;
	printf("blockcache: ok\n");
	return 0;
}
