// SPDX-License-Identifier: LGPL-2.1-or-later
/*
 * Copyright (C) 2014-2021 Paul Cercueil <paul@crapouillou.net>
 */

#include "arch.h"
#include "blockcache.h"
#include "debug.h"
#include "disassembler.h"
#include "emitter.h"
#include "interpreter.h"
#include "lightrec-config.h"
#include "lightning-wrapper.h"
#include "lightrec.h"
#include "memmanager.h"
#include "reaper.h"
#include "recompiler.h"
#include "regcache.h"
#include "optimizer.h"
#include "tlsf/tlsf.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#if ENABLE_THREADED_COMPILER
#include <stdatomic.h>
#endif
#include <stdbool.h>
#include <stddef.h>
#ifdef LIGHTREC_TEST_TAGS
#include <stdlib.h>
#endif
#include <string.h>

static struct block * lightrec_precompile_block(struct lightrec_state *state,
						u32 pc);
static bool lightrec_block_is_fully_tagged(const struct block *block);

static void lightrec_mtc2(struct lightrec_state *state, u8 reg, u32 data);
static u32 lightrec_mfc2(struct lightrec_state *state, u8 reg);

static void lightrec_reap_block(struct lightrec_state *state, void *data);

/* True if the written address lies inside a cached block installed in
 * the code LUT. Used in DMA-only invalidation mode to catch the rare
 * stores that actually patch cached code, while still skipping the
 * invalidation work for all other stores. */
bool lightrec_store_hits_code(struct lightrec_state *state, u32 addr)
{
	u32 w = (kunseg(addr) & (state->ram_size - 1)) >> 2;

	if (state->patch_code_map && is_patch_mem(kunseg(addr))) {
		w = (kunseg(addr) - PATCH_MEM_BASE) >> 2;
		return state->patch_code_map[w];
	}

	return *lightrec_walk_word(state, w >> 5) & BIT(w & 0x1f);
}

_Bool lightrec_watch_ram(struct lightrec_state *state,
			 void (*first_store)(u32 addr))
{
	u32 pages = state->ram_size >> CODE_PAGE_SHIFT;

	if (!state->code_walk_kept)
		return 0;

	lightrec_unwatch_ram_all(state);
	memcpy(state->code_walk_kept, state->code_walk_map, state->ram_size / 32);
	memset(state->code_walk_map, 0xff, state->ram_size / 32);
	memset(state->watched_pages, 0xff, pages / 8);
	state->first_store = first_store;
	state->ram_watched = 1;

	return 1;
}

void lightrec_unwatch_ram(struct lightrec_state *state, u32 addr)
{
	u32 page = (kunseg(addr) & (state->ram_size - 1)) >> CODE_PAGE_SHIFT;
	u32 i = page << (CODE_PAGE_SHIFT - 7);

	if (!lightrec_page_watched(state, page))
		return;

	memcpy(&state->code_walk_map[i], &state->code_walk_kept[i],
	       BIT(CODE_PAGE_SHIFT) / 32);
	state->watched_pages[page >> 5] &= ~BIT(page & 0x1f);
}

void lightrec_unwatch_ram_all(struct lightrec_state *state)
{
	u32 page;

	if (!state->ram_watched)
		return;

	for (page = 0; page < state->ram_size >> CODE_PAGE_SHIFT; page++)
		lightrec_unwatch_ram(state, page << CODE_PAGE_SHIFT);
	state->ram_watched = 0;
}

void lightrec_store_watched(struct lightrec_state *state, u32 addr)
{
	u32 kaddr = kunseg(addr);

	if (unlikely(state->ram_watched) && kaddr < RAM_WINDOW_SIZE) {
		kaddr &= state->ram_size - 1;
		if (lightrec_page_watched(state, kaddr >> CODE_PAGE_SHIFT))
			state->first_store(kaddr);
	}
}

static void lightrec_default_sb(struct lightrec_state *state, u32 opcode,
				void *host, u32 addr, u32 data)
{
	lightrec_store_watched(state, addr);
	*(u8 *)host = (u8)data;

	if (lightrec_store_hits_code(state, addr))
		lightrec_invalidate(state, addr, 1);
}

static void lightrec_default_sh(struct lightrec_state *state, u32 opcode,
				void *host, u32 addr, u32 data)
{
	lightrec_store_watched(state, addr);
	*(u16 *)host = HTOLE16((u16)data);

	if (lightrec_store_hits_code(state, addr))
		lightrec_invalidate(state, addr, 2);
}

static void lightrec_default_sw(struct lightrec_state *state, u32 opcode,
				void *host, u32 addr, u32 data)
{
	lightrec_store_watched(state, addr);
	*(u32 *)host = HTOLE32(data);

	if (lightrec_store_hits_code(state, addr))
		lightrec_invalidate(state, addr, 4);
}

static u8 lightrec_default_lb(struct lightrec_state *state,
			      u32 opcode, void *host, u32 addr)
{
	return *(u8 *)host;
}

static u16 lightrec_default_lh(struct lightrec_state *state,
			       u32 opcode, void *host, u32 addr)
{
	return LE16TOH(*(u16 *)host);
}

static u32 lightrec_default_lw(struct lightrec_state *state,
			       u32 opcode, void *host, u32 addr)
{
	return LE32TOH(*(u32 *)host);
}

static u32 lightrec_default_lwu(struct lightrec_state *state,
				u32 opcode, void *host, u32 addr)
{
	u32 val;

	memcpy(&val, host, 4);

	return LE32TOH(val);
}

static const struct lightrec_mem_map_ops lightrec_default_ops = {
	.sb = lightrec_default_sb,
	.sh = lightrec_default_sh,
	.sw = lightrec_default_sw,
	.lb = lightrec_default_lb,
	.lh = lightrec_default_lh,
	.lw = lightrec_default_lw,
	.lwu = lightrec_default_lwu,
};

static void __segfault_cb(struct lightrec_state *state, u32 addr,
			  const struct block *block)
{
	lightrec_set_exit_flags(state, LIGHTREC_EXIT_SEGFAULT);
	pr_err("Segmentation fault in recompiled code: invalid "
	       "load/store at address "PC_FMT"\n", addr);
	if (block)
		pr_err("Was executing block "PC_FMT"\n", block->pc);
}

static void lightrec_swl(struct lightrec_state *state,
			 const struct lightrec_mem_map_ops *ops,
			 u32 opcode, void *host, u32 addr, u32 data)
{
	unsigned int shift = addr & 0x3;
	unsigned int mask = shift < 3 ? GENMASK(31, (shift + 1) * 8) : 0;
	u32 old_data;

	/* Align to 32 bits */
	addr &= ~3;
	host = (void *)((uintptr_t)host & ~3);

	old_data = ops->lw(state, opcode, host, addr);

	if (state->ops.unaligned_access)
		state->ops.unaligned_access(state, opcode, addr | shift, data);
	data = (data >> ((3 - shift) * 8)) | (old_data & mask);

	ops->sw(state, opcode, host, addr, data);
}

static void lightrec_swr(struct lightrec_state *state,
			 const struct lightrec_mem_map_ops *ops,
			 u32 opcode, void *host, u32 addr, u32 data)
{
	unsigned int shift = addr & 0x3;
	unsigned int mask = (1 << (shift * 8)) - 1;
	u32 old_data;

	/* Align to 32 bits */
	addr &= ~3;
	host = (void *)((uintptr_t)host & ~3);

	old_data = ops->lw(state, opcode, host, addr);

	if (state->ops.unaligned_access)
		state->ops.unaligned_access(state, opcode, addr | shift, data);
	data = (data << (shift * 8)) | (old_data & mask);

	ops->sw(state, opcode, host, addr, data);
}

static void lightrec_swc2(struct lightrec_state *state, union code op,
			  const struct lightrec_mem_map_ops *ops,
			  void *host, u32 addr)
{
	u32 data = lightrec_mfc2(state, op.i.rt);

	if (state->ops.cop2_store)
		(*state->ops.cop2_store)(state, op.opcode, addr, data);

	ops->sw(state, op.opcode, host, addr, data);
}

static u32 lightrec_lwl(struct lightrec_state *state,
			const struct lightrec_mem_map_ops *ops,
			u32 opcode, void *host, u32 addr, u32 data)
{
	unsigned int shift = addr & 0x3;
	unsigned int mask = (1 << (24 - shift * 8)) - 1;
	u32 old_data;

	/* Align to 32 bits */
	addr &= ~3;
	host = (void *)((uintptr_t)host & ~3);

	old_data = ops->lw(state, opcode, host, addr);

	data = (data & mask) | (old_data << (24 - shift * 8));
	if (state->ops.unaligned_access)
		state->ops.unaligned_access(state, opcode, addr | shift, data);
	return data;
}

static u32 lightrec_lwr(struct lightrec_state *state,
			const struct lightrec_mem_map_ops *ops,
			u32 opcode, void *host, u32 addr, u32 data)
{
	unsigned int shift = addr & 0x3;
	unsigned int mask = shift ? GENMASK(31, 32 - shift * 8) : 0;
	u32 old_data;

	/* Align to 32 bits */
	addr &= ~3;
	host = (void *)((uintptr_t)host & ~3);

	old_data = ops->lw(state, opcode, host, addr);

	data = (data & mask) | (old_data >> (shift * 8));
	if (state->ops.unaligned_access)
		state->ops.unaligned_access(state, opcode, addr | shift, data);
	return data;
}

static void lightrec_lwc2(struct lightrec_state *state, union code op,
			  const struct lightrec_mem_map_ops *ops,
			  void *host, u32 addr)
{
	u32 data = ops->lw(state, op.opcode, host, addr);

	lightrec_mtc2(state, op.i.rt, data);

	if (state->ops.cop2_load)
		(*state->ops.cop2_load)(state, op.opcode, addr, data);
}

static enum psx_map
lightrec_get_map_idx(struct lightrec_state *state, u32 kaddr)
{
	const struct lightrec_mem_map *map;
	unsigned int i;

	/* Memory accesses through the C path are heavily clustered: a
	 * polling loop hits the same hardware register thousands of times
	 * in a row, and data loops walk a single region. Try the map that
	 * matched last before scanning the table. The hint is read and
	 * written without synchronization; a stale value simply fails the
	 * range check and falls through to the scan. */
	i = state->last_map_idx;
	map = &state->maps[i];
	if (kaddr >= map->pc && kaddr - map->pc < map->length)
		return (enum psx_map) i;

	for (i = 0; i < state->nb_maps; i++) {
		map = &state->maps[i];

		if (kaddr >= map->pc && kaddr < map->pc + map->length) {
			state->last_map_idx = i;
			return (enum psx_map) i;
		}
	}

	return PSX_MAP_UNKNOWN;
}

const struct lightrec_mem_map *
lightrec_get_map(struct lightrec_state *state, void **host, u32 kaddr)
{
	const struct lightrec_mem_map *map;
	enum psx_map idx;
	u32 addr;

	idx = lightrec_get_map_idx(state, kaddr);
	if (idx == PSX_MAP_UNKNOWN)
		return NULL;

	map = &state->maps[idx];
	addr = kaddr - map->pc;

	while (map->mirror_of)
		map = map->mirror_of;

	if (host)
		*host = map->address + addr;

	return map;
}

u32 lightrec_rw(struct lightrec_state *state, union code op, u32 base,
		u32 data, u32 *flags, struct block *block, u16 offset)
{
	const struct lightrec_mem_map *map;
	const struct lightrec_mem_map_ops *ops;
	u32 opcode = op.opcode;
	bool was_tagged = true;
	u32 tag = 0;
	u16 old_flags;
	u32 addr;
	void *host;

	addr = kunseg(base + (s16) op.i.imm);

	map = lightrec_get_map(state, &host, addr);
	if (!map) {
		/* Nothing mapped there: the bus answers as it does for the
		 * hardware registers' callbacks, which take any address (as
		 * the console does: no exception, a load gives what the bus
		 * has). Leaving the dynarec here would drop the registers it
		 * holds in the middle of a block */
		map = &state->maps[PSX_MAP_HW_REGISTERS];
		host = NULL;
		if (!map->ops) {
			__segfault_cb(state, addr, block);
			return 0;
		}
	}

	if (flags)
		was_tagged = LIGHTREC_FLAGS_GET_IO_MODE(*flags);

	if (likely(!map->ops)) {
		if (flags && !LIGHTREC_FLAGS_GET_IO_MODE(*flags)) {
			/* Force parallel port accesses as HW accesses, because
			 * the direct-I/O emitters can't differenciate it. */
			if (unlikely(map == &state->maps[PSX_MAP_PARALLEL_PORT]))
				tag = LIGHTREC_IO_MODE(LIGHTREC_IO_HW);
			/* If the base register is 0x0, be extra suspicious.
			 * Some games (e.g. Sled Storm) actually do segmentation
			 * faults by using uninitialized pointers, which are
			 * later initialized to point to hardware registers. */
			else if (op.i.rs && base == 0x0)
				tag = LIGHTREC_IO_MODE(LIGHTREC_IO_HW);
			/* The emitters of a direct access test at run time that
			 * the address is in memory the host has, and call the
			 * C wrapper for one that is not. */
			else
				tag = LIGHTREC_IO_MODE(LIGHTREC_IO_DIRECT);
		}

		ops = &lightrec_default_ops;
	} else if (flags &&
		   LIGHTREC_FLAGS_GET_IO_MODE(*flags) == LIGHTREC_IO_DIRECT_HW) {
		ops = &lightrec_default_ops;
	} else {
		if (flags && !LIGHTREC_FLAGS_GET_IO_MODE(*flags))
			tag = LIGHTREC_IO_MODE(LIGHTREC_IO_HW);

		ops = map->ops;
	}

	if (tag) {
#if ENABLE_THREADED_COMPILER
		/* A worker may be reading the opcode list: tag the op on a
		 * later run, once the block is out of the queue */
		if (block && lightrec_recompiler_block_queued(state->rec, block))
			was_tagged = true;
		else
#endif
			*flags |= tag;
	}

	if (!was_tagged) {
		old_flags = block_set_flags(block, BLOCK_SHOULD_RECOMPILE);

		if (!(old_flags & BLOCK_SHOULD_RECOMPILE)) {
			pr_debug("Opcode of block at "PC_FMT" has been tagged"
				 " - flag for recompilation\n", block->pc);

			if (pc_has_lut(state, block->pc))
				lut_write(state, lut_offset(state, block->pc), NULL);
		}
	}

	switch (op.i.op) {
	case OP_SB:
		ops->sb(state, opcode, host, addr, data);
		return 0;
	case OP_SH:
		ops->sh(state, opcode, host, addr, data);
		return 0;
	case OP_SWL:
		lightrec_swl(state, ops, opcode, host, addr, data);
		return 0;
	case OP_SWR:
		lightrec_swr(state, ops, opcode, host, addr, data);
		return 0;
	case OP_SW:
		ops->sw(state, opcode, host, addr, data);
		return 0;
	case OP_SWC2:
		lightrec_swc2(state, op, ops, host, addr);
		return 0;
	case OP_LB:
		return (s32) (s8) ops->lb(state, opcode, host, addr);
	case OP_LBU:
		return ops->lb(state, opcode, host, addr);
	case OP_LH:
		return (s32) (s16) ops->lh(state, opcode, host, addr);
	case OP_LHU:
		return ops->lh(state, opcode, host, addr);
	case OP_LWC2:
		lightrec_lwc2(state, op, ops, host, addr);
		return 0;
	case OP_LWL:
		return lightrec_lwl(state, ops, opcode, host, addr, data);
	case OP_LWR:
		return lightrec_lwr(state, ops, opcode, host, addr, data);
	case OP_META_LWU:
		return ops->lwu(state, opcode, host, addr);
	case OP_LW:
	default:
		return ops->lw(state, opcode, host, addr);
	}
}

static void lightrec_rw_helper(struct lightrec_state *state,
			       union code op, u32 *flags,
			       struct block *block, u16 offset)
{
	bool temporary = OPT_HANDLE_LOAD_DELAYS &&
		state->load_target != LIGHTREC_LOAD_GPR;
	u32 ret;

	if (temporary && state->ops.load_delay)
		state->ops.load_delay(state, op.i.rt, 0, LIGHTREC_LOAD_SAVE);
	ret = lightrec_rw(state, op, state->regs.gpr[op.i.rs],
			  state->regs.gpr[op.i.rt], flags, block, offset);

	switch (op.i.op) {
	case OP_LB: case OP_LBU: case OP_LH: case OP_LHU:
	case OP_LWL: case OP_LWR: case OP_LW: case OP_META_LWU:
		if (temporary) {
			if (state->load_target == LIGHTREC_LOAD_TEMP)
				state->temp_reg = ret;
			if (state->ops.load_delay)
				state->ops.load_delay(state, op.i.rt, ret,
					state->load_target == LIGHTREC_LOAD_TEMP ?
					LIGHTREC_LOAD_DEFER : LIGHTREC_LOAD_DISCARD);
			state->load_target = LIGHTREC_LOAD_GPR;
		} else if (op.i.rt) {
			state->regs.gpr[op.i.rt] = ret;
		}
		break;
	default:
		break;
	}
}

/* Handle a LIGHTREC_EXIT_CODE_INV exit: a compiled store opcode is about
 * to write into a page that contains cached code. Re-validate the cached
 * blocks overlapping the written address, then execution resumes at the
 * store opcode, whose page check will now pass. */
static void lightrec_handle_code_inv(struct lightrec_state *state)
{
	union code c = { .opcode = state->code_inv_op };
	u32 addr = state->regs.gpr[c.i.rs] + (s16)c.i.imm;

	/* The emitted store checks one aligned guest word. */
	lightrec_invalidate(state, addr & ~3u, 4);
}

static void lightrec_store_watched_cb(struct lightrec_state *state, u32 arg)
{
	union code c = { .opcode = arg };

	lightrec_store_watched(state, state->regs.gpr[c.i.rs] + (s16)c.i.imm);
}

static void lightrec_rw_cb(struct lightrec_state *state, u32 arg)
{
	lightrec_rw_helper(state, (union code) arg, NULL, NULL, 0);
}

/* The callbacks of the hardware registers' map, for an access that has been
 * found to go there before: nothing is looked up. */
static inline const struct lightrec_mem_map_ops *
lightrec_hw_ops(struct lightrec_state *state, union code op, u32 *addr,
		void **host)
{
	const struct lightrec_mem_map *map =
		&state->maps[PSX_MAP_HW_REGISTERS];

	if (OPT_HANDLE_LOAD_DELAYS && state->load_target != LIGHTREC_LOAD_GPR)
		return NULL;

	*addr = kunseg(state->regs.gpr[op.i.rs] + (s16) op.i.imm);
	if (unlikely(*addr - map->pc >= map->length))
		return NULL;

	*host = map->address + (*addr - map->pc);

	return map->ops;
}

/* The callbacks of the map an access goes to, where RAM has some too (PGXP):
 * RAM first, then the scratchpad and the hardware registers. */
static inline const struct lightrec_mem_map_ops *
lightrec_mem_ops(struct lightrec_state *state, union code op, u32 *addr,
		 void **host)
{
	const struct lightrec_mem_map *map = &state->maps[PSX_MAP_KERNEL_USER_RAM];

	if (OPT_HANDLE_LOAD_DELAYS && state->load_target != LIGHTREC_LOAD_GPR)
		return NULL;

	*addr = kunseg(state->regs.gpr[op.i.rs] + (s16) op.i.imm);
	if (unlikely(*addr >= map->length)) {
		map = &state->maps[PSX_MAP_SCRATCH_PAD];
		if (*addr - map->pc >= map->length) {
			map = &state->maps[PSX_MAP_HW_REGISTERS];
			if (*addr - map->pc >= map->length) {
				if (state->nb_maps <= PSX_MAP_PATCH)
					return NULL;
				map = &state->maps[PSX_MAP_PATCH];
				if (*addr - map->pc >= map->length)
					return NULL;
			}
		}
	}

	*host = map->address + (*addr - map->pc);

	return map->ops;
}

#define LIGHTREC_LOAD_CB(map, name, func, cast) \
static void lightrec_##map##_##name##_cb(struct lightrec_state *state, u32 arg) \
{ \
	union code op = { .opcode = arg }; \
	const struct lightrec_mem_map_ops *ops; \
	void *host; \
	u32 addr, value; \
\
	ops = lightrec_##map##_ops(state, op, &addr, &host); \
	if (unlikely(!ops)) { \
		lightrec_rw_cb(state, arg); \
		return; \
	} \
\
	value = cast ops->func(state, arg, host, addr); \
	if (op.i.rt) \
		state->regs.gpr[op.i.rt] = value; \
}

#define LIGHTREC_STORE_CB(map, name) \
static void lightrec_##map##_##name##_cb(struct lightrec_state *state, u32 arg) \
{ \
	union code op = { .opcode = arg }; \
	const struct lightrec_mem_map_ops *ops; \
	void *host; \
	u32 addr; \
\
	ops = lightrec_##map##_ops(state, op, &addr, &host); \
	if (likely(ops)) \
		ops->name(state, arg, host, addr, state->regs.gpr[op.i.rt]); \
	else \
		lightrec_rw_cb(state, arg); \
}

#define LIGHTREC_CP2_CB(name) \
static void lightrec_mem_##name##_cb(struct lightrec_state *state, u32 arg) \
{ \
	union code op = { .opcode = arg }; \
	const struct lightrec_mem_map_ops *ops; \
	void *host; \
	u32 addr; \
\
	ops = lightrec_mem_ops(state, op, &addr, &host); \
	if (likely(ops)) \
		lightrec_##name(state, op, ops, host, addr); \
	else \
		lightrec_rw_cb(state, arg); \
}

/* LWL and LWR: what the register has stays in part */
#define LIGHTREC_UNALIGNED_LOAD_CB(name) \
static void lightrec_mem_##name##_cb(struct lightrec_state *state, u32 arg) \
{ \
	union code op = { .opcode = arg }; \
	const struct lightrec_mem_map_ops *ops; \
	void *host; \
	u32 addr, value; \
\
	ops = lightrec_mem_ops(state, op, &addr, &host); \
	if (unlikely(!ops)) { \
		lightrec_rw_cb(state, arg); \
		return; \
	} \
\
	value = lightrec_##name(state, ops, arg, host, addr, \
				state->regs.gpr[op.i.rt]); \
	if (op.i.rt) \
		state->regs.gpr[op.i.rt] = value; \
}

#define LIGHTREC_UNALIGNED_STORE_CB(name) \
static void lightrec_mem_##name##_cb(struct lightrec_state *state, u32 arg) \
{ \
	union code op = { .opcode = arg }; \
	const struct lightrec_mem_map_ops *ops; \
	void *host; \
	u32 addr; \
\
	ops = lightrec_mem_ops(state, op, &addr, &host); \
	if (likely(ops)) \
		lightrec_##name(state, ops, arg, host, addr, \
				state->regs.gpr[op.i.rt]); \
	else \
		lightrec_rw_cb(state, arg); \
}

LIGHTREC_LOAD_CB(hw, lb,  lb, (u32) (s32) (s8))
LIGHTREC_LOAD_CB(hw, lbu, lb, (u32))
LIGHTREC_LOAD_CB(hw, lh,  lh, (u32) (s32) (s16))
LIGHTREC_LOAD_CB(hw, lhu, lh, (u32))
LIGHTREC_LOAD_CB(hw, lw,  lw, (u32))
LIGHTREC_STORE_CB(hw, sb)
LIGHTREC_STORE_CB(hw, sh)
LIGHTREC_STORE_CB(hw, sw)

LIGHTREC_LOAD_CB(mem, lb,  lb, (u32) (s32) (s8))
LIGHTREC_LOAD_CB(mem, lbu, lb, (u32))
LIGHTREC_LOAD_CB(mem, lh,  lh, (u32) (s32) (s16))
LIGHTREC_LOAD_CB(mem, lhu, lh, (u32))
LIGHTREC_LOAD_CB(mem, lw,  lw, (u32))
LIGHTREC_STORE_CB(mem, sb)
LIGHTREC_STORE_CB(mem, sh)
LIGHTREC_STORE_CB(mem, sw)
LIGHTREC_CP2_CB(lwc2)
LIGHTREC_CP2_CB(swc2)
LIGHTREC_UNALIGNED_LOAD_CB(lwl)
LIGHTREC_UNALIGNED_LOAD_CB(lwr)
LIGHTREC_UNALIGNED_STORE_CB(swl)
LIGHTREC_UNALIGNED_STORE_CB(swr)

/* What the loads of a loop that only waits find, and until when: see
 * wait_load. */
struct lightrec_wait {
	u32 value[LIGHTREC_WAIT_LOADS];
	u32 until;
	u32 turn;	/* cycles */
	u32 late;	/* and those before the last load from a device */
	_Bool known;	/* value */
};

static _Bool lightrec_wait_look(struct lightrec_state *state, u32 loop,
				struct lightrec_wait *wait)
{
	u32 before = 0;
	unsigned int i;
	s32 extra;

	wait->until = state->target_cycle;
	wait->turn = LIGHTREC_WAIT_CYCLES(loop);
	wait->late = 0;
	wait->known = 1;

	for (i = 0; i < LIGHTREC_WAIT_NB(loop); i++) {
		extra = state->ops.wait_load(state, kunseg(state->wait_addr[i]),
					     &wait->until, &wait->value[i]);
		if (extra < 0)
			return 0;
		if (extra & LIGHTREC_WAIT_NO_VALUE) {
			extra &= ~LIGHTREC_WAIT_NO_VALUE;
			wait->known = 0;
		}
		if (extra) {
			before += (u32)extra;
			wait->late = before - 1;
		}
	}

	wait->turn += before;

	return 1;
}

/* The cycle count after the turns from "cycle" on that find what the one
 * before them did: those whose last load is before that can change, as a load
 * from memory always is, for which the code has to stop first. A load whose
 * value is not known may see its device move on in the last of them, which is
 * left to be run. */
static u32 lightrec_wait_pass(const struct lightrec_wait *wait, u32 cycle)
{
	s32 left = (s32)(wait->until - cycle);

	if (!wait->known)
		return left > 0 ? cycle + (u32)(left - 1) / wait->turn * wait->turn
				: cycle;

	left -= (s32)wait->late;

	return left > 0 ? cycle + ((u32)(left - 1) / wait->turn + 1) * wait->turn
			: cycle;
}

/* The end of a turn of a loop that only waits (rec_wait_loop()), which goes
 * on to the next one. That was a whole turn if it took what one takes since
 * the end of the one before, or since compiled code was entered where the loop
 * starts, and nothing else was run: one takes longer to leave the loop and be
 * back. Then the next turns are the same until something its loads see can
 * change, or the code is to stop, and are passed. */
static void lightrec_wait_loop_cb(struct lightrec_state *state, u32 loop)
{
	u32 cycle = state->current_cycle;
	struct lightrec_wait wait;
	_Bool whole;

	if (!lightrec_wait_look(state, loop, &wait)) {
		state->wait_loop = 0;
		return;
	}

	whole = cycle - state->wait_cycle == wait.turn
		&& (state->wait_loop
		    ? state->wait_loop == loop
		      && state->wait_target == state->target_cycle
		    : state->wait_pc == state->wait_target_pc);

	/* With more than one from a device, a later load may have had one
	 * move on that the first had looked at */
	if (wait.late && (!state->wait_loop
	    || (s32)(state->wait_until - (cycle - wait.turn + wait.late)) <= 0))
		whole = 0;

	if (whole)
		cycle = lightrec_wait_pass(&wait, cycle);

	state->current_cycle = cycle;
	state->wait_loop = loop;
	state->wait_target = state->target_cycle;
	state->wait_cycle = cycle;
	state->wait_until = wait.until;
	state->wait_known = whole && wait.known;
	memcpy(state->wait_value, wait.value, sizeof(wait.value));
}

/* Compiled code was left at the end of a turn of such a loop, and is to go on
 * with it at that cycle count: what ran in between may have changed nothing
 * that it sees. Then its next turns are passed without it. */
static _Bool lightrec_wait_on(struct lightrec_state *state, u32 pc)
{
	struct lightrec_wait wait;
	unsigned int i;

	if (!state->wait_loop || !state->wait_known
	    || state->wait_target_pc != pc
	    || state->wait_cycle != state->current_cycle
	    || state->current_cycle >= state->target_cycle)
		return 0;

	if (!lightrec_wait_look(state, state->wait_loop, &wait) || !wait.known)
		return 0;

	for (i = 0; i < LIGHTREC_WAIT_NB(state->wait_loop); i++)
		if (wait.value[i] != state->wait_value[i])
			return 0;

	state->wait_cycle = lightrec_wait_pass(&wait, state->current_cycle);
	state->wait_target = state->target_cycle;
	state->wait_until = wait.until;
	state->current_cycle = state->wait_cycle;

	return state->current_cycle >= state->target_cycle;
}

static void lightrec_rw_generic_cb(struct lightrec_state *state, u32 arg)
{
	struct block *block;
	struct opcode *op;
	u16 offset = (u16)arg;

	block = lightrec_find_block_from_lut(state->block_cache,
					     arg >> 16, state->curr_pc);
	if (unlikely(!block)) {
		pr_err("rw_generic: No block found in LUT for "PC_FMT" offset 0x%"PRIx16"\n",
			 state->curr_pc, offset);
		lightrec_set_exit_flags(state, LIGHTREC_EXIT_SEGFAULT);
		return;
	}

	op = &block->opcode_list[offset];
#ifdef LIGHTREC_TEST_TAGS
	/* Regression lane: a block whose code the LUT has was compiled with
	 * all of its tags, so that this is never for an opcode with one. */
	if (LIGHTREC_FLAGS_GET_IO_MODE(op->flags) &&
	    lut_read(state, lut_offset(state, block->pc)) == block->function &&
	    !lightrec_recompiler_block_queued(state->rec, block)) {
		pr_err("Block at "PC_FMT" is not compiled with its tags\n",
		       block->pc);
		abort();
	}
	/* And it is made with them in the end, where nothing jumps to the
	 * start of the block: it ran in this many runs since. */
	if (LIGHTREC_FLAGS_GET_IO_MODE(op->flags)) {
		static u32 pc, run;
		static unsigned int runs;

		if (pc != block->pc) {
			pc = block->pc;
			runs = 0;
		} else if (run != state->run_target && ++runs == 1000) {
			pr_err("Block at "PC_FMT" stays without its tags\n",
			       block->pc);
			abort();
		}
		run = state->run_target;
	}
#endif
	if (LIGHTREC_FLAGS_GET_IO_MODE(op->flags)) {
		state->stale_pc = block->pc;
		state->stale = true;
	}
	lightrec_rw_helper(state, op->c, &op->flags, block, offset);
}

static void lightrec_sxy_move_cb(struct lightrec_state *state, u32 arg)
{
	union code c = { .opcode = arg };
	u32 addr = state->regs.gpr[c.i.rs] + (s16)c.i.imm;

	state->ops.sxy_move(c.i.op, c.i.rt, addr, state->regs.gpr[c.i.rt]);
}

/* SWC2 of, LWC2 to a screen position while cop2_store, cop2_load are
 * told its address (rec_cp2_sxy). A game keeps its polygons and what it
 * makes them of in main RAM, on the scratch pad or, a patched game, in
 * patch memory, and there the access is made here; anywhere else, as any
 * other by lightrec_rw */
static void lightrec_cp2_sxy_cb(struct lightrec_state *state, u32 arg)
{
	static const u8 direct[] = {
		PSX_MAP_KERNEL_USER_RAM, PSX_MAP_SCRATCH_PAD, PSX_MAP_PATCH,
	};
	union code c = { .opcode = arg };
	u32 addr = kunseg(state->regs.gpr[c.i.rs] + (s16) c.i.imm);
	const struct lightrec_mem_map *map;
	u32 data, *host = NULL;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(direct) && !(addr & 3); i++) {
		map = &state->maps[direct[i]];

		if (direct[i] < state->nb_maps && !map->ops &&
		    addr - map->pc < map->length) {
			host = (u32 *)((u8 *) map->address + (addr - map->pc));
			break;
		}
	}

	if (unlikely(!host)) {
		lightrec_rw_helper(state, c, NULL, NULL, 0);
		return;
	}

	if (c.i.op == OP_SWC2) {
		data = lightrec_mfc2(state, c.i.rt);

		if (state->ops.cop2_store)
			(*state->ops.cop2_store)(state, c.opcode, addr, data);

		lightrec_default_sw(state, c.opcode, host, addr, data);
	} else {
		data = LE32TOH(*host);

		lightrec_mtc2(state, c.i.rt, data);

		if (state->ops.cop2_load)
			(*state->ops.cop2_load)(state, c.opcode, addr, data);
	}
}

static u32 clamp_s32(s32 val, s32 min, s32 max)
{
	return val < min ? min : val > max ? max : val;
}

static u16 load_u16(u32 *ptr)
{
	return ((struct u16x2 *) ptr)->l;
}

static void store_u16(u32 *ptr, u16 value)
{
	((struct u16x2 *) ptr)->l = value;
}

static u32 lightrec_mfc2(struct lightrec_state *state, u8 reg)
{
	s16 gteir1, gteir2, gteir3;

	switch (reg) {
	case 1:
	case 3:
	case 5:
	case 8:
	case 9:
	case 10:
	case 11:
		return (s32)(s16) load_u16(&state->regs.cp2d[reg]);
	case 7:
	case 16:
	case 17:
	case 18:
	case 19:
		return load_u16(&state->regs.cp2d[reg]);
	case 28:
	case 29:
		gteir1 = (s16) load_u16(&state->regs.cp2d[9]);
		gteir2 = (s16) load_u16(&state->regs.cp2d[10]);
		gteir3 = (s16) load_u16(&state->regs.cp2d[11]);

		return clamp_s32(gteir1 >> 7, 0, 0x1f) << 0 |
			clamp_s32(gteir2 >> 7, 0, 0x1f) << 5 |
			clamp_s32(gteir3 >> 7, 0, 0x1f) << 10;
	case 15:
		reg = 14;
		fallthrough;
	default:
		return state->regs.cp2d[reg];
	}
}

u32 lightrec_mfc(struct lightrec_state *state, union code op)
{
	u32 val;

	if (op.i.op == OP_CP0)
		return state->regs.cp0[op.r.rd];

	if (op.i.op == OP_SWC2) {
		val = lightrec_mfc2(state, op.i.rt);
	} else if (op.r.rs == OP_CP2_BASIC_MFC2)
		val = lightrec_mfc2(state, op.r.rd);
	else {
		val = state->regs.cp2c[op.r.rd];

		switch (op.r.rd) {
		case 4:
		case 12:
		case 20:
		case 26:
		case 27:
		case 29:
		case 30:
			val = (u32)(s16)val;
			fallthrough;
		default:
			break;
		}
	}

	if (state->ops.cop2_notify)
		(*state->ops.cop2_notify)(state, op.opcode, val);

	return val;
}

static void lightrec_mfc_cb(struct lightrec_state *state, union code op)
{
	bool temporary = op.i.op != OP_SWC2 && OPT_HANDLE_LOAD_DELAYS &&
		state->load_target != LIGHTREC_LOAD_GPR;
	u32 rt;

	if (temporary && state->ops.load_delay)
		state->ops.load_delay(state, op.r.rt, 0, LIGHTREC_LOAD_SAVE);
	rt = lightrec_mfc(state, op);
	if (temporary) {
		if (state->ops.load_delay)
			state->ops.load_delay(state, op.r.rt, rt,
				state->load_target == LIGHTREC_LOAD_TEMP ?
				LIGHTREC_LOAD_DEFER : LIGHTREC_LOAD_DISCARD);
		if (state->load_target == LIGHTREC_LOAD_TEMP)
			state->temp_reg = rt;
		state->load_target = LIGHTREC_LOAD_GPR;
	} else if (op.i.op == OP_SWC2) {
		state->temp_reg = rt;
	} else if (op.r.rt) {
		state->regs.gpr[op.r.rt] = rt;
	}
}

static void lightrec_mtc0(struct lightrec_state *state, u8 reg, u32 data)
{
	u32 status, oldstatus, cause;

	switch (reg) {
	case 1:
	case 4:
	case 8:
	case 14:
	case 15:
		/* Those registers are read-only */
		return;
	default:
		break;
	}

	if (reg == 12) {
		status = state->regs.cp0[12];
		oldstatus = status;

		if (status & ~data & BIT(16)) {
			state->ops.enable_ram(state, true);
			lightrec_invalidate_all(state);
		} else if (~status & data & BIT(16)) {
			state->ops.enable_ram(state, false);
		}
	}

	if (reg == 13) {
		state->regs.cp0[13] &= ~0x300;
		state->regs.cp0[13] |= data & 0x300;
	} else {
		state->regs.cp0[reg] = data;
	}

	if (reg == 12 || reg == 13) {
		cause = state->regs.cp0[13];
		status = state->regs.cp0[12];

		/* Handle software interrupts */
		if ((!!(status & cause & 0x300)) & status)
			lightrec_set_exit_flags(state, LIGHTREC_EXIT_CHECK_INTERRUPT);

		/* Handle hardware interrupts */
		if (reg == 12 && !(~status & 0x401) && (~oldstatus & 0x401))
			lightrec_set_exit_flags(state, LIGHTREC_EXIT_CHECK_INTERRUPT);
	}
}

static u32 count_leading_bits(s32 data)
{
#ifdef __has_builtin
#if __has_builtin(__builtin_clrsb)
	return 1 + __builtin_clrsb(data);
#endif
#endif
	data ^= data >> 31;
	return data ? clz32(data) : 32;
}

static void lightrec_mtc2(struct lightrec_state *state, u8 reg, u32 data)
{
	switch (reg) {
	case 15:
		state->regs.cp2d[12] = state->regs.cp2d[13];
		state->regs.cp2d[13] = state->regs.cp2d[14];
		state->regs.cp2d[14] = data;
		break;
	case 28:
		state->regs.cp2d[9] = (data << 7) & 0xf80;
		state->regs.cp2d[10] = (data << 2) & 0xf80;
		state->regs.cp2d[11] = (data >> 3) & 0xf80;
		break;
	case 31:
		return;
	case 30:
		state->regs.cp2d[31] = count_leading_bits((s32) data);
		fallthrough;
	default:
		state->regs.cp2d[reg] = data;
		break;
	}
}

static void lightrec_ctc2(struct lightrec_state *state, u8 reg, u32 data)
{
	switch (reg) {
	case 4:
	case 12:
	case 20:
	case 26:
	case 27:
	case 29:
	case 30:
		store_u16(&state->regs.cp2c[reg], data);
		break;
	case 31:
		data = (data & 0x7ffff000) | !!(data & 0x7f87e000) << 31;
		fallthrough;
	default:
		state->regs.cp2c[reg] = data;
		break;
	}
}

void lightrec_mtc(struct lightrec_state *state, union code op, u8 reg, u32 data)
{
	if (op.i.op == OP_CP0) {
		lightrec_mtc0(state, reg, data);
	} else {
		if (op.i.op == OP_LWC2 || op.r.rs != OP_CP2_BASIC_CTC2)
			lightrec_mtc2(state, reg, data);
		else
			lightrec_ctc2(state, reg, data);

		if (state->ops.cop2_notify)
			(*state->ops.cop2_notify)(state, op.opcode, data);
	}
}

static void lightrec_mtc_cb(struct lightrec_state *state, u32 arg)
{
	union code op = (union code) arg;
	u32 data;
	u8 reg;

	if (op.i.op == OP_LWC2) {
		data = state->temp_reg;
		reg = op.i.rt;
	} else {
		data = state->regs.gpr[op.r.rt];
		reg = op.r.rd;
	}

	lightrec_mtc(state, op, reg, data);
}

static void lightrec_pgxp_mfc2_cb(struct lightrec_state *state, union code op)
{
	u32 data = lightrec_mfc2(state, op.r.rd);

	state->ops.pgxp_mfc2(op.opcode, data, data);
	if (op.r.rt)
		state->regs.gpr[op.r.rt] = data;
}

static void lightrec_pgxp_mtc2_cb(struct lightrec_state *state, union code op)
{
	u32 data = state->regs.gpr[op.r.rt];

	lightrec_mtc2(state, op.r.rd, data);
	state->ops.pgxp_mtc2(op.opcode, data, data);
}

void lightrec_rfe(struct lightrec_state *state)
{
	u32 status;

	/* Read CP0 Status register (r12) */
	status = state->regs.cp0[12];

	/* Switch the bits */
	status = ((status & 0x3c) >> 2) | (status & ~0xf);

	/* Write it back */
	lightrec_mtc0(state, 12, status);
}

void lightrec_cp(struct lightrec_state *state, union code op)
{
	if (op.i.op == OP_CP0) {
		pr_err("Invalid CP opcode to coprocessor #0\n");
		return;
	}

	(*state->ops.cop2_op)(state, op.opcode);
}

static void lightrec_cp_cb(struct lightrec_state *state, u32 arg)
{
	lightrec_cp(state, (union code) arg);
}

/* Specialised wrapper for GTE (COP2) compute opcodes.  rec_CP2 only emits a
 * call to this for opcodes it has already identified at compile time as
 * non-OP_CP2_BASIC coprocessor-2 functions, so the OP_CP0 test that
 * lightrec_cp() performs is provably false here and is skipped.  cop2_op()
 * itself still runs unchanged (including its own validity test and the
 * gte_ts_done latency bookkeeping), so results and timing are identical to
 * the generic C_WRAPPER_CP path. */
static void lightrec_cp2_gte_cb(struct lightrec_state *state, u32 arg)
{
	(*state->ops.cop2_op)(state, ((union code) arg).opcode);
}

/* PGXP CPU-mode tracking of non-memory ops.  The recompiler (or the
 * interpreter) has synced the instruction's source registers to
 * state->regs.gpr[] and calls this *before* the native op runs (see
 * lightrec-private.h), so the result values that the PGXP dispatcher stores
 * as each shadow's `.value` are computed here from the pre-op register
 * file.  The arithmetic mirrors the interpreter, including the MIPS I
 * divide-by-zero and INT_MIN / -1 results.  HI/LO live at gpr[32]/gpr[33]. */
static void lightrec_pgxp_cpu_emit(struct lightrec_state *state,
				   union code mips, u32 rd, u32 rs, u32 rt,
				   u32 hi, u32 lo, u32 addr)
{
	(*state->ops.pgxp_cpu)(state, mips.opcode, rd, rs, rt, hi, lo, addr);
}

static void lightrec_pgxp_cpu_mult(struct lightrec_state *state,
				   union code mips, u32 rs, u32 rt,
				   bool is_signed)
{
	u64 res;

	if (is_signed)
		res = (u64)((s64)(s32)rs * (s64)(s32)rt);
	else
		res = (u64)rs * (u64)rt;

	lightrec_pgxp_cpu_emit(state, mips, 0, rs, rt,
			       (u32)(res >> 32), (u32)res, 0);
}

static void lightrec_pgxp_cpu_div(struct lightrec_state *state,
				  union code mips, u32 rs, u32 rt,
				  bool is_signed)
{
	u32 lo, hi;

	if (is_signed) {
		if (rt == 0) {
			lo = ((s32)rs < 0) ? 1 : 0xffffffff;
			hi = rs;
		} else if (rs == 0x80000000 && rt == 0xffffffff) {
			lo = 0x80000000;
			hi = 0;
		} else {
			lo = (u32)((s32)rs / (s32)rt);
			hi = (u32)((s32)rs % (s32)rt);
		}
	} else {
		if (rt == 0) {
			lo = 0xffffffff;
			hi = rs;
		} else {
			lo = rs / rt;
			hi = rs % rt;
		}
	}

	lightrec_pgxp_cpu_emit(state, mips, 0, rs, rt, hi, lo, 0);
}

void lightrec_pgxp_cpu_track(struct lightrec_state *state, union code c)
{
	u32 *gpr = state->regs.gpr;
	u32 hi = gpr[REG_HI], lo = gpr[REG_LO];
	u32 rs, rt, rd;
	u64 res64;
	union code mips;
	unsigned int shift;

	if (!state->ops.pgxp_cpu)
		return;

	switch (c.i.op) {
	case OP_META:
		/* Meta opcodes are re-expressed as the MIPS forms they
		 * replaced so the PGXP dispatcher can route them; the
		 * register fields come from the meta encoding. */
		rs = gpr[c.m.rs];
		mips.opcode = 0;
		mips.r.rd = c.m.rd;

		switch (c.m.op) {
		case OP_META_MOV:
			/* addu rd, rs, $zero: exact copy of the shadow. */
			mips.r.op = OP_SPECIAL_ADDU;
			mips.r.rs = c.m.rs;
			lightrec_pgxp_cpu_emit(state, mips, rs, rs, 0, hi, lo, 0);
			return;
		case OP_META_COM:
			/* nor rd, rs, $zero */
			mips.r.op = OP_SPECIAL_NOR;
			mips.r.rs = c.m.rs;
			lightrec_pgxp_cpu_emit(state, mips, ~rs, rs, 0, hi, lo, 0);
			return;
		case OP_META_EXTC:
		case OP_META_EXTS:
			/* sll rd, rs, n ; sra rd, rd, n */
			shift = c.m.op == OP_META_EXTC ? 24 : 16;
			mips.r.op = OP_SPECIAL_SLL;
			mips.r.rt = c.m.rs;
			mips.r.imm = shift;
			lightrec_pgxp_cpu_emit(state, mips, rs << shift, 0, rs,
					       hi, lo, 0);
			mips.r.op = OP_SPECIAL_SRA;
			mips.r.rt = c.m.rd;
			lightrec_pgxp_cpu_emit(state, mips,
					       (u32)((s32)(rs << shift) >> shift),
					       0, rs << shift, hi, lo, 0);
			return;
		default:
			return;
		}
	case OP_META_MULT2:
	case OP_META_MULTU2:
		/* mult(u) rs, rt with rt holding a power of two.  The
		 * optimizer swapped the operands so rs is the variable; rt's
		 * producer may have been removed, so pass the constant rather
		 * than the (possibly stale) register file value. */
		mips.opcode = 0;
		mips.r.op = c.i.op == OP_META_MULT2 ?
			OP_SPECIAL_MULT : OP_SPECIAL_MULTU;
		mips.r.rs = c.r.rs;
		mips.r.rt = c.r.rt;
		rs = gpr[c.r.rs];
		shift = c.r.op;
		if (c.i.op == OP_META_MULT2)
			res64 = (u64)(s64)(s32)rs << shift;
		else
			res64 = (u64)rs << shift;
		lightrec_pgxp_cpu_emit(state, mips, 0, rs,
				       shift < 32 ? 1u << shift : 0,
				       (u32)(res64 >> 32), (u32)res64, 0);
		return;
	case OP_SPECIAL:
		rs = gpr[c.r.rs];
		rt = gpr[c.r.rt];

		switch (c.r.op) {
		case OP_SPECIAL_SLL:  rd = rt << c.r.imm; break;
		case OP_SPECIAL_SRL:  rd = rt >> c.r.imm; break;
		case OP_SPECIAL_SRA:  rd = (u32)((s32)rt >> c.r.imm); break;
		case OP_SPECIAL_SLLV: rd = rt << (rs & 0x1f); break;
		case OP_SPECIAL_SRLV: rd = rt >> (rs & 0x1f); break;
		case OP_SPECIAL_SRAV: rd = (u32)((s32)rt >> (rs & 0x1f)); break;
		case OP_SPECIAL_MFHI: rd = hi; break;
		case OP_SPECIAL_MFLO: rd = lo; break;
		case OP_SPECIAL_MTHI: rd = 0; hi = rs; break;
		case OP_SPECIAL_MTLO: rd = 0; lo = rs; break;
		case OP_SPECIAL_MULT:
		case OP_SPECIAL_MULTU:
			lightrec_pgxp_cpu_mult(state, c, rs, rt,
					       c.r.op == OP_SPECIAL_MULT);
			return;
		case OP_SPECIAL_DIV:
		case OP_SPECIAL_DIVU:
			lightrec_pgxp_cpu_div(state, c, rs, rt,
					      c.r.op == OP_SPECIAL_DIV);
			return;
		case OP_SPECIAL_ADD:
		case OP_SPECIAL_ADDU: rd = rs + rt; break;
		case OP_SPECIAL_SUB:
		case OP_SPECIAL_SUBU: rd = rs - rt; break;
		case OP_SPECIAL_AND:  rd = rs & rt; break;
		case OP_SPECIAL_OR:   rd = rs | rt; break;
		case OP_SPECIAL_XOR:  rd = rs ^ rt; break;
		case OP_SPECIAL_NOR:  rd = ~(rs | rt); break;
		case OP_SPECIAL_SLT:  rd = (s32)rs < (s32)rt; break;
		case OP_SPECIAL_SLTU: rd = rs < rt; break;
		default:
			return;
		}

		lightrec_pgxp_cpu_emit(state, c, rd, rs, rt, hi, lo, 0);
		return;
	case OP_ADDI:
	case OP_ADDIU:
	case OP_SLTI:
	case OP_SLTIU:
	case OP_ANDI:
	case OP_ORI:
	case OP_XORI:
	case OP_LUI:
		/* Immediate forms write rt; the dispatcher reads the result
		 * from the rd slot. */
		rs = gpr[c.i.rs];

		switch (c.i.op) {
		case OP_ADDI:
		case OP_ADDIU: rd = rs + (u32)(s32)(s16)c.i.imm; break;
		case OP_SLTI:  rd = (s32)rs < (s32)(s16)c.i.imm; break;
		case OP_SLTIU: rd = rs < (u32)(s32)(s16)c.i.imm; break;
		case OP_ANDI:  rd = rs & c.i.imm; break;
		case OP_ORI:   rd = rs | c.i.imm; break;
		case OP_XORI:  rd = rs ^ c.i.imm; break;
		default:       rd = (u32)c.i.imm << 16; break;
		}

		lightrec_pgxp_cpu_emit(state, c, rd, rs, gpr[c.i.rt], hi, lo, 0);
		return;
	default:
		return;
	}
}

static void lightrec_pgxp_cpu_cb(struct lightrec_state *state, u32 arg)
{
	if (!state->ops.pgxp_cpu)
		return;

	lightrec_pgxp_cpu_track(state, (union code) { .opcode = arg });
}

/* The JIT has synchronized the pre-instruction operands before entering
 * either route. These wrappers evaluate the same native result as
 * lightrec_pgxp_cpu_track and call the selected shadow handler directly. */
#define DEFINE_PGXP_BINARY(name, member, op) \
static void lightrec_pgxp_##name##_cb(struct lightrec_state *state, u32 instr) \
{ \
	union code c = { .opcode = instr }; \
	u32 rs = state->regs.gpr[c.r.rs]; \
	u32 rt = state->regs.gpr[c.r.rt]; \
	state->ops.pgxp_alu->member(instr, rs op rt, rs, rt); \
}

DEFINE_PGXP_BINARY(add, add, +)
DEFINE_PGXP_BINARY(sub, sub, -)
DEFINE_PGXP_BINARY(or, bit_or, |)
DEFINE_PGXP_BINARY(and, bit_and, &)
DEFINE_PGXP_BINARY(sltu, slt, <)

#undef DEFINE_PGXP_BINARY

static void lightrec_pgxp_mov_cb(struct lightrec_state *state, u32 instr)
{
	union code c = { .opcode = instr };
	u32 value = state->regs.gpr[c.r.rs];
	state->ops.pgxp_alu->add(instr, value, value, 0);
}

static void lightrec_pgxp_slt_cb(struct lightrec_state *state, u32 instr)
{
	union code c = { .opcode = instr };
	u32 rs = state->regs.gpr[c.r.rs];
	u32 rt = state->regs.gpr[c.r.rt];
	state->ops.pgxp_alu->slt(instr, (s32)rs < (s32)rt, rs, rt);
}

static void lightrec_pgxp_lui_cb(struct lightrec_state *state, u32 instr)
{
	union code c = { .opcode = instr };
	state->ops.pgxp_alu->lui(instr, (u32)c.i.imm << 16);
}

static void lightrec_pgxp_addi_cb(struct lightrec_state *state, u32 instr)
{
	union code c = { .opcode = instr };
	u32 rs = state->regs.gpr[c.i.rs];
	state->ops.pgxp_alu->addi(instr, rs + (u32)(s32)(s16)c.i.imm, rs);
}

static void lightrec_pgxp_andi_cb(struct lightrec_state *state, u32 instr)
{
	union code c = { .opcode = instr };
	u32 rs = state->regs.gpr[c.i.rs];
	state->ops.pgxp_alu->andi(instr, rs & c.i.imm, rs);
}

#define DEFINE_PGXP_SHIFT(name, expr) \
static void lightrec_pgxp_##name##_cb(struct lightrec_state *state, u32 instr) \
{ \
	union code c = { .opcode = instr }; \
	u32 rt = state->regs.gpr[c.r.rt]; \
	state->ops.pgxp_alu->name(instr, expr, rt); \
}

DEFINE_PGXP_SHIFT(sll, rt << c.r.imm)
DEFINE_PGXP_SHIFT(srl, rt >> c.r.imm)
DEFINE_PGXP_SHIFT(sra, (u32)((s32)rt >> c.r.imm))

#undef DEFINE_PGXP_SHIFT

static void lightrec_pgxp_addu_identity_cb(struct lightrec_state *state,
		u32 arg)
{
	union code c = { .opcode = arg };

	if (state->ops.pgxp_addu_identity)
		(*state->ops.pgxp_addu_identity)(state, c.opcode,
				state->regs.gpr[c.r.rd]);
}

/* Whether nothing is there to run: the bus reads as ones, which the host's
 * memory for it has too */
static bool lightrec_pc_is_open_bus(struct lightrec_state *state, u32 pc)
{
	void *host;

	return !lightrec_get_map(state, &host, kunseg(pc))
		|| *(const u32 *)host == 0xffffffff;
}

static struct block * lightrec_get_block(struct lightrec_state *state, u32 pc)
{
	struct block *block;
	u8 old_flags, rewrites = 0;

	if (unlikely(pc & 3)) {
		/* An address error, which the host makes of it */
		lightrec_set_exit_flags(state, LIGHTREC_EXIT_UNKNOWN_OP);
		return NULL;
	}

	block = lightrec_find_block(state->block_cache, pc);
	if (block && lightrec_block_is_outdated(state, block)) {
		pr_debug("Block at "PC_FMT" is outdated!\n", block->pc);

		if (state->current_cycle - block->precompile_date < REWRITE_SOON)
			rewrites = block->rewrites + (block->rewrites < REWRITES_MANY);

		old_flags = block_set_flags(block, BLOCK_IS_DEAD);
		if (!(old_flags & BLOCK_IS_DEAD)) {
			/* Make sure the recompiler isn't processing the block
			 * we'll destroy */
			if (ENABLE_THREADED_COMPILER)
				lightrec_recompiler_remove(state->rec, block);

			remove_from_code_lut(state->block_cache, block);

			if (ENABLE_THREADED_COMPILER) {
				lightrec_reaper_add_block(state->reaper,
						    lightrec_reap_block, block);
			} else {
				lightrec_unregister_block(state->block_cache, block);
				lightrec_free_block(state, block);
			}
		}

		block = NULL;
	}

	if (!block) {
		block = lightrec_precompile_block(state, pc);
		if (!block && lightrec_pc_is_open_bus(state, pc)) {
			/* An instruction like any other that is not one */
			lightrec_set_exit_flags(state, LIGHTREC_EXIT_UNKNOWN_OP);
			return NULL;
		}
		if (!block) {
			pr_err("Unable to recompile block at "PC_FMT"\n", pc);
			lightrec_set_exit_flags(state, LIGHTREC_EXIT_SEGFAULT);
			return NULL;
		}

		block->rewrites = rewrites;
		if (rewrites >= REWRITES_MANY)
			block->defer = REWRITE_DEFER;

		state->register_block(state->block_cache, block);
	}

	return block;
}

static void * get_next_block_func(struct lightrec_state *state, u32 pc)
{
	struct block *block;
	bool should_recompile;
	void *func;
	int err;

	do {
		state->check_cycle_delta = state->target_cycle - state->current_cycle;

		/* Results the workers published since the last pass go into
		 * the LUT before it is consulted. */
		if (ENABLE_THREADED_COMPILER)
			lightrec_recompiler_install(state->rec);

		func = pc_has_lut(state, pc) ?
			lut_read(state, lut_offset(state, pc)) : NULL;
		if (func && func != state->get_next_block)
			break;

		block = lightrec_get_block(state, pc);

		if (unlikely(!block))
			break;

		if (OPT_REPLACE_MEMSET &&
		    block_has_flag(block, BLOCK_IS_MEMSET)) {
			func = state->memset_func;
			break;
		}

		/* Code that may be gone before it was worth compiling */
		if (unlikely(block->defer) && !block->function &&
		    !block_has_flag(block, BLOCK_NEVER_COMPILE | BLOCK_IS_DEAD)) {
			block->defer--;
			func = NULL;
			pc = state->emulate_block(state, block, pc);
			continue;
		}

		/* The first interpreter pass can tag a block before it has
		 * compiled code. Keep interpreting it until then. Waiting
		 * for compilation here can spin forever when a pending flush
		 * blocks new requests until the reaper runs. */
		should_recompile = block_has_flag(block, BLOCK_SHOULD_RECOMPILE) &&
			(!ENABLE_THREADED_COMPILER || block->function) &&
			!block_has_flag(block, BLOCK_NEVER_COMPILE) &&
			!block_has_flag(block, BLOCK_IS_DEAD);

		if (unlikely(should_recompile)) {
			pr_debug("Block at "PC_FMT" should recompile\n", pc);

			if (ENABLE_THREADED_COMPILER) {
				lightrec_recompiler_add(state->rec, block);
			} else {
				err = lightrec_compile_block(state->cstate, block);
				if (err) {
					state->exit_flags = LIGHTREC_EXIT_NOMEM;
					return NULL;
				}
			}
		}

		if (ENABLE_THREADED_COMPILER && likely(!should_recompile))
			func = lightrec_recompiler_run_first_pass(state, block, &pc);
		else
			func = block->function;

		if (likely(func))
			break;

		if (unlikely(block_has_flag(block, BLOCK_NEVER_COMPILE))) {
			pc = state->emulate_block(state, block, pc);

		} else if (!ENABLE_THREADED_COMPILER) {
			/* Block wasn't compiled yet - run the interpreter (as
			 * free code for a free range's block) */
			if (block_has_flag(block, BLOCK_FULLY_TAGGED))
				pr_debug("Block fully tagged, skipping first pass\n");
			else if (ENABLE_FIRST_PASS && likely(!should_recompile))
				pc = state->emulate_block(state, block, pc);

			/* Then compile it using the profiled data */
			err = lightrec_compile_block(state->cstate, block);
			if (err) {
				state->exit_flags = LIGHTREC_EXIT_NOMEM;
				return NULL;
			}
		} else if (unlikely(block_has_flag(block, BLOCK_IS_DEAD))) {
			/*
			 * If the block is dead but has never been compiled,
			 * then its function pointer is NULL and we cannot
			 * execute the block. In that case, reap all the dead
			 * blocks now, and in the next loop we will create a
			 * new block.
			 */
			lightrec_reaper_reap(state->reaper);
		} else {
			lightrec_recompiler_add(state->rec, block);
		}
	} while (state->exit_flags == LIGHTREC_EXIT_NORMAL
		 && state->current_cycle < state->target_cycle);

	state->curr_pc = pc;
	return func;
}

/* The allocators keep their books in the code buffer, so they are given the
 * addresses it is written at; everything else has those the code runs at. */
static void * lightrec_code_write_ptr(const struct lightrec_state *state,
				      void *ptr)
{
	return (void *)((uintptr_t)ptr + (uintptr_t)state->ops.code_write_offset);
}

/* Threaded: each worker owns a code arena and the emulation thread only
 * frees (routed to the owner), so no lock is needed; see recompiler.c.
 * Non-threaded: one TLSF over the whole code buffer. */
static bool lightrec_has_code_buffer(struct lightrec_state *state)
{
	if (!ENABLE_CODE_BUFFER)
		return false;
	if (ENABLE_THREADED_COMPILER)
		return state->rec && lightrec_rec_has_code_buffer(state->rec);
	return state->tlsf != NULL;
}

static void * lightrec_alloc_code(struct lightrec_state *state,
				  unsigned int arena, size_t size)
{
	void *ptr;

	if (ENABLE_THREADED_COMPILER)
		ptr = lightrec_rec_code_alloc(state->rec, arena, size);
	else
		ptr = tlsf_malloc(state->tlsf, size);

	if (!ptr)
		return NULL;

	return (void *)((uintptr_t)ptr - (uintptr_t)state->ops.code_write_offset);
}

static void lightrec_realloc_code(struct lightrec_state *state,
				  unsigned int arena, void *ptr, size_t size)
{
	/* NOTE: 'size' MUST be smaller than the size specified during
	 * the allocation. */
	ptr = lightrec_code_write_ptr(state, ptr);

	if (ENABLE_THREADED_COMPILER)
		lightrec_rec_code_realloc(state->rec, arena, ptr, size);
	else
		tlsf_realloc(state->tlsf, ptr, size);
}

static void lightrec_free_code(struct lightrec_state *state, void *ptr)
{
	ptr = lightrec_code_write_ptr(state, ptr);

	if (ENABLE_THREADED_COMPILER)
		lightrec_rec_code_free(state->rec, ptr);
	else
		tlsf_free(state->tlsf, ptr);
}

/* The arena's owner giving its own allocation back (worker thread). */
static void lightrec_free_code_own(struct lightrec_state *state,
				   unsigned int arena, void *ptr)
{
	if (!lightrec_has_code_buffer(state))
		return;

	ptr = lightrec_code_write_ptr(state, ptr);

	if (ENABLE_THREADED_COMPILER)
		lightrec_rec_code_free_own(state->rec, arena, ptr);
	else
		tlsf_free(state->tlsf, ptr);
}

static char lightning_code_data[0x80000];

static void * lightrec_emit_code(struct lightrec_state *state,
				 const struct block *block,
				 jit_state_t *_jit, unsigned int *size,
				 unsigned int arena)
{
	bool has_code_buffer = lightrec_has_code_buffer(state);
	jit_word_t code_size, new_code_size;
	void *code, *alloc = NULL;

	jit_realize();

	if (ENABLE_DISASSEMBLER)
		jit_set_data(lightning_code_data, sizeof(lightning_code_data), 0);
	else
		jit_set_data(NULL, 0, JIT_DISABLE_DATA | JIT_DISABLE_NOTE);

	if (has_code_buffer) {
		jit_get_code(&code_size);

#ifdef __i386__
		/* Lightning's code size estimation routine is buggy on x86 and
		 * will return a value that's too small. */
		code_size *= 2;
#endif

		code = lightrec_alloc_code(state, arena, (size_t) code_size);

		if (!code) {
			if (ENABLE_THREADED_COMPILER) {
				/* If we're using the threaded compiler, return
				 * an allocation error here. The threaded
				 * compiler will then empty its job queue and
				 * request a code flush using the reaper. */
				return NULL;
			}

			/* Remove outdated blocks, and try again */
			lightrec_remove_outdated_blocks(state->block_cache, block);

			pr_debug("Re-try to alloc %zu bytes...\n", code_size);

			code = lightrec_alloc_code(state, arena, code_size);
			if (!code) {
				pr_err("Could not alloc even after removing old blocks!\n");
				return NULL;
			}
		}

		jit_set_code(code, code_size);
#if JIT_CODE_WRITE
		jit_set_code_write(state->ops.code_write_offset);
#endif
	}

	alloc = code;
	code = jit_emit();
	if (!code) {
		if (has_code_buffer)
			lightrec_free_code_own(state, arena, alloc);

		return NULL;
	}

	jit_get_code(&new_code_size);
	lightrec_register(MEM_FOR_CODE, new_code_size);

	if (has_code_buffer) {
		lightrec_realloc_code(state, arena, code, (size_t) new_code_size);

		pr_debug("Creating code block at address 0x%" PRIxPTR ", "
			 "code size: %" PRIuPTR " new: %" PRIuPTR "\n",
			 (uintptr_t) code, code_size, new_code_size);
	}

	*size = (unsigned int) new_code_size;

	if (state->ops.code_inv)
		state->ops.code_inv(code, new_code_size);

	return code;
}

static struct block * generate_wrapper(struct lightrec_state *state, bool live_alu)
{
	struct block *block;
	jit_state_t *_jit;
	unsigned int i;
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	jit_node_t *selector = NULL;
#endif

	block = lightrec_malloc(state, MEM_FOR_IR, sizeof(*block));
	if (!block)
		goto err_no_mem;

	_jit = jit_new_state();
	if (!_jit)
		goto err_free_block;

	jit_name(live_alu ? "PGXP live ALU wrapper" : "RW wrapper");
	jit_note(__FILE__, __LINE__);

	/* Wrapper entry point */
	jit_prolog();
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	if (live_alu) {
		for (i = 0; i < 4; ++i)
			jit_arg();
		selector = jit_arg();
	} else
#endif
	{
		jit_tramp(256);

		/* Load pointer to C wrapper. */
		jit_add_state(JIT_R1, JIT_R1);
		jit_ldxi(JIT_R1, JIT_R1, lightrec_offset(c_wrappers));

		jit_epilog();
		jit_prolog();
	}

	/* Save all temporaries on stack */
	for (i = 0; i < NUM_TEMPS; i++) {
		if (live_alu || i + FIRST_TEMP != 1) {
			jit_stxi(lightrec_offset(wrapper_regs[i]),
				 LIGHTREC_REG_STATE, JIT_R(i + FIRST_TEMP));
		}
	}

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	if (live_alu) {
		int cycle_slot = jit_allocai(sizeof(jit_word_t));

		/* Shadow arithmetic observes only the supplied operands and
		 * PGXP state. Preserve the running cycle budget as a register. */
		jit_stxi(cycle_slot, JIT_FP, LIGHTREC_REG_CYCLE);
		jit_getarg(JIT_R1, selector);
		jit_ldxi(JIT_R2, LIGHTREC_REG_STATE, lightrec_offset(ops.pgxp_alu));
		jit_ldxr(JIT_R1, JIT_R2, JIT_R1);
		jit_prepare();
		/* Forward the first four AArch64 arguments. The fifth one
		 * selects the function pointer in the immutable ALU table.
		 * JIT_R1 and JIT_R2 are register-cache temporaries outside
		 * the AArch64 argument registers.
		 */
		jit_pushargr(_R0);
		jit_pushargr(_R1);
		jit_pushargr(_R2);
		jit_pushargr(_R3);


		jit_finishr(JIT_R1);
		jit_ldxi(LIGHTREC_REG_CYCLE, JIT_FP, cycle_slot);
	} else
#endif
	{
		jit_getarg(JIT_R2, jit_arg());

		jit_prepare();
		jit_pushargr(LIGHTREC_REG_STATE);
		jit_pushargr(JIT_R2);

		jit_ldxi_ui(JIT_R2, LIGHTREC_REG_STATE, lightrec_offset(target_cycle));

		/* state->current_cycle = state->target_cycle - delta; */
		jit_subr(LIGHTREC_REG_CYCLE, JIT_R2, LIGHTREC_REG_CYCLE);
		jit_stxi_i(lightrec_offset(current_cycle), LIGHTREC_REG_STATE, LIGHTREC_REG_CYCLE);

		/* Call the wrapper function */
		jit_finishr(JIT_R1);

		/* delta = state->target_cycle - state->current_cycle */;
		jit_ldxi_ui(LIGHTREC_REG_CYCLE, LIGHTREC_REG_STATE, lightrec_offset(current_cycle));
		jit_ldxi_ui(JIT_R1, LIGHTREC_REG_STATE, lightrec_offset(target_cycle));
		jit_subr(LIGHTREC_REG_CYCLE, JIT_R1, LIGHTREC_REG_CYCLE);
	}

	/* Restore temporaries from stack */
	for (i = 0; i < NUM_TEMPS; i++) {
		if (live_alu || i + FIRST_TEMP != 1) {
			jit_ldxi(JIT_R(i + FIRST_TEMP), LIGHTREC_REG_STATE,
				 lightrec_offset(wrapper_regs[i]));
		}
	}

	if (LIGHTREC_CYCLE_RETURNED && !live_alu)
		jit_retr(LIGHTREC_REG_CYCLE);
	else
		jit_ret();
	jit_epilog();

	block->_jit = _jit;
	block->opcode_list = NULL;
	block->flags = BLOCK_NO_OPCODE_LIST;
	block->reap_queued = 0;
	block->rewrites = 0;
	block->defer = 0;
	block->nb_ops = 0;

	block->function = lightrec_emit_code(state, block, _jit,
					     &block->code_size, 0);
	if (!block->function)
		goto err_free_jit;

	if (!live_alu)
		state->c_wrapper = block->function;

	if (ENABLE_DISASSEMBLER) {
		pr_debug("Wrapper block:\n");
		jit_disassemble();
	}

	jit_clear_state();
	return block;

err_free_jit:
	jit_destroy_state();
err_free_block:
	lightrec_free(state, MEM_FOR_IR, sizeof(*block), block);
err_no_mem:
	pr_err("Unable to compile wrapper: Out of memory\n");
	return NULL;
}

static u32 lightrec_memset(struct lightrec_state *state, u32 pc)
{
	const struct lightrec_mem_map *ram = &state->maps[PSX_MAP_KERNEL_USER_RAM];
	u32 addr = kunseg(state->regs.gpr[4]);
	u32 words = state->regs.gpr[5];
	u32 offset = addr & (state->ram_size - 1);
	u32 length, at;
	struct block *block;

	/* A single host clear is valid only within one physical RAM view.
	 * Leave cross-view spans and accesses with callbacks to the guest
	 * loop, which resolves each store and preserves its side effects. */
	if (addr >= RAM_WINDOW_SIZE || (addr & 3) || ram->ops ||
	    words > (state->ram_size - offset) / 4) {
		block = lightrec_get_block(state, pc);
		return block ? lightrec_emulate_block(state, block, pc) : pc;
	}

	length = words * 4;
	for (at = offset & ~(BIT(CODE_PAGE_SHIFT) - 1); at < offset + length;
	     at += BIT(CODE_PAGE_SHIFT))
		lightrec_store_watched(state, at);
	memset((u8 *)ram->address + offset, 0, length);

	/* Revalidate every overlapping block, including those with an entry
	 * before the cleared bytes, regardless of the invalidation setting. */
	lightrec_invalidate(state, addr, length);

	/* Keep the existing cycle estimate for the host shortcut. */
	state->current_cycle += 8 + 5 * length;
	return state->regs.gpr[31];
}

u32 lightrec_check_load_delay(struct lightrec_state *state, u32 pc, u8 reg)
{
	union code first_op;

	/* Work started in a free range completes before ordinary code resumes.
	 * Keep the ordinary load delay within either execution domain. */
	if (reg & LIGHTREC_LOAD_FROM_FREE) {
		reg &= ~LIGHTREC_LOAD_FROM_FREE;
		if (!lightrec_pc_is_free(state, pc)) {
			state->regs.gpr[reg] = state->temp_reg;
			if (state->ops.load_delay)
				state->ops.load_delay(state, reg, state->temp_reg,
						      LIGHTREC_LOAD_COMMIT);
			return pc;
		}
	}

	if (unlikely(!reg))
		return pc;

	first_op = lightrec_read_opcode(state, pc);

	if (likely(!opcode_reads_register(first_op, reg))) {
		/* A write-only consumer can cancel the pending load too. In
		 * particular, a second load must retain the old register value
		 * for its own delay slot. */
		bool commit = !opcode_writes_register(first_op, reg);
		if (commit)
			state->regs.gpr[reg] = state->temp_reg;
		if (state->ops.load_delay)
			state->ops.load_delay(state, reg, state->temp_reg,
				commit ? LIGHTREC_LOAD_COMMIT : LIGHTREC_LOAD_CANCEL);
	} else {
		pc = lightrec_handle_load_delay(state, pc, reg);
	}

	return pc;
}

/* Run a load, or a move from a coprocessor, with its value to temp_reg */
void lightrec_load_to_temp(struct lightrec_state *state, union code op)
{
	state->load_target = LIGHTREC_LOAD_TEMP;

	if (opcode_is_mfc(op))
		lightrec_mfc_cb(state, op);
	else
		lightrec_rw_helper(state, op, NULL, NULL, 0);
}

static void update_cycle_counter_before_c(jit_state_t *_jit)
{
	/* update state->current_cycle */
	jit_ldxi_i(JIT_R2, LIGHTREC_REG_STATE, lightrec_offset(target_cycle));
	jit_subr(JIT_R1, JIT_R2, LIGHTREC_REG_CYCLE);
	jit_stxi_i(lightrec_offset(current_cycle), LIGHTREC_REG_STATE, JIT_R1);
}

static void update_cycle_counter_after_c(jit_state_t *_jit)
{
	/* Recalc the delta */
	jit_ldxi_i(JIT_R1, LIGHTREC_REG_STATE, lightrec_offset(current_cycle));
	jit_ldxi_i(JIT_R2, LIGHTREC_REG_STATE, lightrec_offset(target_cycle));
	jit_subr(LIGHTREC_REG_CYCLE, JIT_R2, JIT_R1);
}

static void sync_next_pc(jit_state_t *_jit)
{
	if (lightrec_store_next_pc()) {
		jit_ldxi_ui(JIT_V0, LIGHTREC_REG_STATE,
			    lightrec_offset(next_pc));
	}
}

static struct block * generate_dispatcher(struct lightrec_state *state)
{
	struct block *block;
	jit_state_t *_jit;
	jit_node_t *to_end, *loop, *loop2, *outside, *found, *look, *other,
		   *addr, *addr2, *addr3, *addr4, *addr5;
	unsigned int i;
	u32 offset;

	block = lightrec_malloc(state, MEM_FOR_IR, sizeof(*block));
	if (!block)
		goto err_no_mem;

	_jit = jit_new_state();
	if (!_jit)
		goto err_free_block;

	jit_name("dispatcher");
	jit_note(__FILE__, __LINE__);

	jit_prolog();
	jit_frame(256);

	jit_getarg(LIGHTREC_REG_STATE, jit_arg());
	jit_getarg(JIT_V0, jit_arg());
	jit_getarg(JIT_V1, jit_arg());
	jit_getarg_i(LIGHTREC_REG_CYCLE, jit_arg());

	/* Force all callee-saved registers to be pushed on the stack */
	for (i = 0; i < NUM_REGS; i++)
		jit_movr(JIT_V(i + FIRST_REG), JIT_V(i + FIRST_REG));

	loop = jit_label();

	/* Every block entry is a cycle-budget check point */
	jit_stxi_i(lightrec_offset(check_cycle_delta), LIGHTREC_REG_STATE,
		   LIGHTREC_REG_CYCLE);

	if (!arch_has_fast_mask())
		jit_movi(JIT_R1, 0x1fffffff);

	/* Call the block's code */
	jit_jmpr(JIT_V1);

	/* The block will jump here, with the number of cycles remaining in
	 * LIGHTREC_REG_CYCLE */
	addr2 = jit_indirect();

	sync_next_pc(_jit);

	loop2 = jit_label();

	/* Jump to end if state->target_cycle < state->current_cycle */
	to_end = jit_blei(LIGHTREC_REG_CYCLE, 0);

	/* Convert next PC to KUNSEG and avoid mirrors: RAM here, the others
	 * with an entry of their own below, as lut_offset() */
	jit_andi(JIT_R1, JIT_V0, PC_OUTSIDE_RAM);
	jit_andi(JIT_V1, JIT_V0, state->ram_size - 1);
	outside = jit_bnei(JIT_R1, 0);
	found = jit_label();

	/* If possible, use the code LUT */
	if (!lut_is_32bit(state))
		jit_lshi(JIT_V1, JIT_V1, 1);
	jit_add_state(JIT_V1, JIT_V1);

	offset = lightrec_offset(code_lut);
	if (lut_is_32bit(state))
		jit_ldxi_ui(JIT_V1, JIT_V1, offset);
	else
		jit_ldxi(JIT_V1, JIT_V1, offset);

	/* Store back the current PC to the lightrec_state structure */
	jit_stxi_i(lightrec_offset(curr_pc), LIGHTREC_REG_STATE, JIT_V0);

	/* If we get non-NULL, loop */
	jit_patch_at(jit_bnei(JIT_V1, 0), loop);

	/* The code LUT will be set to this address when the block at the target
	 * PC has been preprocessed but not yet compiled by the threaded
	 * recompiler */
	addr = jit_indirect();
	look = jit_label();

	/* Slow path: call C function get_next_block_func() */

	if (ENABLE_FIRST_PASS || OPT_DETECT_IMPOSSIBLE_BRANCHES) {
		/* We may call the interpreter - update state->current_cycle */
		update_cycle_counter_before_c(_jit);
	}

	jit_prepare();
	jit_pushargr(LIGHTREC_REG_STATE);
	jit_pushargr(JIT_V0);

	/* Save the cycles register if needed */
	if (!(ENABLE_FIRST_PASS || OPT_DETECT_IMPOSSIBLE_BRANCHES))
		jit_movr(JIT_V0, LIGHTREC_REG_CYCLE);

	/* Get the next block */
	jit_finishi(&get_next_block_func);
	jit_retval(JIT_V1);

	if (ENABLE_FIRST_PASS || OPT_DETECT_IMPOSSIBLE_BRANCHES) {
		/* The interpreter may have updated state->current_cycle and
		 * state->target_cycle - recalc the delta */
		update_cycle_counter_after_c(_jit);
	} else {
		jit_movr(LIGHTREC_REG_CYCLE, JIT_V0);
	}

	/* Reset JIT_V0 to the next PC */
	jit_ldxi_ui(JIT_V0, LIGHTREC_REG_STATE, lightrec_offset(curr_pc));

	/* If we get non-NULL, loop */
	jit_patch_at(jit_bnei(JIT_V1, 0), loop);

	/* When exiting, the recompiled code will jump to that address */
	jit_note(__FILE__, __LINE__);
	jit_patch(to_end);

	/* Store back the current PC to the lightrec_state structure */
	jit_stxi_i(lightrec_offset(curr_pc), LIGHTREC_REG_STATE, JIT_V0);

	jit_retr(LIGHTREC_REG_CYCLE);

	if (OPT_REPLACE_MEMSET) {
		/* Blocks will jump here when they need to call
		 * lightrec_memset() */
		addr3 = jit_indirect();

		update_cycle_counter_before_c(_jit);
		jit_prepare();
		jit_pushargr(LIGHTREC_REG_STATE);
		jit_pushargr(JIT_V0);
		jit_finishi(lightrec_memset);
		jit_retval(JIT_V0);
		update_cycle_counter_after_c(_jit);

		jit_patch_at(jit_b(), loop2);
	}

	if (OPT_DETECT_IMPOSSIBLE_BRANCHES) {
		/* Blocks will jump here when they reach a branch that should
		 * be executed with the interpreter, passing the branch's PC
		 * in JIT_V0 and the address of the block in JIT_V1. */
		addr4 = jit_indirect();

		sync_next_pc(_jit);
		update_cycle_counter_before_c(_jit);

		jit_prepare();
		jit_pushargr(LIGHTREC_REG_STATE);
		jit_pushargr(JIT_V1);
		jit_pushargr(JIT_V0);
		jit_finishi(lightrec_emulate_block);

		jit_retval(JIT_V0);

		update_cycle_counter_after_c(_jit);

		jit_patch_at(jit_b(), loop2);

	}

	if (OPT_HANDLE_LOAD_DELAYS) {
		/* Blocks will jump here when they reach a branch with a load
		 * opcode in its delay slot. The delay slot has already been
		 * executed; the load value is in (state->temp_reg), and the
		 * register number is in JIT_V1.
		 * Jump to a C function which will evaluate the branch target's
		 * first opcode, to make sure that it does not read the register
		 * in question; and if it does, handle it accordingly. */
		addr5 = jit_indirect();

		sync_next_pc(_jit);
		update_cycle_counter_before_c(_jit);

		jit_prepare();
		jit_pushargr(LIGHTREC_REG_STATE);
		jit_pushargr(JIT_V0);
		jit_pushargr(JIT_V1);
		jit_finishi(lightrec_check_load_delay);

		jit_retval(JIT_V0);

		update_cycle_counter_after_c(_jit);

		jit_patch_at(jit_b(), loop2);
	}

	/* A pc outside RAM: patch memory (only in a state made with it
	 * mapped), the BIOS, or anywhere else, which has no entry */
	jit_patch(outside);
	if (state->patch_code_map) {
		jit_andi(JIT_R2, JIT_V0, PC_PATCH_BITS);
		other = jit_bnei(JIT_R2, PC_PATCH);
		jit_andi(JIT_V1, JIT_V0, PATCH_MEM_SIZE - 1);
		jit_addi(JIT_V1, JIT_V1, state->ram_size + BIOS_SIZE);
		jit_patch_at(jit_b(), found);
		jit_patch(other);
	}
	jit_andi(JIT_R2, JIT_V0, PC_BIOS_BITS);
	other = jit_bnei(JIT_R2, PC_BIOS);
	jit_andi(JIT_V1, JIT_V0, BIOS_SIZE - 1);
	jit_addi(JIT_V1, JIT_V1, state->ram_size);
	jit_patch_at(jit_b(), found);
	jit_patch(other);
	jit_stxi_i(lightrec_offset(curr_pc), LIGHTREC_REG_STATE, JIT_V0);
	jit_patch_at(jit_b(), look);

	jit_epilog();

	block->_jit = _jit;
	block->opcode_list = NULL;
	block->flags = BLOCK_NO_OPCODE_LIST;
	block->reap_queued = 0;
	block->rewrites = 0;
	block->defer = 0;
	block->nb_ops = 0;

	block->function = lightrec_emit_code(state, block, _jit,
					     &block->code_size, 0);
	if (!block->function)
		goto err_free_jit;

	state->eob_wrapper_func = jit_address(addr2);
	if (OPT_DETECT_IMPOSSIBLE_BRANCHES)
		state->interpreter_func = jit_address(addr4);
	if (OPT_HANDLE_LOAD_DELAYS)
		state->ds_check_func = jit_address(addr5);
	if (OPT_REPLACE_MEMSET)
		state->memset_func = jit_address(addr3);
	state->get_next_block = jit_address(addr);

	if (ENABLE_DISASSEMBLER) {
		pr_debug("Dispatcher block:\n");
		jit_disassemble();
	}

	/* We're done! */
	jit_clear_state();
	return block;

err_free_jit:
	jit_destroy_state();
err_free_block:
	lightrec_free(state, MEM_FOR_IR, sizeof(*block), block);
err_no_mem:
	pr_err("Unable to compile dispatcher: Out of memory\n");
	return NULL;
}

union code lightrec_read_opcode(struct lightrec_state *state, u32 pc)
{
	void *host = NULL;
	const u32 *code;

	/* (a jump there is an exception: any opcode will do that is none) */
	if (unlikely((pc & 3) || !lightrec_get_map(state, &host, kunseg(pc))))
		return (union code) (u32)LIGHTREC_OPCODE_NONE;

	code = (u32 *)host;
	return (union code) LE32TOH(*code);
}

unsigned int lightrec_cycles_of_opcode(const struct lightrec_state *state,
				       union code code)
{
	u32 cycles = state->cycles_per_op;

	/* Memory accesses are slower than ALU operations on the real
	 * CPU. The penalty defaults to zero, which keeps the historical
	 * flat cost; setting cycles_per_op=1 and a penalty of 1 charges
	 * loads and stores two cycles and everything else one, which is
	 * much closer to the real machine than either flat value. */
	if (state->cycles_per_op_mem && opcode_is_io(code))
		cycles += state->cycles_per_op_mem;

	return cycles;
}

void lightrec_free_opcode_list(struct lightrec_state *state, struct opcode *ops)
{
	struct opcode_list *list = container_of(ops, struct opcode_list, ops);

	lightrec_free(state, MEM_FOR_IR,
		      sizeof(*list) + list->nb_ops * sizeof(struct opcode),
		      list);
}

static unsigned int lightrec_get_mips_block_len(const u32 *src, unsigned int limit)
{
	unsigned int i;
	union code c;
	bool in_ds = false;

	for (i = 1; i <= limit; i++) {
		c.opcode = LE32TOH(*src++);

		if (is_syscall(c))
			return i;

		if (c.i.op == OP_META_BIOS)
			return i;

		/* A jump in the delay slot of a branch does not end the block:
		 * the opcode after it can be where another branch goes. */
		if (!in_ds && is_unconditional_jump(c))
			return i < limit ? i + 1 : 0;

		in_ds = has_delay_slot(c);
	}
	return 0;
}

static bool opcode_is_none(union code c)
{
	/* 14h-1fh, 27h, 2ch, 2dh, 2fh, 34h-37h, 3bh (SWC3, the optimizer's),
	 * 3ch-3fh, and those of the coprocessors 0, 1 and 3 that are not there:
	 * 11h, 13h, 30h, 31h, 33h, 38h, 39h */
	static const u32 ops[2] = { 0xfffa0000, 0xfbfbb080 };
	/* SPECIAL's 01h, 05h, 0ah, 0bh, 0eh, 0fh, 14h-17h, 1ch-1fh, 28h, 29h,
	 * 2ch-3fh */
	static const u32 special[2] = { 0xf0f0cc22, 0xfffff300 };

	switch (c.i.op) {
	case OP_SPECIAL:
		return (special[c.r.op >> 5] >> (c.r.op & 31)) & 1;
	case OP_CP0:
		/* a register that is not there; CFC0 and CTC0; the TLB's */
		if (c.r.rs == 0x00 || c.r.rs == 0x04)
			return (0x417 >> c.r.rd) & 1;
		if (c.r.rs == 0x02 || c.r.rs == 0x06)
			return true;
		return c.r.rs >= 0x10 && ((0x146 >> (c.opcode & 0x1f)) & 1);
	default:
		return (ops[c.i.op >> 5] >> (c.i.op & 31)) & 1;
	}
}

/* What does nothing but make an exception */
static bool opcode_always_traps(union code c)
{
	return (c.i.op == OP_SPECIAL && (c.r.op == OP_SPECIAL_SYSCALL ||
					 c.r.op == OP_SPECIAL_BREAK)) ||
		opcode_is_none(c);
}

static struct opcode * lightrec_disassemble(struct lightrec_state *state,
					    const u32 *src, unsigned int limit, unsigned int *len)
{
	struct opcode_list *list;
	unsigned int i, length;

	length = lightrec_get_mips_block_len(src, limit);
	if (!length)
		return NULL;

	list = lightrec_malloc(state, MEM_FOR_IR,
			       sizeof(*list) + sizeof(struct opcode) * length);
	if (!list) {
		pr_err("Unable to allocate memory\n");
		return NULL;
	}

	list->nb_ops = (u16) length;

	for (i = 0; i < length; i++) {
		list->ops[i].opcode = LE32TOH(src[i]);
		if (unlikely(opcode_is_none(list->ops[i].c)))
			list->ops[i].opcode = LIGHTREC_OPCODE_NONE;
		/* The exception of one in a delay slot is the branch's: that is
		 * where the block ends */
		if (i && has_delay_slot((union code) (u32)LE32TOH(src[i - 1])) &&
		    opcode_always_traps((union code) (u32)LE32TOH(src[i])))
			list->ops[i - 1].opcode = LIGHTREC_OPCODE_NONE;
		list->ops[i].flags = 0;
	}

	*len = length * sizeof(u32);

	return list->ops;
}

_Bool lightrec_pc_is_free(const struct lightrec_state *state, u32 pc)
{
	unsigned int i;

	for (i = 0; i < state->nb_free; i++)
		if (kunseg(pc) - state->free_lo[i] < state->free_len[i])
			return true;

	return false;
}

static struct block * lightrec_precompile_block(struct lightrec_state *state,
						u32 pc)
{
	struct opcode *list;
	struct block *block;
	void *host, *addr;
	const struct lightrec_mem_map *map = lightrec_get_map(state, &host, kunseg(pc));
	const u32 *code = (u32 *) host;
	unsigned int length, limit = UINT16_MAX;
	bool fully_tagged;
	u8 block_flags = 0;

	if (!map)
		return NULL;

	block = lightrec_malloc(state, MEM_FOR_IR, sizeof(*block));
	if (!block) {
		pr_err("Unable to recompile block: Out of memory\n");
		return NULL;
	}

	if (state->ram_size == RAM_WINDOW_SIZE &&
	    map == &state->maps[PSX_MAP_KERNEL_USER_RAM]) {
		unsigned int words_left = (state->ram_size - kunseg(pc)) / sizeof(u32);
		if (words_left < limit)
			limit = words_left;
	}
	list = lightrec_disassemble(state, code, limit, &length);
	if (!list) {
		lightrec_free(state, MEM_FOR_IR, sizeof(*block), block);
		return NULL;
	}

	block->pc = pc;
	block->_jit = NULL;
	block->function = NULL;
	block->opcode_list = list;
	block->code = code;
	block->next = NULL;
	block->flags = 0;
	block->reap_queued = 0;
	block->rewrites = 0;
	block->defer = 0;
	block->code_size = 0;
	block->precompile_date = state->current_cycle;
	block->nb_ops = length / sizeof(u32);

	lightrec_optimize(state, block);

	length = block->nb_ops * sizeof(u32);

	lightrec_register(MEM_FOR_MIPS_CODE, length);

	if (ENABLE_DISASSEMBLER) {
		pr_debug("Disassembled block at "PC_FMT"\n", block->pc);
		lightrec_print_disassembly(block, code);
	}

	pr_debug("Block size: %hu opcodes\n", block->nb_ops);

	fully_tagged = lightrec_block_is_fully_tagged(block);
	if (fully_tagged)
		block_flags |= BLOCK_FULLY_TAGGED;

	if (!pc_has_lut(state, pc)) {
		/* No entry points for its code to be found at */
		block_flags |= BLOCK_NEVER_COMPILE;
		block_clear_flags(block, BLOCK_IS_MEMSET);
	}

	if (block_flags)
		block_set_flags(block, block_flags);

	block->hash = lightrec_calculate_block_hash(block);

	if (OPT_REPLACE_MEMSET && block_has_flag(block, BLOCK_IS_MEMSET))
		addr = state->memset_func;
	else
		addr = state->get_next_block;
	if (pc_has_lut(state, pc))
		lut_write(state, lut_offset(state, pc), addr);

	pr_debug("Blocks created: %u\n", ++state->nb_precompile);

	return block;
}

static bool lightrec_block_is_fully_tagged(const struct block *block)
{
	const struct opcode *op;
	unsigned int i;

	for (i = 0; i < block->nb_ops; i++) {
		op = &block->opcode_list[i];

		/* If we have one branch that must be emulated, we cannot trash
		 * the opcode list. */
		if (should_emulate(op))
			return false;

		/* Check all loads/stores of the opcode list and mark the
		 * block as fully compiled if they all have been tagged. */
		switch (op->c.i.op) {
		case OP_LB:
		case OP_LH:
		case OP_LWL:
		case OP_LW:
		case OP_LBU:
		case OP_LHU:
		case OP_LWR:
		case OP_SB:
		case OP_SH:
		case OP_SWL:
		case OP_SW:
		case OP_SWR:
		case OP_LWC2:
		case OP_SWC2:
		case OP_META_LWU:
			if (!LIGHTREC_FLAGS_GET_IO_MODE(op->flags))
				return false;
			fallthrough;
		default:
			continue;
		}
	}

	return true;
}

/* How many opcodes of the block have been tagged so far */
static u16 lightrec_block_nb_tagged(const struct block *block)
{
	unsigned int i;
	u16 nb = 0;

	for (i = 0; i < block->nb_ops; i++)
		nb += !!LIGHTREC_FLAGS_GET_IO_MODE(block->opcode_list[i].flags);

	return nb;
}

static void lightrec_reap_block(struct lightrec_state *state, void *data)
{
	struct block *block = data;

	pr_debug("Reap dead block at "PC_FMT"\n", block->pc);
	lightrec_unregister_block(state->block_cache, block);
	lightrec_free_block(state, block);
}

static void lightrec_reap_jit(struct lightrec_state *state, void *data)
{
	_jit_destroy_state(data);
}

static void lightrec_free_function(struct lightrec_state *state, void *fn)
{
	if (lightrec_has_code_buffer(state)) {
		pr_debug("Freeing code block at 0x%" PRIxPTR "\n", (uintptr_t) fn);
		lightrec_free_code(state, fn);
	}
}

static void lightrec_reap_function(struct lightrec_state *state, void *data)
{
	lightrec_free_function(state, data);
}

static void lightrec_reap_opcode_list(struct lightrec_state *state, void *data)
{
	lightrec_free_opcode_list(state, data);
}

/* Worker half of a compilation: emit the code into a fresh jit state.
 * Shares nothing with the emulation thread but the block itself, which
 * stays alive while the worker holds it (see lightrec_free_block). */
int lightrec_compile_block_code(struct lightrec_cstate *cstate,
				struct block *block,
				struct lightrec_compiled *c)
{
	struct lightrec_state *state = cstate->state;
	struct lightrec_branch_target *target;
	bool fully_tagged = false;
	struct opcode *elm;
	jit_state_t *_jit, *oldjit;
	jit_node_t *start_of_block;
	bool skip_next = false;
	void *old_fn, *new_fn;
	unsigned int old_code_size, new_code_size;
	unsigned int i, j;

	fully_tagged = lightrec_block_is_fully_tagged(block);
	if (fully_tagged)
		block_set_flags(block, BLOCK_FULLY_TAGGED);

	_jit = jit_new_state();
	if (!_jit)
		return -ENOMEM;

	oldjit = block->_jit;
	old_fn = block->function;
	old_code_size = block->code_size;
	block->_jit = _jit;

	lightrec_regcache_reset(cstate->reg_cache);

	if (OPT_PRELOAD_PC && (block->flags & BLOCK_PRELOAD_PC))
		lightrec_preload_pc(cstate->reg_cache, _jit);

	if (!arch_has_fast_mask())
		lightrec_preload_imm(cstate->reg_cache, _jit, JIT_R1, 0x1fffffff);

	cstate->cycles = 0;
	cstate->movi_pending = 0;
	cstate->nb_local_branches = 0;
	cstate->nb_targets = 0;
	cstate->no_load_delay = false;
	cstate->free_block = block_has_flag(block, BLOCK_FREE);
	cstate->exits = false;

	jit_prolog();
	jit_tramp(256);

	start_of_block = jit_label();

	for (i = 0; i < block->nb_ops; i++) {
		elm = &block->opcode_list[i];

		if (skip_next) {
			skip_next = false;
			continue;
		}

		if (should_emulate(elm)) {
			pr_debug("Branch at offset 0x%x will be emulated\n",
				 i << 2);

			lightrec_emit_jump_to_interpreter(cstate, block, i);
			skip_next = !op_flag_no_ds(elm->flags);
		} else {
			lightrec_rec_opcode(cstate, block, i);
			skip_next = !op_flag_no_ds(elm->flags) && has_delay_slot(elm->c);
#if _WIN32
			/* FIXME: GNU Lightning on Windows seems to use our
			 * mapped registers as temporaries. Until the actual bug
			 * is found and fixed, unconditionally mark our
			 * registers as live here. */
			lightrec_regcache_mark_live(cstate->reg_cache, _jit);
#endif
		}

		cstate->cycles += lightrec_rec_cycles_of_opcode(cstate, elm->c);
	}

	for (i = 0; i < cstate->nb_local_branches; i++) {
		struct lightrec_branch *branch = &cstate->local_branches[i];

		pr_debug("Patch local branch to offset 0x%"PRIx32"\n",
			 branch->target << 2);

		if (branch->target == 0) {
			jit_patch_at(branch->branch, start_of_block);
			continue;
		}

		for (j = 0; j < cstate->nb_targets; j++) {
			if (cstate->targets[j].offset == branch->target) {
				jit_patch_at(branch->branch,
					     cstate->targets[j].label);
				break;
			}
		}

		if (j == cstate->nb_targets)
			pr_err("Unable to find branch target\n");
	}

	jit_ret();
	jit_epilog();

	new_fn = lightrec_emit_code(state, block, _jit, &new_code_size,
				    cstate->arena);
	if (!new_fn) {
		if (!ENABLE_THREADED_COMPILER)
			pr_err("Unable to compile block!\n");
		block->_jit = oldjit;
		jit_clear_state();
		_jit_destroy_state(_jit);
		return -ENOMEM;
	}

	c->next = NULL;
	c->block = block;
	c->oldjit = oldjit;
	c->old_fn = old_fn;
	c->new_fn = new_fn;
	c->old_code_size = old_code_size;
	c->new_code_size = new_code_size;
	c->fully_tagged = fully_tagged;
	c->nb_tagged = lightrec_block_nb_tagged(block);
	c->nb_targets = cstate->nb_targets;

	/* Resolve the inner entry points now: the labels go away with
	 * jit_clear_state() below. */
	for (i = 0; i < cstate->nb_targets; i++) {
		target = &cstate->targets[i];
		c->targets[i].offset = target->offset;
		c->targets[i].address = target->offset ? jit_address(target->label) : NULL;
	}

	if (ENABLE_DISASSEMBLER) {
		pr_debug("Compiling block at "PC_FMT"\n", block->pc);
		jit_disassemble();
	}

	jit_clear_state();

	return 0;
}

/* Drop a result the emulation thread does not want (the block died, or
 * the recompiler is being torn down). The block keeps its previous jit
 * state and function. */
void lightrec_discard_compiled(struct lightrec_state *state,
			       struct block *block,
			       struct lightrec_compiled *c)
{
	jit_state_t *newjit = block->_jit;

	block->_jit = c->oldjit;
	if (newjit && newjit != c->oldjit)
		_jit_destroy_state(newjit);
	lightrec_free_function(state, c->new_fn);
	lightrec_unregister(MEM_FOR_CODE, c->new_code_size);
}

/* Emulation-thread half of a compilation: publish the function in the
 * code LUT, retire the blocks it covers and the state it replaces. */
void lightrec_install_block(struct lightrec_state *state, struct block *block,
			    struct lightrec_compiled *c)
{
	struct block *dead_blocks[ARRAY_SIZE(((struct lightrec_cstate *)0)->targets)];
	u32 was_dead[ARRAY_SIZE(((struct lightrec_cstate *)0)->targets) / 8];
	struct lightrec_compiled_target *target;
	bool fully_tagged = c->fully_tagged;
	bool code_current, tags_current;
	struct block *block2;
	jit_state_t *oldjit = c->oldjit;
	void *old_fn = c->old_fn;
	unsigned int old_code_size = c->old_code_size;
	unsigned int i;
	u8 old_flags;
	u32 offset;

	if (ENABLE_THREADED_COMPILER && block_has_flag(block, BLOCK_IS_DEAD)) {
		/* The block was retired while it compiled: its old code is
		 * what lightrec_free_block() will release. */
		lightrec_discard_compiled(state, block, c);
		return;
	}

	block->function = c->new_fn;
	block->code_size = c->new_code_size;

	/* An opcode that ran for the first time since the worker was done has
	 * been tagged, and this code was made without the tag. The block stays
	 * marked, and off the LUT, for the dispatcher to compile it again. */
	tags_current = fully_tagged ||
		c->nb_tagged == lightrec_block_nb_tagged(block);
	if (tags_current)
		block_clear_flags(block, BLOCK_SHOULD_RECOMPILE);

	/* The code may have been overwritten while it was being compiled.
	 * Install the compiled function only if the block still matches
	 * the code in memory; otherwise install the resolver, which will
	 * re-validate the block and recompile it. */
	code_current = block->hash == lightrec_calculate_block_hash(block);

	if (code_current) {
		/* Add compiled function to the LUT */
		lut_write(state, lut_offset(state, block->pc),
			  tags_current ? block->function : NULL);

		/* Re-arm the per-word code check for the block's range;
		 * walks may have cleared it between the block's creation
		 * and the end of its compilation. */
		lightrec_mark_block_pages(state, block);
	} else {
		/* Leave the LUT entry empty: a non-empty entry would make
		 * the staleness check consider the block up-to-date. The
		 * next fetch re-validates it and recompiles. */
		lut_write(state, lut_offset(state, block->pc), NULL);
	}

	/* Detect old blocks that have been covered by the new one.
	 *
	 * Skipped entirely when the hash check above failed: a stale
	 * compilation must not install its inner entry points into the
	 * code LUT (they dispatch into machine code built from the
	 * overwritten bytes) and must not reap the covered blocks. The
	 * head entry was left empty above, so the next fetch
	 * re-validates and recompiles; the covered-block handling then
	 * runs on the fresh compilation. This matters most in DMA-only
	 * invalidation mode: the walk that raced this compilation
	 * cleared the per-word code bits, so the stores that overwrote
	 * the block skip both the inline LUT clear and the bitmap trip,
	 * and a stale inner entry installed here would never be
	 * scrubbed. */
	for (i = 0; code_current && ENABLE_THREADED_COMPILER &&
	     i < c->nb_targets; i++) {
		target = &c->targets[i];

		if (!target->offset)
			continue;

		offset = block->pc + target->offset * sizeof(u32);

		block2 = lightrec_find_block(state->block_cache, offset);
		if (block2) {
			/* No need to check if block2 is compilable - it must
			 * be, otherwise block wouldn't be compilable either */

			/* Set the "block dead" flag to prevent the dynarec from
			 * recompiling this block */
			old_flags = block_set_flags(block2, BLOCK_IS_DEAD);

			if (old_flags & BLOCK_IS_DEAD)
				was_dead[i / 32] |= BIT(i % 32);
			else
				was_dead[i / 32] &= ~BIT(i % 32);
		}

		dead_blocks[i] = block2;

		/* If block2 was pending for compilation, cancel it. If a
		 * worker is emitting it right now, that result is dropped
		 * at install time because block2 is dead. */
		if (block2)
			lightrec_recompiler_remove(state->rec, block2);
	}

	/* The covered blocks can have entry points that the new one lacks:
	 * these go with their code. */
	for (i = 0; code_current && i < c->nb_targets; i++) {
		target = &c->targets[i];

		if (!target->offset)
			continue;

		offset = block->pc + target->offset * sizeof(u32);
		block2 = ENABLE_THREADED_COMPILER ? dead_blocks[i] :
			lightrec_find_block(state->block_cache, offset);
		if (block2)
			remove_from_code_lut(state->block_cache, block2);
	}

	for (i = 0; code_current && i < c->nb_targets; i++) {
		target = &c->targets[i];

		if (!target->offset)
			continue;

		/* We know from now on that block2 (if present) isn't going to
		 * be installed. We can override the LUT entry with our new
		 * block's entry point. */
		offset = lut_offset(state, block->pc) + target->offset;
		lut_write(state, offset, target->address);

		if (ENABLE_THREADED_COMPILER) {
			block2 = dead_blocks[i];
		} else {
			offset = block->pc + target->offset * sizeof(u32);
			block2 = lightrec_find_block(state->block_cache, offset);
		}
		if (block2) {
			pr_debug("Reap block "X32_FMT" as it's covered by block "
				 X32_FMT"\n", block2->pc, block->pc);

			/* Finally, reap the block. */
			if (!ENABLE_THREADED_COMPILER) {
				lightrec_unregister_block(state->block_cache, block2);
				lightrec_free_block(state, block2);
			} else if (!(was_dead[i / 32] & BIT(i % 32))) {
				lightrec_reaper_add_block(state->reaper,
						    lightrec_reap_block,
						    block2);
			}
		}
	}

	if (fully_tagged)
		old_flags = block_set_flags(block, BLOCK_NO_OPCODE_LIST);

	if (fully_tagged && !(old_flags & BLOCK_NO_OPCODE_LIST)) {
		pr_debug("Block "PC_FMT" is fully tagged"
			 " - free opcode list\n", block->pc);

		if (ENABLE_THREADED_COMPILER) {
			lightrec_reaper_add(state->reaper,
					    lightrec_reap_opcode_list,
					    block->opcode_list);
		} else {
			lightrec_free_opcode_list(state, block->opcode_list);
		}
	}

	if (oldjit) {
		pr_debug("Block "X32_FMT" recompiled, reaping old jit context.\n",
			 block->pc);

		if (ENABLE_THREADED_COMPILER) {
			lightrec_reaper_add(state->reaper,
					    lightrec_reap_jit, oldjit);
			lightrec_reaper_add(state->reaper,
					    lightrec_reap_function, old_fn);
		} else {
			_jit_destroy_state(oldjit);
			lightrec_free_function(state, old_fn);
		}

		lightrec_unregister(MEM_FOR_CODE, old_code_size);
	}

	pr_debug("Blocks compiled: %u\n", ++state->nb_compile);
}

int lightrec_compile_block(struct lightrec_cstate *cstate,
			   struct block *block)
{
	struct lightrec_compiled *c = &cstate->results[0];
	int ret;

	ret = lightrec_compile_block_code(cstate, block, c);
	if (ret)
		return ret;

	lightrec_install_block(cstate->state, block, c);

	return 0;
}

static void lightrec_print_info(struct lightrec_state *state)
{
	if ((state->current_cycle & ~0xfffffff) != state->old_cycle_counter) {
		pr_info("Lightrec RAM usage: IR %u KiB, CODE %u KiB, "
			"MIPS %u KiB, TOTAL %u KiB, avg. IPI %f\n",
			lightrec_get_mem_usage(MEM_FOR_IR) / 1024,
			lightrec_get_mem_usage(MEM_FOR_CODE) / 1024,
			lightrec_get_mem_usage(MEM_FOR_MIPS_CODE) / 1024,
			lightrec_get_total_mem_usage() / 1024,
		       lightrec_get_average_ipi());
		state->old_cycle_counter = state->current_cycle & ~0xfffffff;
	}
}

/* No compiled code runs here. What a worker makes has the entry points inside
 * of the block as well, once installed. Where there is no place for the block
 * now, its code says so again as it runs. */
static void lightrec_renew_stale(struct lightrec_state *state)
{
	struct block *block = lightrec_find_block(state->block_cache,
						  state->stale_pc);

	state->stale = false;

	if (!block || !block_has_flag(block, BLOCK_SHOULD_RECOMPILE) ||
	    block_has_flag(block, BLOCK_IS_DEAD | BLOCK_NEVER_COMPILE))
		return;

	if (ENABLE_THREADED_COMPILER)
		lightrec_recompiler_add(state->rec, block);
	else
		/* (out of memory, the old code goes on) */
		lightrec_compile_block(state->cstate, block);
}

u32 lightrec_execute(struct lightrec_state *state, u32 pc, u32 target_cycle)
{
	s32 (*func)(struct lightrec_state *, u32, void *, s32) = (void *)state->dispatcher->function;
	void *block_trace;
	s32 cycles_delta;

	state->exit_flags = LIGHTREC_EXIT_NORMAL;

	/* Handle the cycle counter overflowing */
	if (unlikely(target_cycle < state->current_cycle))
		target_cycle = UINT_MAX;

	state->target_cycle = target_cycle;
	state->run_target = target_cycle;
	state->curr_pc = pc;

	if (unlikely(state->stale))
		lightrec_renew_stale(state);

	if (lightrec_wait_on(state, pc))
		return pc;

	do {
		block_trace = get_next_block_func(state, state->curr_pc);
		if (!block_trace)
			break;

		state->wait_loop = 0;
		state->wait_pc = state->curr_pc;
		state->wait_cycle = state->current_cycle;

		cycles_delta = state->target_cycle - state->current_cycle;

		cycles_delta = (*func)(state, state->curr_pc,
				       block_trace, cycles_delta);

		state->current_cycle = state->target_cycle - cycles_delta;

		if (likely(!(state->exit_flags & LIGHTREC_EXIT_CODE_INV)))
			break;

		/* A store is about to overwrite cached code; re-validate
		 * the affected blocks and resume at the store opcode. */
		lightrec_handle_code_inv(state);

		state->exit_flags = LIGHTREC_EXIT_NORMAL;
		state->target_cycle = state->run_target;
	} while (state->current_cycle < state->target_cycle);

	if (ENABLE_THREADED_COMPILER)
		lightrec_reaper_reap(state->reaper);

	if (LOG_LEVEL >= INFO_L)
		lightrec_print_info(state);

	return state->curr_pc;
}

u32 lightrec_run_interpreter(struct lightrec_state *state, u32 pc,
			     u32 target_cycle)
{
	struct block *block;

	state->exit_flags = LIGHTREC_EXIT_NORMAL;
	state->target_cycle = target_cycle;

	do {
		state->check_cycle_delta = state->target_cycle - state->current_cycle;

		block = lightrec_get_block(state, pc);
		if (!block)
			break;

		pc = state->emulate_block(state, block, pc);

		if (ENABLE_THREADED_COMPILER)
			lightrec_reaper_reap(state->reaper);

		/* As the recompiled code does: a block that asked to stop
		 * (an interrupt to see to, the frontend's idle wait, a
		 * break) stops the run. Free code's time stands still, so a
		 * loop of it that waits on the frontend would not reach the
		 * target. */
	} while (state->current_cycle < state->target_cycle &&
		 state->exit_flags == LIGHTREC_EXIT_NORMAL);

	if (LOG_LEVEL >= INFO_L)
		lightrec_print_info(state);

	return pc;
}

static void lightrec_reap_free_block(struct lightrec_state *state, void *data)
{
	lightrec_free_block(state, data);
}

void lightrec_free_block(struct lightrec_state *state, struct block *block)
{
	u8 old_flags;

	if (ENABLE_THREADED_COMPILER && state->rec) {
		/* A worker may still be emitting this block. Never wait for
		 * it: the free runs on a later reaper pass, once the slot that
		 * holds the block has been released. Any pending request is
		 * dropped first so no new worker can pick it up. */
		block_set_flags(block, BLOCK_IS_DEAD);
		lightrec_recompiler_remove(state->rec, block);

		if (lightrec_recompiler_block_busy(state->rec, block)) {
			lightrec_reaper_add_block(state->reaper,
					    lightrec_reap_free_block, block);
			return;
		}

		/* The slot is free, so any result for this block is already
		 * published: install (and discard) it before the block goes. */
		lightrec_recompiler_install(state->rec);
	}

	lightrec_unregister(MEM_FOR_MIPS_CODE, block->nb_ops * sizeof(u32));
	old_flags = block_set_flags(block, BLOCK_NO_OPCODE_LIST);

	if (!(old_flags & BLOCK_NO_OPCODE_LIST))
		lightrec_free_opcode_list(state, block->opcode_list);
	if (block->_jit)
		_jit_destroy_state(block->_jit);
	if (block->function) {
		lightrec_free_function(state, block->function);
		lightrec_unregister(MEM_FOR_CODE, block->code_size);
	}
	lightrec_free(state, MEM_FOR_IR, sizeof(*block), block);
}

struct lightrec_cstate * lightrec_create_cstate(struct lightrec_state *state)
{
	struct lightrec_cstate *cstate;

	cstate = lightrec_malloc(state, MEM_FOR_LIGHTREC, sizeof(*cstate));
	if (!cstate)
		return NULL;

	cstate->reg_cache = lightrec_regcache_init(state);
	if (!cstate->reg_cache) {
		lightrec_free(state, MEM_FOR_LIGHTREC, sizeof(*cstate), cstate);
		return NULL;
	}

	cstate->state = state;
	retro_atomic_int_init(&cstate->results[0].lent, 0);
	retro_atomic_int_init(&cstate->results[1].lent, 0);

	return cstate;
}

void lightrec_free_cstate(struct lightrec_cstate *cstate)
{
	lightrec_free_regcache(cstate->reg_cache);
	lightrec_free(cstate->state, MEM_FOR_LIGHTREC, sizeof(*cstate), cstate);
}

struct lightrec_state * lightrec_init(char *argv0,
				      const struct lightrec_mem_map *maps,
				      size_t nb,
				      const struct lightrec_ops *ops)
{
	const struct lightrec_mem_map *codebuf_map = &maps[PSX_MAP_CODE_BUFFER];
	const struct lightrec_mem_map *map;
	struct lightrec_mem_map codebuf_write;
	struct lightrec_state *state;
	uintptr_t addr;
	void *tlsf = NULL;
	bool with_32bit_lut = false, with_patch;
	u32 ram_size = maps[PSX_MAP_KERNEL_USER_RAM].length;
	size_t lut_size, lut_entries, walk_size, pages_size, state_size;

	/* Sanity-check ops */
	if (!ops || !ops->cop2_op || !ops->enable_ram) {
		pr_err("Missing callbacks in lightrec_ops structure\n");
		return NULL;
	}

	if (ops->cop2_notify)
		pr_debug("Optional cop2_notify callback in lightrec_ops\n");
	else
		pr_debug("No optional cop2_notify callback in lightrec_ops\n");

	if (ENABLE_CODE_BUFFER && nb > PSX_MAP_CODE_BUFFER
	    && codebuf_map->address) {
		codebuf_write = *codebuf_map;
		codebuf_write.address = (void *)((uintptr_t)codebuf_map->address
						 + (uintptr_t)ops->code_write_offset);

		if (!ENABLE_THREADED_COMPILER) {
			tlsf = tlsf_create_with_pool(codebuf_write.address,
						     codebuf_map->length);
			if (!tlsf) {
				pr_err("Unable to initialize code buffer\n");
				return NULL;
			}
		}

		if (__WORDSIZE == 64) {
			addr = (uintptr_t) codebuf_map->address + codebuf_map->length - 1;
			with_32bit_lut = addr == (u32) addr;
		}
	}

	/* patch memory's slots only while it is mapped */
	with_patch = nb > PSX_MAP_PATCH && maps[PSX_MAP_PATCH].length;
	lut_entries = lightrec_lut_entries(ram_size) +
		(with_patch ? PATCH_LUT_SIZE : 0);

	lut_size = lut_entries *
		(with_32bit_lut ? sizeof(u32) : sizeof(void *));
	walk_size = ram_size / 32;
	pages_size = (ram_size >> CODE_PAGE_SHIFT) * sizeof(u16);
	state_size = sizeof(*state) + lut_size + walk_size + pages_size;

	lightrec_heap_init();
	init_jit_with_debug(argv0, stdout);
#ifdef __arm__
	/* Blocks are jumped to and called at the addresses they are at, which
	 * do not say that they are Thumb code: they are not. */
	jit_cpu.thumb = 0;
#endif

	state = calloc(1, state_size);
	if (!state)
		goto err_finish_jit;

	lightrec_register(MEM_FOR_LIGHTREC, state_size);

	/* Keep the bitmap at a fixed offset for this JIT session, after the
	 * variable-length dispatch table. Native stores need no extra load. */
	state->ram_size = ram_size;
	state->code_walk_map = (u32 *)((u8 *)state->code_lut + lut_size);
	state->nb_blocks_in_page = (u16 *)((u8 *)state->code_walk_map + walk_size);

	state->code_lut_size = lut_entries;
	if (with_patch) {
		state->patch_code_map = calloc(1, PATCH_MEM_SIZE / 4);
		state->code_walk_kept = malloc(walk_size);
		if (!state->patch_code_map || !state->code_walk_kept)
			goto err_free_state;
	}

	state->tlsf = tlsf;
	state->with_32bit_lut = with_32bit_lut;
	state->load_target = LIGHTREC_LOAD_GPR;
	state->cycles_per_op = 2;
	state->cycles_per_op_mem = 0;

	state->block_cache = lightrec_blockcache_init(state);
	if (!state->block_cache)
		goto err_free_state;

	if (ENABLE_THREADED_COMPILER) {
		state->rec = lightrec_recompiler_init(state,
				(ENABLE_CODE_BUFFER && nb > PSX_MAP_CODE_BUFFER
				 && codebuf_map->address)
				? &codebuf_write : NULL);
		if (!state->rec)
			goto err_free_block_cache;

		state->reaper = lightrec_reaper_init(state);
		if (!state->reaper)
			goto err_free_recompiler;
	} else {
		state->cstate = lightrec_create_cstate(state);
		if (!state->cstate)
			goto err_free_block_cache;
	}

	state->nb_maps = nb;
	state->maps = maps;
	state->register_block = lightrec_register_block;
	state->emulate_block = lightrec_emulate_block;

	memcpy(&state->ops, ops, sizeof(*ops));

	state->dispatcher = generate_dispatcher(state);
	if (!state->dispatcher)
		goto err_free_reaper;

	state->c_wrapper_block = generate_wrapper(state, false);
	if (!state->c_wrapper_block)
		goto err_free_dispatcher;
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	if (state->ops.pgxp_cpu && state->ops.pgxp_alu)
		state->pgxp_live_wrapper = generate_wrapper(state, true);
#endif

	state->c_wrappers[C_WRAPPER_RW] = lightrec_rw_cb;
	state->c_wrappers[C_WRAPPER_STORE_WATCHED] = lightrec_store_watched_cb;
	state->c_wrappers[C_WRAPPER_WAIT_LOOP] = lightrec_wait_loop_cb;
	state->c_wrappers[C_WRAPPER_MEM_LB] = lightrec_mem_lb_cb;
	state->c_wrappers[C_WRAPPER_MEM_LBU] = lightrec_mem_lbu_cb;
	state->c_wrappers[C_WRAPPER_MEM_LH] = lightrec_mem_lh_cb;
	state->c_wrappers[C_WRAPPER_MEM_LHU] = lightrec_mem_lhu_cb;
	state->c_wrappers[C_WRAPPER_MEM_LW] = lightrec_mem_lw_cb;
	state->c_wrappers[C_WRAPPER_MEM_SB] = lightrec_mem_sb_cb;
	state->c_wrappers[C_WRAPPER_MEM_SH] = lightrec_mem_sh_cb;
	state->c_wrappers[C_WRAPPER_MEM_SW] = lightrec_mem_sw_cb;
	state->c_wrappers[C_WRAPPER_MEM_LWC2] = lightrec_mem_lwc2_cb;
	state->c_wrappers[C_WRAPPER_MEM_SWC2] = lightrec_mem_swc2_cb;
	state->c_wrappers[C_WRAPPER_MEM_LWL] = lightrec_mem_lwl_cb;
	state->c_wrappers[C_WRAPPER_MEM_LWR] = lightrec_mem_lwr_cb;
	state->c_wrappers[C_WRAPPER_MEM_SWL] = lightrec_mem_swl_cb;
	state->c_wrappers[C_WRAPPER_MEM_SWR] = lightrec_mem_swr_cb;
	state->c_wrappers[C_WRAPPER_RW_GENERIC] = lightrec_rw_generic_cb;
	state->c_wrappers[C_WRAPPER_HW_LB] = lightrec_hw_lb_cb;
	state->c_wrappers[C_WRAPPER_HW_LBU] = lightrec_hw_lbu_cb;
	state->c_wrappers[C_WRAPPER_HW_LH] = lightrec_hw_lh_cb;
	state->c_wrappers[C_WRAPPER_HW_LHU] = lightrec_hw_lhu_cb;
	state->c_wrappers[C_WRAPPER_HW_LW] = lightrec_hw_lw_cb;
	state->c_wrappers[C_WRAPPER_HW_SB] = lightrec_hw_sb_cb;
	state->c_wrappers[C_WRAPPER_HW_SH] = lightrec_hw_sh_cb;
	state->c_wrappers[C_WRAPPER_HW_SW] = lightrec_hw_sw_cb;
	state->c_wrappers[C_WRAPPER_MFC] = lightrec_mfc_cb;
	state->c_wrappers[C_WRAPPER_MTC] = lightrec_mtc_cb;
	state->c_wrappers[C_WRAPPER_PGXP_MFC2] = lightrec_pgxp_mfc2_cb;
	state->c_wrappers[C_WRAPPER_PGXP_MTC2] = lightrec_pgxp_mtc2_cb;
	state->c_wrappers[C_WRAPPER_CP] = lightrec_cp_cb;
	state->c_wrappers[C_WRAPPER_CP2_GTE] = lightrec_cp2_gte_cb;
	state->c_wrappers[C_WRAPPER_PGXP_CPU] = lightrec_pgxp_cpu_cb;
	state->c_wrappers[C_WRAPPER_PGXP_ADD] = lightrec_pgxp_add_cb;
	state->c_wrappers[C_WRAPPER_PGXP_SUB] = lightrec_pgxp_sub_cb;
	state->c_wrappers[C_WRAPPER_PGXP_OR] = lightrec_pgxp_or_cb;
	state->c_wrappers[C_WRAPPER_PGXP_ADDI] = lightrec_pgxp_addi_cb;
	state->c_wrappers[C_WRAPPER_PGXP_ANDI] = lightrec_pgxp_andi_cb;
	state->c_wrappers[C_WRAPPER_PGXP_SLL] = lightrec_pgxp_sll_cb;
	state->c_wrappers[C_WRAPPER_PGXP_SRL] = lightrec_pgxp_srl_cb;
	state->c_wrappers[C_WRAPPER_PGXP_SRA] = lightrec_pgxp_sra_cb;
	state->c_wrappers[C_WRAPPER_PGXP_MOV] = lightrec_pgxp_mov_cb;
	state->c_wrappers[C_WRAPPER_PGXP_AND] = lightrec_pgxp_and_cb;
	state->c_wrappers[C_WRAPPER_PGXP_SLT] = lightrec_pgxp_slt_cb;
	state->c_wrappers[C_WRAPPER_PGXP_SLTU] = lightrec_pgxp_sltu_cb;
	state->c_wrappers[C_WRAPPER_PGXP_LUI] = lightrec_pgxp_lui_cb;
	state->c_wrappers[C_WRAPPER_PGXP_ADDU_IDENTITY] =
		lightrec_pgxp_addu_identity_cb;
	state->c_wrappers[C_WRAPPER_CP2_SXY] = lightrec_cp2_sxy_cb;
	state->c_wrappers[C_WRAPPER_SXY_MOVE] = lightrec_sxy_move_cb;

	map = &maps[PSX_MAP_BIOS];
	state->offset_bios = (uintptr_t)map->address - map->pc;

	map = &maps[PSX_MAP_SCRATCH_PAD];
	state->offset_scratch = (uintptr_t)map->address - map->pc;

	map = &maps[PSX_MAP_HW_REGISTERS];
	state->offset_io = (uintptr_t)map->address - map->pc;

	map = &maps[PSX_MAP_KERNEL_USER_RAM];
	state->offset_ram = (uintptr_t)map->address - map->pc;

	/* The entire RAM window has host backing if it fits in main RAM,
	 * or if the host mapped the three adjacent retail mirrors. */
	state->mirrors_mapped = ram_size == RAM_WINDOW_SIZE ||
		((uintptr_t)maps[PSX_MAP_MIRROR1].address == (uintptr_t)map->address + ram_size &&
		 (uintptr_t)maps[PSX_MAP_MIRROR2].address == (uintptr_t)map->address + 2 * ram_size &&
		 (uintptr_t)maps[PSX_MAP_MIRROR3].address == (uintptr_t)map->address + 3 * ram_size);

	if (state->offset_bios == 0 &&
	    state->offset_scratch == 0 &&
	    state->offset_ram == 0 &&
	    state->offset_io == 0 &&
	    state->mirrors_mapped) {
		pr_info("Memory map is perfect. Emitted code will be best.\n");
	} else {
		pr_info("Memory map is sub-par. Emitted code will be slow.\n");
	}

	if (state->with_32bit_lut)
		pr_info("Using 32-bit LUT\n");

	return state;

err_free_dispatcher:
	lightrec_free_block(state, state->dispatcher);
err_free_reaper:
	if (ENABLE_THREADED_COMPILER)
		lightrec_reaper_destroy(state->reaper);
err_free_recompiler:
	if (ENABLE_THREADED_COMPILER) {
		lightrec_free_recompiler(state->rec);
		state->rec = NULL;
	} else {
		lightrec_free_cstate(state->cstate);
	}
err_free_block_cache:
	lightrec_free_block_cache(state->block_cache);
err_free_state:
	lightrec_unregister(MEM_FOR_LIGHTREC, state_size);
	free(state->patch_code_map);
	free(state->code_walk_kept);
	free(state);
err_finish_jit:
	finish_jit();
	lightrec_heap_deinit();
	if (ENABLE_CODE_BUFFER && tlsf)
		tlsf_destroy(tlsf);
	return NULL;
}

void lightrec_destroy(struct lightrec_state *state)
{
	/* Force a print info on destroy*/
	state->current_cycle = ~state->current_cycle;
	lightrec_print_info(state);

	/* Join the workers first so nothing below defers; the arenas stay
	 * up until every block has released its code. */
	if (ENABLE_THREADED_COMPILER)
		lightrec_recompiler_stop(state->rec);

	lightrec_free_block_cache(state->block_cache);
	lightrec_free_block(state, state->dispatcher);
	lightrec_free_block(state, state->c_wrapper_block);
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	if (state->pgxp_live_wrapper)
		lightrec_free_block(state, state->pgxp_live_wrapper);
#endif

	if (ENABLE_THREADED_COMPILER) {
		lightrec_reaper_destroy(state->reaper);
		lightrec_free_recompiler(state->rec);
		state->rec = NULL;
	} else {
		lightrec_free_cstate(state->cstate);
	}

	finish_jit();
	lightrec_heap_deinit();
	if (ENABLE_CODE_BUFFER && state->tlsf)
		tlsf_destroy(state->tlsf);

	lightrec_unregister(MEM_FOR_LIGHTREC, sizeof(*state) +
			    lut_elm_size(state) * state->code_lut_size +
			    state->ram_size / 32 +
			    (state->ram_size >> CODE_PAGE_SHIFT) * sizeof(u16));
	free(state->patch_code_map);
	free(state->code_walk_kept);
	free(state);
}

/* Code in patch memory is rewritten as a whole (a patch's code put in
 * again): when the written words hold compiled code, every LUT slot of
 * patch memory is cleared, and its blocks are re-validated against their
 * hash as they are next entered */
static void lightrec_invalidate_patch_mem(struct lightrec_state *state,
		u32 kaddr, u32 len)
{
	u32 w = (kaddr - PATCH_MEM_BASE) >> 2;
	u32 end = w + ((len + 3) >> 2);
	_Bool hit = 0;

	if (!state->patch_code_map)
		return;

	if (end > PATCH_MEM_SIZE / 4)
		end = PATCH_MEM_SIZE / 4;
	for (; w < end; w++) {
		if (state->patch_code_map[w]) {
			hit = 1;
			break;
		}
	}
	if (!hit)
		return;

	memset(lut_address(state, (state->ram_size + BIOS_SIZE) >> 2), 0,
	       (PATCH_MEM_SIZE >> 2) * lut_elm_size(state));
	memset(state->patch_code_map, 0, PATCH_MEM_SIZE / 4);
}

void lightrec_invalidate(struct lightrec_state *state, u32 addr, u32 len)
{
	u32 kaddr = kunseg(addr);
	u32 start, tail;

	if (!len)
		return;

	/* (it may be the loop that waits) */
	state->wait_loop = 0;

	if (state->patch_code_map && is_patch_mem(kaddr)) {
		lightrec_invalidate_patch_mem(state, kaddr & ~3u,
					      len + (kaddr & 3));
		return;
	}

	if (kaddr >= RAM_WINDOW_SIZE)
		return;

	/* Bound the guest span first, then fold real mirror aliases into
	 * physical RAM. Include the whole first word for a byte store. */
	if (len > RAM_WINDOW_SIZE - kaddr)
		len = RAM_WINDOW_SIZE - kaddr;
	len += kaddr & 3;
	start = (kaddr & (state->ram_size - 1)) & ~3u;

	if (len >= state->ram_size) {
		lightrec_invalidate_blocks_in_range(state->block_cache, 0, state->ram_size);
		return;
	}

	tail = state->ram_size - start;
	if (len > tail) {
		lightrec_invalidate_blocks_in_range(state->block_cache, 0, len - tail);
		len = tail;
	}
	lightrec_invalidate_blocks_in_range(state->block_cache, start, len);
}

void lightrec_invalidate_all(struct lightrec_state *state)
{
	u32 offset, nb;

	state->wait_loop = 0;

	for (offset = 0; offset < state->code_lut_size; offset += nb) {
		nb = state->code_lut_size - offset;
		if (nb > 1 << LUT_PART_SHIFT)
			nb = 1 << LUT_PART_SHIFT;
		if (!state->lut_used[offset >> LUT_PART_SHIFT])
			continue;
		state->lut_used[offset >> LUT_PART_SHIFT] = 0;
		memset(lut_address(state, offset), 0, nb * lut_elm_size(state));
	}

	if (state->patch_code_map)
		memset(state->patch_code_map, 0, PATCH_MEM_SIZE / 4);
}

void lightrec_forget_wait(struct lightrec_state *state)
{
	state->wait_loop = 0;
}

void lightrec_set_unsafe_opt_flags(struct lightrec_state *state, u32 flags)
{
	if ((flags ^ state->opt_flags) & LIGHTREC_OPT_INV_DMA_ONLY)
		lightrec_invalidate_all(state);

	state->opt_flags = flags;
}

void lightrec_set_exit_flags(struct lightrec_state *state, u32 flags)
{
	if (flags != LIGHTREC_EXIT_NORMAL) {
		state->exit_flags |= flags;
		state->target_cycle = state->current_cycle;
	}
}

u32 lightrec_exit_flags(struct lightrec_state *state)
{
	return state->exit_flags;
}

u32 lightrec_current_cycle_count(const struct lightrec_state *state)
{
	return state->current_cycle;
}

const u32 * lightrec_cycle_count(const struct lightrec_state *state)
{
	return &state->current_cycle;
}

void lightrec_access_done(struct lightrec_state *state, u32 cycles, bool stop)
{
	state->current_cycle = cycles;

	if (stop) {
		state->exit_flags |= LIGHTREC_EXIT_CHECK_INTERRUPT;
		state->target_cycle = cycles;
	} else if (state->target_cycle < cycles) {
		state->target_cycle = cycles;
	}
}

void lightrec_lower_target(struct lightrec_state *state, u32 cycles)
{
	if (state->exit_flags != LIGHTREC_EXIT_NORMAL
	    || cycles >= state->target_cycle)
		return;

	/* (the count at the last check stays what it was) */
	state->check_cycle_delta -= state->target_cycle - cycles;
	state->target_cycle = cycles;
	state->run_target = cycles;
}

u32 lightrec_last_check_cycle_count(const struct lightrec_state *state)
{
	return state->target_cycle - state->check_cycle_delta;
}

void lightrec_set_free_ranges(struct lightrec_state *state,
			      const u32 *lo, const u32 *len, unsigned int n)
{
	unsigned int i;

	if (n > 4)
		n = 4;
	if (n == state->nb_free) {
		for (i = 0; i < n; i++)
			if (kunseg(lo[i]) != state->free_lo[i]
			    || len[i] != state->free_len[i])
				break;
		if (i == n)
			return;
	}

	/* Every block is made again, with its flags as the ranges have
	 * them now: none made under the old ranges is left to be found */
	lightrec_free_all_code(state);
	for (i = 0; i < n; i++) {
		state->free_lo[i]  = kunseg(lo[i]);
		state->free_len[i] = len[i];
	}
	state->nb_free = n;

	/* The ranges are looked at only while there are any */
	state->register_block = n ? lightrec_register_block_free
				  : lightrec_register_block;
	state->emulate_block = n ? lightrec_emulate_block_free
				 : lightrec_emulate_block;
}

const u8 * lightrec_free_flag(const struct lightrec_state *state)
{
	return &state->in_free;
}

_Bool lightrec_in_free_block(const struct lightrec_state *state, u32 *cycle)
{
	/* a compiled free block counts no cycles: its time is the count's */
	if (state->in_free && cycle)
		*cycle = state->in_free == LIGHTREC_IN_FREE_COMPILED
			? state->current_cycle : state->free_cycle;
	return state->in_free != 0;
}

void lightrec_reset_free_cycle_count(struct lightrec_state *state, u32 cycles)
{
	lightrec_reset_cycle_count(state, cycles);
	if (state->in_free)
		state->free_cycle = cycles;
}

void lightrec_reset_cycle_count(struct lightrec_state *state, u32 cycles)
{
	state->current_cycle = cycles;

	if (state->target_cycle < cycles)
		state->target_cycle = cycles;
}

void lightrec_set_target_cycle_count(struct lightrec_state *state, u32 cycles)
{
	if (state->exit_flags == LIGHTREC_EXIT_NORMAL) {
		if (cycles < state->current_cycle)
			cycles = state->current_cycle;

		state->target_cycle = cycles;
	}
}

struct lightrec_registers * lightrec_get_registers(struct lightrec_state *state)
{
	return &state->regs;
}

void lightrec_free_all_code(struct lightrec_state *state)
{
	if (ENABLE_THREADED_COMPILER) {
		lightrec_recompiler_pause(state->rec);
		lightrec_reaper_reap(state->reaper);
	}

	lightrec_invalidate_all(state);
	lightrec_free_all_blocks(state->block_cache);

	if (ENABLE_THREADED_COMPILER)
		lightrec_recompiler_unpause(state->rec);
}

void lightrec_set_mem_cycle_penalty(struct lightrec_state *state, u32 cycles)
{
	if (state->cycles_per_op_mem == cycles)
		return;

	state->cycles_per_op_mem = cycles;

	/* Cycle counts are baked into compiled blocks. */
	lightrec_free_all_code(state);
}

void lightrec_set_cycles_per_opcode(struct lightrec_state *state, u32 cycles)
{
	if (state->cycles_per_op == cycles)
		return;

	state->cycles_per_op = cycles;

	lightrec_free_all_code(state);
}
