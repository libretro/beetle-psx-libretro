// SPDX-License-Identifier: LGPL-2.1-or-later
/*
 * Copyright (C) 2014-2021 Paul Cercueil <paul@crapouillou.net>
 */

#include "arch.h"
#include "blockcache.h"
#include "debug.h"
#include "disassembler.h"
#include "emitter.h"
#include "lightning-wrapper.h"
#include "optimizer.h"
#include "regcache.h"

#include <stdbool.h>
#include <stddef.h>

#define LIGHTNING_UNALIGNED_32BIT 4

typedef void (*lightrec_rec_func_t)(struct lightrec_cstate *, const struct block *, u16);

/* Forward declarations */
static void rec_SPECIAL(struct lightrec_cstate *state, const struct block *block, u16 offset);
static void rec_REGIMM(struct lightrec_cstate *state, const struct block *block, u16 offset);
static void rec_CP0(struct lightrec_cstate *state, const struct block *block, u16 offset);
static void rec_CP2(struct lightrec_cstate *state, const struct block *block, u16 offset);
static void rec_META(struct lightrec_cstate *state, const struct block *block, u16 offset);
static void rec_pgxp_addu_identity(struct lightrec_cstate *state,
		const struct block *block, u16 offset);
static void rec_cp2_do_mtc2(struct lightrec_cstate *state,
			    const struct block *block, u16 offset, u8 reg, u8 in_reg);
static void rec_pgxp_move(struct lightrec_cstate *cstate,
			  const struct block *block, const void *from,
			  u8 from_no, const void *to, u8 to_no, u32 drop);
static void rec_cp2_word_mfc2(struct lightrec_cstate *state,
			      const struct block *block, u8 reg, u8 out_reg);
static void rec_cp2_word_mtc2(struct lightrec_cstate *state,
			      const struct block *block, u8 reg, u8 in_reg);
static void rec_cp2_word_ctc2(struct lightrec_cstate *state,
			      const struct block *block, u8 reg, u8 in_reg);
/* A move of this data register goes through cop2_notify (a control
 * register's: pass 0) */
static bool rec_cop2_notified(const struct lightrec_cstate *state, u8 reg)
{
	const struct lightrec_ops *ops = &state->state->ops;

	return ops->cop2_notify
		&& (!ops->cop2_notify_sxy || (reg >= 12 && reg <= 15));
}

static void rec_cp2_do_mfc2(struct lightrec_cstate *state,
			    const struct block *block, u16 offset,
			    u8 reg, u8 out_reg);

/* A move from a coprocessor that the next opcode does not see yet, or never:
 * the wrapper keeps its value apart from the register (rec_mfc()) */
static bool rec_mfc_is_delayed(const struct lightrec_cstate *state,
			       const struct opcode *op)
{
	return opcode_is_mfc(op->c) &&
		(op_flag_load_discard(op->flags) ||
		 (op_flag_load_delay(op->flags) && !state->no_load_delay));
}

static void
lightrec_jump_to_fn(jit_state_t *_jit, void (*fn)(void))
{
	/* Prevent jit_jmpi() from using our cycles register as a temporary */
	jit_live(LIGHTREC_REG_CYCLE);

	jit_patch_abs(jit_jmpi(), fn);
}

static void
lightrec_jump_to_eob(struct lightrec_cstate *state, jit_state_t *_jit)
{
	lightrec_jump_to_fn(_jit, state->state->eob_wrapper_func);
}

/* To the block at a pc that is known, with JIT_V0 holding it: what the
 * dispatcher does, short of finding the address of the pc's entry in the
 * code LUT, and with a jump of its own for the host to predict. The entry
 * is read each time: it is all that has to change with the code. */
static void
lightrec_jump_to_pc(struct lightrec_cstate *state, jit_state_t *_jit, u32 pc)
{
	const struct lightrec_state *lrec = state->state;
	s32 offset = lightrec_offset(code_lut)
		+ lut_offset(lrec, pc) * lut_elm_size(lrec);
	jit_node_t *to_eob, *to_eob2;

	if (lightrec_store_next_pc() || state->exits || !pc_has_lut(lrec, pc)) {
		lightrec_jump_to_eob(state, _jit);
		return;
	}

	jit_live(JIT_V0);
	to_eob = jit_blei(LIGHTREC_REG_CYCLE, 0);

	if (lut_is_32bit(lrec))
		jit_ldxi_ui(JIT_V1, LIGHTREC_REG_STATE, offset);
	else
		jit_ldxi(JIT_V1, LIGHTREC_REG_STATE, offset);
	to_eob2 = jit_beqi(JIT_V1, 0);

	jit_stxi_i(lightrec_offset(curr_pc), LIGHTREC_REG_STATE, JIT_V0);
	jit_stxi_i(lightrec_offset(check_cycle_delta), LIGHTREC_REG_STATE,
		   LIGHTREC_REG_CYCLE);
	if (!arch_has_fast_mask())
		jit_movi(JIT_R1, 0x1fffffff);

	jit_live(LIGHTREC_REG_CYCLE);
	jit_live(JIT_V0);
	jit_jmpr(JIT_V1);

	jit_patch(to_eob);
	jit_patch(to_eob2);
	jit_live(JIT_V0);
	lightrec_jump_to_eob(state, _jit);
}

static void
lightrec_jump_to_ds_check(struct lightrec_cstate *state, jit_state_t *_jit)
{
	lightrec_jump_to_fn(_jit, state->state->ds_check_func);
}

static void update_ra_register(struct regcache *reg_cache, jit_state_t *_jit,
			       u8 ra_reg, u32 pc, u32 link)
{
	u8 link_reg;

	link_reg = lightrec_alloc_reg_out(reg_cache, _jit, ra_reg, 0);
	lightrec_load_imm(reg_cache, _jit, link_reg, pc, link);
	lightrec_free_reg(reg_cache, link_reg);
}

static void lightrec_emit_end_of_block(struct lightrec_cstate *state,
				       const struct block *block, u16 offset,
				       s8 reg_new_pc, u32 imm, u8 ra_reg,
				       u32 link, bool update_cycles)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	const struct opcode *op = &block->opcode_list[offset],
			    *ds = get_delay_slot(block->opcode_list, offset);
	u32 cycles = state->cycles + lightrec_rec_cycles_of_opcode(state, op->c);
	bool has_ds = has_delay_slot(op->c);
	bool early = opcode_has_load_delay(op->c) && op_flag_load_early(op->flags);

	jit_note(__FILE__, __LINE__);

	if (link && ra_reg != reg_new_pc)
		update_ra_register(reg_cache, _jit, ra_reg, block->pc, link);

	if (reg_new_pc < 0)
		lightrec_load_next_pc_imm(reg_cache, _jit, block->pc, imm);
	else
		lightrec_load_next_pc(reg_cache, _jit, reg_new_pc);

	if (link && ra_reg == reg_new_pc) {
		/* Handle the special case: JALR $r0, $r0
		 * In that case the target PC should be the old value of the
		 * register. */
		update_ra_register(reg_cache, _jit, ra_reg, block->pc, link);
	}

	if (has_ds && !op_flag_no_ds(op->flags) && !op_flag_local_branch(op->flags)) {
		cycles += lightrec_rec_cycles_of_opcode(state, ds->c);

		/* Recompile the delay slot */
		if (ds->c.opcode)
			lightrec_rec_opcode(state, block, offset + 1);
	}

	/* Clean the remaining registers */
	lightrec_clean_regs(reg_cache, _jit);

	if (cycles && update_cycles) {
		jit_subi(LIGHTREC_REG_CYCLE, LIGHTREC_REG_CYCLE, cycles);
		pr_debug("EOB: %"PRIu32" cycles\n", cycles);
	}

	if (early || (has_ds && op_flag_load_delay(ds->flags)
		      && opcode_has_load_delay(ds->c) && !state->no_load_delay)) {
		/* If the delay slot is a load opcode, its target register
		 * will be written after the first opcode of the target is
		 * executed. Handle this by jumping to a special section of
		 * the dispatcher. It expects the loaded value to be in
		 * REG_TEMP, and the target register number to be in JIT_V1.*/
		jit_movi(JIT_V1, (early ? op : ds)->c.i.rt |
			 (state->free_block ? LIGHTREC_LOAD_FROM_FREE : 0));

		lightrec_jump_to_ds_check(state, _jit);
	} else if (reg_new_pc < 0) {
		lightrec_jump_to_pc(state, _jit, imm);
	} else {
		lightrec_jump_to_eob(state, _jit);
	}

	lightrec_regcache_reset(reg_cache);
}

void lightrec_emit_jump_to_interpreter(struct lightrec_cstate *state,
				       const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;

	lightrec_clean_regs(reg_cache, _jit);

	/* Call the interpreter with the block's address in JIT_V1 and the
	 * PC (which might have an offset) in JIT_V0. */
	lightrec_load_imm(reg_cache, _jit, JIT_V0, block->pc,
			  block->pc + (offset << 2));
	if (lightrec_store_next_pc()) {
	      jit_stxi_i(lightrec_offset(next_pc), LIGHTREC_REG_STATE, JIT_V0);
	}

	jit_movi(JIT_V1, (uintptr_t)block);

	jit_subi(LIGHTREC_REG_CYCLE, LIGHTREC_REG_CYCLE, state->cycles);
	lightrec_jump_to_fn(_jit, state->state->interpreter_func);
}

static void lightrec_emit_eob(struct lightrec_cstate *state,
			      const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;

	lightrec_clean_regs(reg_cache, _jit);

	lightrec_load_imm(reg_cache, _jit, JIT_V0, block->pc,
			  block->pc + (offset << 2));
	if (lightrec_store_next_pc()) {
	      jit_stxi_i(lightrec_offset(next_pc), LIGHTREC_REG_STATE, JIT_V0);
	}

	jit_subi(LIGHTREC_REG_CYCLE, LIGHTREC_REG_CYCLE, state->cycles);

	lightrec_jump_to_pc(state, _jit, block->pc + (offset << 2));
}

static void rec_special_JR(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);
	lightrec_emit_end_of_block(state, block, offset, c.r.rs, 0, 31, 0, true);
}

static void rec_special_JALR(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);
	lightrec_emit_end_of_block(state, block, offset, c.r.rs, 0, c.r.rd,
				   c.r.rd ? get_branch_pc(block, offset, 2) : 0,
				   true);
}

static void call_to_c_wrapper(struct lightrec_cstate *state,
			      const struct block *block, u32 arg,
			      enum c_wrappers wrapper);

/* Whether the opcodes from target to the branch back to it at offset are a
 * loop that only waits: it loads, works out whether to go on and changes
 * nothing. Every turn of it is like the one before then, while what it loads
 * is: nothing it reads is left by the turn before. addr is given the loads'
 * registers and offsets, or their addresses where the loop makes them. */
struct wait_load {
	u32 addr;
	u8 rs;		/* 0: addr is the address */
};

static bool rec_wait_loop(const struct lightrec_cstate *state,
			  const struct block *block, u16 target, u16 offset,
			  struct wait_load *loads, u32 *loop)
{
	const struct opcode *op;
	u32 values[32], known = BIT(0), written = 0, late = 0, reads = 0;
	u32 cycles = 0, nb = 0, last = offset, all_written = 0;
	unsigned int i;
	u64 mask;
	u8 reg;

	if (!state->state->ops.wait_load || state->free_block)
		return false;

	op = &block->opcode_list[offset];
	if (!op_flag_no_ds(op->flags))
		last++;
	if (last - target >= 16)
		return false;

	for (i = target; i <= last; i++)
		all_written |= (u32)opcode_write_mask(block->opcode_list[i].c);
	all_written &= ~BIT(0);
	values[0] = 0;

	for (i = target; i <= last; i++) {
		union code c = block->opcode_list[i].c;
		u32 flags = block->opcode_list[i].flags, value = 0;
		bool is_known = false, load = false;

		if (op_flag_load_delay(flags) || op_flag_load_early(flags)
		    || op_flag_load_discard(flags))
			return false;

		cycles += lightrec_rec_cycles_of_opcode(state, c);
		if (!c.opcode)
			goto next;

		switch (c.i.op) {
		case OP_LUI:
			is_known = true;
			value = (u32)c.i.imm << 16;
			break;
		case OP_ORI:
			is_known = known & BIT(c.i.rs);
			if (is_known)
				value = values[c.i.rs] | c.i.imm;
			break;
		case OP_ADDIU:
			is_known = known & BIT(c.i.rs);
			if (is_known)
				value = values[c.i.rs] + (u32)(s32)(s16)c.i.imm;
			break;
		case OP_ANDI:
		case OP_XORI:
		case OP_SLTI:
		case OP_SLTIU:
			break;
		case OP_LB:
		case OP_LBU:
		case OP_LH:
		case OP_LHU:
		case OP_LW:
			if (nb == LIGHTREC_WAIT_LOADS)
				return false;
			load = true;
			loads[nb].addr = (u32)(s32)(s16)c.i.imm;
			if (known & BIT(c.i.rs)) {
				loads[nb].rs = 0;
				loads[nb].addr += values[c.i.rs];
			} else if (all_written & BIT(c.i.rs)) {
				/* (a pointer it has loaded) */
				return false;
			} else {
				loads[nb].rs = c.i.rs;
			}
			nb++;
			break;
		case OP_META:
			if (c.m.op != OP_META_MOV && c.m.op != OP_META_EXTC
			    && c.m.op != OP_META_EXTS && c.m.op != OP_META_COM)
				return false;
			break;
		case OP_SPECIAL:
			switch (c.r.op) {
			case OP_SPECIAL_SLL:
			case OP_SPECIAL_SRL:
			case OP_SPECIAL_SRA:
			case OP_SPECIAL_SLLV:
			case OP_SPECIAL_SRLV:
			case OP_SPECIAL_SRAV:
			case OP_SPECIAL_ADDU:
			case OP_SPECIAL_SUBU:
			case OP_SPECIAL_AND:
			case OP_SPECIAL_OR:
			case OP_SPECIAL_XOR:
			case OP_SPECIAL_NOR:
			case OP_SPECIAL_SLT:
			case OP_SPECIAL_SLTU:
				break;
			default:
				return false;
			}
			break;
		case OP_J:
		case OP_BEQ:
		case OP_BNE:
		case OP_BLEZ:
		case OP_BGTZ:
		case OP_REGIMM:
			if (i != offset || (c.i.op == OP_REGIMM
			    && c.r.rt != OP_REGIMM_BLTZ && c.r.rt != OP_REGIMM_BGEZ))
				return false;
			break;
		default:
			return false;
		}

		for (reg = 1, reads = 0; reg < 32; reg++) {
			if (opcode_reads_register(c, reg))
				reads |= BIT(reg);
		}
		/* A register that a turn writes, and reads before that (or
		 * right after a load to it): the turn before's */
		if (reads & all_written & (~written | late))
			return false;
next:
		mask = c.opcode ? opcode_write_mask(c) : 0;
		if (mask >> 32)
			return false;
		written |= (u32)mask;
		late = load ? (u32)mask : 0;
		known &= ~(u32)mask | BIT(0);
		if (is_known && c.i.rt) {
			known |= BIT(c.i.rt);
			values[c.i.rt] = value;
		}
	}

	if (!cycles || cycles > 0xff)
		return false;

	*loop = LIGHTREC_WAIT_LOOP(cycles, nb, block->pc + (offset << 2));
	return true;
}

/* At a loop's branch back, taken, with every register stored. Where many
 * turns are left before the code stops, ask how many can be passed. */
static void rec_wait_loop_end(struct lightrec_cstate *state,
			      const struct block *block, u16 target, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	struct wait_load loads[LIGHTREC_WAIT_LOADS];
	jit_state_t *_jit = block->_jit;
	jit_node_t *to_end;
	unsigned int i;
	u32 loop;
	u8 tmp;

	if (!rec_wait_loop(state, block, target, offset, loads, &loop))
		return;

	jit_note(__FILE__, __LINE__);

	lightrec_regcache_reset(reg_cache);
	to_end = jit_blei(LIGHTREC_REG_CYCLE, 2 * LIGHTREC_WAIT_CYCLES(loop));

	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
	for (i = 0; i < LIGHTREC_WAIT_NB(loop); i++) {
		if (loads[i].rs) {
			jit_ldxi_i(tmp, LIGHTREC_REG_STATE,
				   lightrec_offset(regs.gpr) + loads[i].rs * 4);
			if (loads[i].addr)
				jit_addi(tmp, tmp, (s32)loads[i].addr);
		} else {
			jit_movi(tmp, (s32)loads[i].addr);
		}
		jit_stxi_i(lightrec_offset(wait_addr) + i * 4,
			   LIGHTREC_REG_STATE, tmp);
	}
	jit_movi(tmp, (s32)(block->pc + ((u32)target << 2)));
	jit_stxi_i(lightrec_offset(wait_target_pc), LIGHTREC_REG_STATE, tmp);
	lightrec_free_reg(reg_cache, tmp);

	call_to_c_wrapper(state, block, loop, C_WRAPPER_WAIT_LOOP);
	lightrec_regcache_reset(reg_cache);

	jit_patch(to_end);
}

static void rec_J(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	const struct opcode *op = &block->opcode_list[offset],
			    *ds = get_delay_slot(block->opcode_list, offset);
	union code c = op->c;
	u32 target = (block->pc & 0xf0000000) | (c.j.imm << 2);

	_jit_name(block->_jit, __func__);

	/* A jump to a target inside the same block is compiled as a local
	 * branch, like the conditional branches: a forward jump is a plain
	 * unconditional branch, and a backward jump (a loop, most commonly
	 * an idle loop jumping to its own first opcode) loops directly
	 * while the cycle budget lasts and only goes through the
	 * dispatcher when it runs out. The semantics are identical to the
	 * dispatcher path: the cycle counter is reloaded from the state
	 * after every C call, so a hardware access that flags an exit
	 * zeroes the remaining budget and the back-edge check falls
	 * through to the dispatcher exactly like the dispatcher's own
	 * check would. */
	if (op_flag_local_branch(op->flags)) {
		s32 target_offset = ((s32)(target - block->pc)) >> 2;
		bool is_forward = target_offset > (s32)offset;
		int op_cycles = lightrec_rec_cycles_of_opcode(state, op->c);
		u32 cycles = state->cycles + op_cycles;
		struct lightrec_branch *branch;

		jit_note(__FILE__, __LINE__);

		if (!op_flag_no_ds(op->flags))
			cycles += lightrec_rec_cycles_of_opcode(state, ds->c);

		state->cycles = -op_cycles;

		if (cycles)
			jit_subi(LIGHTREC_REG_CYCLE, LIGHTREC_REG_CYCLE, cycles);

		/* Recompile the delay slot */
		if (!op_flag_no_ds(op->flags) && ds->opcode) {
			state->no_load_delay = true;
			lightrec_rec_opcode(state, block, offset + 1);
		}

		/* Clean remaining registers */
		lightrec_clean_regs(reg_cache, _jit);

		pr_debug("Adding local branch to offset 0x%"PRIx32"\n",
			 target_offset << 2);
		branch = &state->local_branches[state->nb_local_branches++];
		branch->target = target_offset;

		if (is_forward)
			branch->branch = jit_b();
		else {
			rec_wait_loop_end(state, block, (u16)target_offset, offset);
			/* A back-edge is a cycle-budget check point */
			jit_stxi_i(lightrec_offset(check_cycle_delta),
				   LIGHTREC_REG_STATE, LIGHTREC_REG_CYCLE);
			branch->branch = jit_bgti(LIGHTREC_REG_CYCLE, 0);
		}

		if (!is_forward) {
			/* The cycle budget ran out: exit via the
			 * dispatcher. The delay slot was already
			 * recompiled above; the local-branch flag makes
			 * the end-of-block emission skip it. */
			state->no_load_delay = true;
			lightrec_emit_end_of_block(state, block, offset, -1,
						   target, 31, 0, false);
		}

		return;
	}

	lightrec_emit_end_of_block(state, block, offset, -1, target,
				   31, 0, true);
}

static void rec_JAL(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);
	lightrec_emit_end_of_block(state, block, offset, -1,
				   (block->pc & 0xf0000000) | (c.j.imm << 2),
				   31, get_branch_pc(block, offset, 2), true);
}

static void lightrec_do_early_unload(struct lightrec_cstate *state,
				     const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	const struct opcode *op = &block->opcode_list[offset];
	jit_state_t *_jit = block->_jit;
	unsigned int i;
	u8 reg;
	struct {
		u8 reg, op;
	} reg_ops[3] = {
		{ op->r.rd, LIGHTREC_FLAGS_GET_RD(op->flags), },
		{ op->i.rt, LIGHTREC_FLAGS_GET_RT(op->flags), },
		{ op->i.rs, LIGHTREC_FLAGS_GET_RS(op->flags), },
	};

	for (i = 0; i < ARRAY_SIZE(reg_ops); i++) {
		reg = reg_ops[i].reg;

		switch (reg_ops[i].op) {
		case LIGHTREC_REG_UNLOAD:
			lightrec_clean_reg_if_loaded(reg_cache, _jit, reg, true);
			break;

		case LIGHTREC_REG_DISCARD:
			lightrec_discard_reg_if_loaded(reg_cache, reg);
			break;

		case LIGHTREC_REG_CLEAN:
			lightrec_clean_reg_if_loaded(reg_cache, _jit, reg, false);
			break;
		default:
			break;
		};
	}
}

static void rec_b(struct lightrec_cstate *state, const struct block *block, u16 offset,
		  jit_code_t code, jit_code_t code2, u32 link, bool unconditional, bool bz)
{
	struct regcache *reg_cache = state->reg_cache;
	struct regcache_snapshot regs_backup;
	jit_state_t *_jit = block->_jit;
	struct lightrec_branch *branch;
	const struct opcode *op = &block->opcode_list[offset],
			    *ds = get_delay_slot(block->opcode_list, offset);
	bool is_forward = (s16)op->i.imm >= 0;
	int op_cycles = lightrec_rec_cycles_of_opcode(state, op->c);
	u32 target_offset, cycles = state->cycles + op_cycles;
	bool no_indirection = false;
	jit_node_t *addr = NULL;
	u32 next_pc;
	u8 rs, rt;

	jit_note(__FILE__, __LINE__);

	if (!op_flag_no_ds(op->flags))
		cycles += lightrec_rec_cycles_of_opcode(state, ds->c);

	state->cycles = -op_cycles;

	if (!unconditional) {
		rs = lightrec_alloc_reg_in(reg_cache, _jit, op->i.rs, REG_EXT);
		rt = bz ? 0 : lightrec_alloc_reg_in(reg_cache,
						    _jit, op->i.rt, REG_EXT);

		/* Unload dead registers before evaluating the branch */
		if (OPT_EARLY_UNLOAD)
			lightrec_do_early_unload(state, block, offset);

		if (op_flag_local_branch(op->flags) &&
		    (op_flag_no_ds(op->flags) || !ds->opcode) &&
		    is_forward && !link && !lightrec_has_dirty_regs(reg_cache))
			no_indirection = true;

		if (no_indirection)
			pr_debug("Using no indirection for branch at offset 0x%hx\n", offset << 2);
	}

	if (cycles)
		jit_subi(LIGHTREC_REG_CYCLE, LIGHTREC_REG_CYCLE, cycles);

	if (!unconditional) {
		/* Generate the branch opcode */
		if (!no_indirection)
			addr = jit_new_node_pww(code, NULL, rs, rt);

		lightrec_free_regs(reg_cache);
		lightrec_regcache_enter_branch(reg_cache, &regs_backup);
	}

	if (op_flag_local_branch(op->flags)) {
		/* The delay slot sees the new $ra, and can replace it */
		if (link)
			update_ra_register(reg_cache, _jit, 31, block->pc, link);

		/* Recompile the delay slot */
		if (!op_flag_no_ds(op->flags) && ds->opcode) {
			/* Never handle load delays with local branches. */
			state->no_load_delay = true;
			lightrec_rec_opcode(state, block, offset + 1);
		}

		/* Clean remaining registers */
		lightrec_clean_regs(reg_cache, _jit);

		target_offset = offset + 1 + (s16)op->i.imm
			- !!op_flag_no_ds(op->flags);
		pr_debug("Adding local branch to offset 0x%"PRIx32"\n",
			 target_offset << 2);
		branch = &state->local_branches[
			state->nb_local_branches++];

		branch->target = target_offset;

		if (no_indirection)
			branch->branch = jit_new_node_pww(code2, NULL, rs, rt);
		else if (is_forward)
			branch->branch = jit_b();
		else {
			if (!link)
				rec_wait_loop_end(state, block,
						  (u16)target_offset, offset);
			/* A back-edge is a cycle-budget check point */
			jit_stxi_i(lightrec_offset(check_cycle_delta),
				   LIGHTREC_REG_STATE, LIGHTREC_REG_CYCLE);
			branch->branch = jit_bgti(LIGHTREC_REG_CYCLE, 0);
		}
	}

	if (!op_flag_local_branch(op->flags) || !is_forward) {
		next_pc = get_branch_pc(block, offset, 1 + (s16)op->i.imm);
		state->no_load_delay = op_flag_local_branch(op->flags);
		lightrec_emit_end_of_block(state, block, offset, -1, next_pc, 31,
					   op_flag_local_branch(op->flags) ? 0 : link,
					   false);
	}

	if (!unconditional) {
		if (!no_indirection)
			jit_patch(addr);

		lightrec_regcache_leave_branch(reg_cache, &regs_backup);

		if (bz && link)
			update_ra_register(reg_cache, _jit, 31, block->pc, link);

		if (!op_flag_no_ds(op->flags) && ds->opcode) {
			state->no_load_delay = true;
			lightrec_rec_opcode(state, block, offset + 1);
		}
	}
}

static void rec_BNE(struct lightrec_cstate *state,
		    const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);

	if (c.i.rt == 0)
		rec_b(state, block, offset, jit_code_beqi, jit_code_bnei, 0, false, true);
	else
		rec_b(state, block, offset, jit_code_beqr, jit_code_bner, 0, false, false);
}

static void rec_BEQ(struct lightrec_cstate *state,
		    const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);

	if (c.i.rt == 0)
		rec_b(state, block, offset, jit_code_bnei, jit_code_beqi, 0, c.i.rs == 0, true);
	else
		rec_b(state, block, offset, jit_code_bner, jit_code_beqr, 0, c.i.rs == c.i.rt, false);
}

static void rec_BLEZ(struct lightrec_cstate *state,
		     const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);
	rec_b(state, block, offset, jit_code_bgti, jit_code_blei, 0, c.i.rs == 0, true);
}

static void rec_BGTZ(struct lightrec_cstate *state,
		     const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_b(state, block, offset, jit_code_blei, jit_code_bgti, 0, false, true);
}

static void rec_regimm_BLTZ(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_b(state, block, offset, jit_code_bgei, jit_code_blti, 0, false, true);
}

static void rec_regimm_BLTZAL(struct lightrec_cstate *state,
			      const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_b(state, block, offset, jit_code_bgei, jit_code_blti,
	      get_branch_pc(block, offset, 2), false, true);
}

static void rec_regimm_BGEZ(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);
	rec_b(state, block, offset, jit_code_blti, jit_code_bgei, 0, !c.i.rs, true);
}

static void rec_regimm_BGEZAL(struct lightrec_cstate *state,
			      const struct block *block, u16 offset)
{
	const struct opcode *op = &block->opcode_list[offset];
	_jit_name(block->_jit, __func__);
	rec_b(state, block, offset, jit_code_blti, jit_code_bgei,
	      get_branch_pc(block, offset, 2),
	      !op->i.rs, true);
}

static void rec_alloc_rs_rd(struct regcache *reg_cache,
			    jit_state_t *_jit,
			    const struct opcode *op,
			    u8 rs, u8 rd,
			    u8 in_flags, u8 out_flags,
			    u8 *rs_out, u8 *rd_out)
{
	bool unload, discard;
	u32 unload_flags;

	if (OPT_EARLY_UNLOAD) {
		unload_flags = LIGHTREC_FLAGS_GET_RS(op->flags);
		unload = unload_flags == LIGHTREC_REG_UNLOAD;
		discard = unload_flags == LIGHTREC_REG_DISCARD;
	}

	if (OPT_EARLY_UNLOAD && rs && rd != rs && (unload || discard)) {
		rs = lightrec_alloc_reg_in(reg_cache, _jit, rs, in_flags);
		lightrec_remap_reg(reg_cache, _jit, rs, rd, discard);
		lightrec_set_reg_out_flags(reg_cache, rs, out_flags);
		rd = rs;
	} else {
		rs = lightrec_alloc_reg_in(reg_cache, _jit, rs, in_flags);
		rd = lightrec_alloc_reg_out(reg_cache, _jit, rd, out_flags);
	}

	*rs_out = rs;
	*rd_out = rd;
}

static void rec_alu_imm(struct lightrec_cstate *state, const struct block *block,
			u16 offset, jit_code_t code, bool slti)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rs, rt;
	/* A sum past 32 bits is not extended: only a comparison's result is */
	u8 in_flags = slti ? REG_EXT : 0;
	u8 out_flags = slti ? REG_EXT | REG_ZEXT : 0;

	jit_note(__FILE__, __LINE__);

	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			c.i.rs, c.i.rt, in_flags, out_flags, &rs, &rt);

	jit_new_node_www(code, rt, rs, (s32)(s16) c.i.imm);

	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rt);
}

static void rec_alu_special(struct lightrec_cstate *state, const struct block *block,
			    u16 offset, jit_code_t code, bool out_ext)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rd, rt, rs;

	jit_note(__FILE__, __LINE__);

	rt = lightrec_alloc_reg_in(reg_cache, _jit, c.r.rt, REG_EXT);
	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			c.r.rs, c.r.rd, REG_EXT,
			out_ext ? REG_EXT | REG_ZEXT : 0, &rs, &rd);

	jit_new_node_www(code, rd, rs, rt);

	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rt);
	lightrec_free_reg(reg_cache, rd);
}


#if LIGHTREC_HAS_LIVE_PGXP_ALU
/* The original operands use x2 and x3. These argument registers are
 * outside the Lightrec register cache, so an aliased destination
 * cannot overwrite a captured source word.
 */
#define LIVE_ARG2 _R2
#define LIVE_ARG3 _R3


static int pgxp_live_offset(const struct lightrec_state *state,
			    const struct opcode *op)
{
	const struct lightrec_pgxp_alu_ops *alu = state->ops.pgxp_alu;

	if (!state->pgxp_live_wrapper || !state->ops.pgxp_cpu)
		return -1;

#define ALU_SLOT(name) (alu->name ? (int)offsetof(struct lightrec_pgxp_alu_ops, name) : -1)
	switch (op->i.op) {
	case OP_ANDI: return ALU_SLOT(andi);
	case OP_ORI:  return op->flags & LIGHTREC_MOVI ? -1 : ALU_SLOT(ori);
	case OP_XORI: return ALU_SLOT(xori);
	case OP_SPECIAL:
		switch (op->r.op) {
		case OP_SPECIAL_SLL:  return ALU_SLOT(sll);
		case OP_SPECIAL_SRL:  return ALU_SLOT(srl);
		case OP_SPECIAL_SRA:  return ALU_SLOT(sra);
		case OP_SPECIAL_SLLV: return ALU_SLOT(sllv);
		case OP_SPECIAL_SRLV: return ALU_SLOT(srlv);
		case OP_SPECIAL_SRAV: return ALU_SLOT(srav);
		case OP_SPECIAL_AND:  return ALU_SLOT(bit_and);
		case OP_SPECIAL_OR:   return ALU_SLOT(bit_or);
		case OP_SPECIAL_XOR:  return ALU_SLOT(bit_xor);
		case OP_SPECIAL_NOR:  return ALU_SLOT(bit_nor);
		}
		break;
	}
#undef ALU_SLOT
	return -1;
}

struct pgxp_live_call {
	int offset;
	s8 operand, other;
};

static struct pgxp_live_call pgxp_live_operands(struct lightrec_cstate *state,
		const struct block *block, u16 offset, u8 dest, u8 operand, s8 other)
{
	jit_state_t *_jit = block->_jit;
	struct pgxp_live_call args;

	args.offset = pgxp_live_offset(state->state, &block->opcode_list[offset]);
	args.operand = operand;
	args.other = other;
	if (args.offset < 0)
		return args;

	/* The register cache may deliberately reuse a dying source as the
	 * destination. Capture its pre-instruction word before emitting the
	 * native operation. The ABI argument registers are outside the cache. */
	if (operand == dest) {
		jit_movr(LIVE_ARG2, operand);
		args.operand = LIVE_ARG2;
	}
	if (other == dest) {
		if (other == operand)
			args.other = args.operand;
		else {
			jit_movr(LIVE_ARG3, other);
			args.other = LIVE_ARG3;
		}
	}
	return args;
}

static void pgxp_live_result(struct lightrec_cstate *state,
		const struct block *block, u16 offset, u8 dest,
		const struct pgxp_live_call *args)
{
	struct regcache *cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;

	if (args->offset < 0)
		return;

	jit_prepare();
	jit_pushargi(block->opcode_list[offset].opcode);
	jit_pushargr(dest);
	jit_pushargr(args->operand);
	if (args->other >= 0)
		jit_pushargr(args->other);
	else
		jit_pushargi(0);
	jit_pushargi(args->offset);
	lightrec_regcache_mark_live(cache, _jit);
	jit_finishi(state->state->pgxp_live_wrapper->function);
	lightrec_regcache_mark_live(cache, _jit);
}
#endif

static void rec_alu_shiftv(struct lightrec_cstate *state, const struct block *block,
			   u16 offset, jit_code_t code)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rd, rt, rs, temp, flags = 0;
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	struct pgxp_live_call pgxp;
#endif

	jit_note(__FILE__, __LINE__);

	if (code == jit_code_rshr)
		flags = REG_EXT;
	else if (code == jit_code_rshr_u)
		flags = REG_ZEXT;

	rs = lightrec_alloc_reg_in(reg_cache, _jit, c.r.rs, 0);
	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			c.r.rt, c.r.rd, flags, flags, &rt, &rd);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp = pgxp_live_operands(state, block, offset, rd, rt, rs);
#endif
	if (rt != rd) {
		jit_andi(rd, rs, 0x1f);
		jit_new_node_www(code, rd, rt, rd);
	} else {
		temp = lightrec_alloc_reg_temp(reg_cache, _jit);
		jit_andi(temp, rs, 0x1f);
		jit_new_node_www(code, rd, rt, temp);
		lightrec_free_reg(reg_cache, temp);
	}

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp_live_result(state, block, offset, rd, &pgxp);
#endif
	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rt);
	lightrec_free_reg(reg_cache, rd);
}

static void rec_movi(struct lightrec_cstate *state,
		     const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u16 flags = REG_EXT;
	s32 value = (s32)(s16) c.i.imm;
	u8 rt;

	if (block->opcode_list[offset].flags & LIGHTREC_MOVI) {
		value += (s32)((u32)state->movi_temp[c.i.rt] << 16);
		state->movi_pending &= ~BIT(c.i.rt);
	}

	if (value >= 0)
		flags |= REG_ZEXT;

	rt = lightrec_alloc_reg_out(reg_cache, _jit, c.i.rt, flags);

	jit_movi(rt, value);

	lightrec_free_reg(reg_cache, rt);
}

static void rec_ADDIU(struct lightrec_cstate *state,
		      const struct block *block, u16 offset)
{
	const struct opcode *op = &block->opcode_list[offset];

	_jit_name(block->_jit, __func__);

	if (op->i.rs && !(op->flags & LIGHTREC_MOVI))
		rec_alu_imm(state, block, offset, jit_code_addi, false);
	else
		rec_movi(state, block, offset);
}

static void rec_ADDI(struct lightrec_cstate *state,
		     const struct block *block, u16 offset)
{
	/* TODO: Handle the exception? */
	_jit_name(block->_jit, __func__);
	rec_ADDIU(state, block, offset);
}

static void rec_SLTIU(struct lightrec_cstate *state,
		      const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_imm(state, block, offset, jit_code_lti_u, true);
}

static void rec_SLTI(struct lightrec_cstate *state,
		     const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_imm(state, block, offset, jit_code_lti, true);
}

static void rec_ANDI(struct lightrec_cstate *state,
		     const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rs, rt;
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	struct pgxp_live_call pgxp;
#endif

	_jit_name(block->_jit, __func__);
	jit_note(__FILE__, __LINE__);

	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			c.i.rs, c.i.rt, 0, REG_EXT | REG_ZEXT, &rs, &rt);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp = pgxp_live_operands(state, block, offset, rt, rs, -1);
#endif
	/* PSX code uses ANDI 0xff / ANDI 0xffff a lot, which are basically
	 * casts to uint8_t / uint16_t. */
	if (c.i.imm == 0xff)
		jit_extr_uc(rt, rs);
	else if (c.i.imm == 0xffff)
		jit_extr_us(rt, rs);
	else
		jit_andi(rt, rs, (u32)(u16) c.i.imm);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp_live_result(state, block, offset, rt, &pgxp);
#endif
	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rt);
}

static void rec_alu_or_xor(struct lightrec_cstate *state, const struct block *block,
			   u16 offset, jit_code_t code)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rs, rt, flags;
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	struct pgxp_live_call pgxp;
#endif

	jit_note(__FILE__, __LINE__);

	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			c.i.rs, c.i.rt, 0, 0, &rs, &rt);

	flags = lightrec_get_reg_in_flags(reg_cache, rs);
	lightrec_set_reg_out_flags(reg_cache, rt, flags);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp = pgxp_live_operands(state, block, offset, rt, rs, -1);
#endif
	jit_new_node_www(code, rt, rs, (u32)(u16) c.i.imm);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp_live_result(state, block, offset, rt, &pgxp);
#endif
	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rt);
}


static void rec_ORI(struct lightrec_cstate *state,
		    const struct block *block, u16 offset)
{
	const struct opcode *op = &block->opcode_list[offset];
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	s32 val;
	u8 rt;

	_jit_name(_jit, __func__);

	if (op->flags & LIGHTREC_MOVI) {
		rt = lightrec_alloc_reg_out(reg_cache, _jit, op->i.rt, REG_EXT);

		val = ((u32)state->movi_temp[op->i.rt] << 16) | op->i.imm;
		state->movi_pending &= ~BIT(op->i.rt);
		jit_movi(rt, val);

		lightrec_free_reg(reg_cache, rt);
	} else {
		rec_alu_or_xor(state, block, offset, jit_code_ori);
	}
}

static void rec_XORI(struct lightrec_cstate *state,
		     const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_or_xor(state, block, offset, jit_code_xori);
}

static void rec_LUI(struct lightrec_cstate *state,
		    const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rt, flags = REG_EXT;

	if (block->opcode_list[offset].flags & LIGHTREC_MOVI) {
		state->movi_temp[c.i.rt] = c.i.imm;
		state->movi_pending |= BIT(c.i.rt);
		return;
	}

	jit_name(__func__);
	jit_note(__FILE__, __LINE__);

	if (!(c.i.imm & BIT(15)))
		flags |= REG_ZEXT;

	rt = lightrec_alloc_reg_out(reg_cache, _jit, c.i.rt, flags);

	jit_movi(rt, (s32)(c.i.imm << 16));

	lightrec_free_reg(reg_cache, rt);
}

static void rec_special_ADDU(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_special(state, block, offset, jit_code_addr, false);

	if (state->state->ops.pgxp_addu_identity &&
	    op_flag_pgxp_addu_identity(
		    block->opcode_list[offset].flags))
		rec_pgxp_addu_identity(state, block, offset);
}

static void rec_special_ADD(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	/* TODO: Handle the exception? */
	_jit_name(block->_jit, __func__);
	rec_alu_special(state, block, offset, jit_code_addr, false);
}

static void rec_special_SUBU(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_special(state, block, offset, jit_code_subr, false);
}

static void rec_special_SUB(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	/* TODO: Handle the exception? */
	_jit_name(block->_jit, __func__);
	rec_alu_special(state, block, offset, jit_code_subr, false);
}

static void rec_special_AND(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rd, rt, rs, flags_rs, flags_rt, flags_rd;
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	struct pgxp_live_call pgxp;
#endif

	_jit_name(block->_jit, __func__);
	jit_note(__FILE__, __LINE__);

	rt = lightrec_alloc_reg_in(reg_cache, _jit, c.r.rt, 0);
	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			c.r.rs, c.r.rd, 0, 0, &rs, &rd);

	flags_rs = lightrec_get_reg_in_flags(reg_cache, rs);
	flags_rt = lightrec_get_reg_in_flags(reg_cache, rt);

	/* Z(rd) = Z(rs) | Z(rt) */
	flags_rd = REG_ZEXT & (flags_rs | flags_rt);

	/* E(rd) = (E(rt) & Z(rt)) | (E(rs) & Z(rs)) | (E(rs) & E(rt)) */
	if (flags_rs == (REG_EXT | REG_ZEXT) ||
	    flags_rt == (REG_EXT | REG_ZEXT) ||
	    (REG_EXT & flags_rs & flags_rt))
		flags_rd |= REG_EXT;

	lightrec_set_reg_out_flags(reg_cache, rd, flags_rd);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp = pgxp_live_operands(state, block, offset, rd, rs, rt);
#endif
	jit_andr(rd, rs, rt);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp_live_result(state, block, offset, rd, &pgxp);
#endif
	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rt);
	lightrec_free_reg(reg_cache, rd);
}

static void rec_special_or_nor(struct lightrec_cstate *state,
			       const struct block *block, u16 offset, bool nor)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rd, rt, rs, flags_rs, flags_rt, flags_rd = 0;
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	struct pgxp_live_call pgxp;
#endif

	jit_note(__FILE__, __LINE__);

	rt = lightrec_alloc_reg_in(reg_cache, _jit, c.r.rt, 0);
	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			c.r.rs, c.r.rd, 0, 0, &rs, &rd);

	flags_rs = lightrec_get_reg_in_flags(reg_cache, rs);
	flags_rt = lightrec_get_reg_in_flags(reg_cache, rt);

	/* or: Z(rd) = Z(rs) & Z(rt)
	 * nor: Z(rd) = 0 */
	if (!nor)
		flags_rd = REG_ZEXT & flags_rs & flags_rt;

	/* E(rd) = E(rs) & E(rt) */
	if (REG_EXT & flags_rs & flags_rt)
		flags_rd |= REG_EXT;

	lightrec_set_reg_out_flags(reg_cache, rd, flags_rd);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp = pgxp_live_operands(state, block, offset, rd, rs, rt);
#endif
	jit_orr(rd, rs, rt);

	if (nor)
		jit_comr(rd, rd);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp_live_result(state, block, offset, rd, &pgxp);
#endif
	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rt);
	lightrec_free_reg(reg_cache, rd);
}

static void rec_special_OR(struct lightrec_cstate *state,
			   const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_special_or_nor(state, block, offset, false);
}

static void rec_special_NOR(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_special_or_nor(state, block, offset, true);
}

static void rec_special_XOR(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rd, rt, rs, flags_rs, flags_rt, flags_rd;
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	struct pgxp_live_call pgxp;
#endif

	_jit_name(block->_jit, __func__);

	jit_note(__FILE__, __LINE__);

	rt = lightrec_alloc_reg_in(reg_cache, _jit, c.r.rt, 0);
	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			c.r.rs, c.r.rd, 0, 0, &rs, &rd);

	flags_rs = lightrec_get_reg_in_flags(reg_cache, rs);
	flags_rt = lightrec_get_reg_in_flags(reg_cache, rt);

	/* Z(rd) = Z(rs) & Z(rt) */
	flags_rd = REG_ZEXT & flags_rs & flags_rt;

	/* E(rd) = E(rs) & E(rt) */
	flags_rd |= REG_EXT & flags_rs & flags_rt;

	lightrec_set_reg_out_flags(reg_cache, rd, flags_rd);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp = pgxp_live_operands(state, block, offset, rd, rs, rt);
#endif
	jit_xorr(rd, rs, rt);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp_live_result(state, block, offset, rd, &pgxp);
#endif
	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rt);
	lightrec_free_reg(reg_cache, rd);
}

static void rec_special_SLTU(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_special(state, block, offset, jit_code_ltr_u, true);
}

static void rec_special_SLT(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_special(state, block, offset, jit_code_ltr, true);
}

static void rec_special_SLLV(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_shiftv(state, block, offset, jit_code_lshr);
}

static void rec_special_SRLV(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_shiftv(state, block, offset, jit_code_rshr_u);
}

static void rec_special_SRAV(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_shiftv(state, block, offset, jit_code_rshr);
}

static void rec_alu_shift(struct lightrec_cstate *state, const struct block *block,
			  u16 offset, jit_code_t code)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rd, rt, flags = 0, out_flags = 0;
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	struct pgxp_live_call pgxp;
#endif

	jit_note(__FILE__, __LINE__);

	if (code == jit_code_rshi)
		flags = REG_EXT;
	else if (code == jit_code_rshi_u)
		flags = REG_ZEXT;

	/* Input reg is zero-extended, if we SRL at least by one bit, we know
	 * the output reg will be both zero-extended and sign-extended. */
	out_flags = flags;
	if (code == jit_code_rshi_u && c.r.imm)
		out_flags |= REG_EXT;

	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			c.r.rt, c.r.rd, flags, out_flags, &rt, &rd);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp = pgxp_live_operands(state, block, offset, rd, rt, -1);
#endif
	jit_new_node_www(code, rd, rt, c.r.imm);

#if LIGHTREC_HAS_LIVE_PGXP_ALU
	pgxp_live_result(state, block, offset, rd, &pgxp);
#endif
	lightrec_free_reg(reg_cache, rt);
	lightrec_free_reg(reg_cache, rd);
}

static void rec_special_SLL(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_shift(state, block, offset, jit_code_lshi);
}

static void rec_special_SRL(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_shift(state, block, offset, jit_code_rshi_u);
}

static void rec_special_SRA(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_shift(state, block, offset, jit_code_rshi);
}

static void rec_alu_mult(struct lightrec_cstate *state,
			 const struct block *block, u16 offset, bool is_signed)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	u32 flags = block->opcode_list[offset].flags;
	u8 reg_lo = get_mult_div_lo(c);
	u8 reg_hi = get_mult_div_hi(c);
	jit_state_t *_jit = block->_jit;
	u8 lo, hi = 0, rs, rt, rflags = 0;
	bool no_lo = op_flag_no_lo(flags);
	bool no_hi = op_flag_no_hi(flags);

	jit_note(__FILE__, __LINE__);

	if (is_signed)
		rflags = REG_EXT;
	else
		rflags = REG_ZEXT;

	rs = lightrec_alloc_reg_in(reg_cache, _jit, c.r.rs, rflags);
	rt = lightrec_alloc_reg_in(reg_cache, _jit, c.r.rt, rflags);

	if (!no_lo)
		lo = lightrec_alloc_reg_out(reg_cache, _jit, reg_lo, 0);

	if (!no_hi)
		hi = lightrec_alloc_reg_out(reg_cache, _jit, reg_hi, REG_EXT);

	if (__WORDSIZE == 32) {
		/* On 32-bit systems, do a 32*32->64 bit operation, or a 32*32->32 bit
		 * operation if the MULT was detected a 32-bit only. */
		if (no_lo) {
			if (is_signed)
				jit_hmulr(hi, rs, rt);
			else
				jit_hmulr_u(hi, rs, rt);
		} else if (no_hi) {
			jit_mulr(lo, rs, rt);
		} else if (is_signed) {
			jit_qmulr(lo, hi, rs, rt);
		} else {
			jit_qmulr_u(lo, hi, rs, rt);
		}
	} else {
		/* On 64-bit systems, do a 64*64->64 bit operation. */
		if (no_lo) {
			jit_mulr(hi, rs, rt);
			jit_rshi(hi, hi, 32);
		} else {
			jit_mulr(lo, rs, rt);

			/* The 64-bit output value is in $lo, store the upper 32 bits in $hi */
			if (!no_hi)
				jit_rshi(hi, lo, 32);
		}
	}

	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rt);
	if (!no_lo)
		lightrec_free_reg(reg_cache, lo);
	if (!no_hi)
		lightrec_free_reg(reg_cache, hi);
}

static void rec_alu_div(struct lightrec_cstate *state,
			const struct block *block, u16 offset, bool is_signed)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	u32 flags = block->opcode_list[offset].flags;
	bool no_check = op_flag_no_div_check(flags);
	u8 reg_lo = get_mult_div_lo(c);
	u8 reg_hi = get_mult_div_hi(c);
	jit_state_t *_jit = block->_jit;
	jit_node_t *branch, *to_end;
#if __WORDSIZE == 32
	jit_node_t *by_minus_one = NULL;
#endif
	u8 lo = 0, hi = 0, rs, rt, rflags = 0;

	jit_note(__FILE__, __LINE__);

	if (is_signed)
		rflags = REG_EXT;
	else
		rflags = REG_ZEXT;

	rs = lightrec_alloc_reg_in(reg_cache, _jit, c.r.rs, rflags);
	rt = lightrec_alloc_reg_in(reg_cache, _jit, c.r.rt, rflags);

	if (!op_flag_no_lo(flags))
		lo = lightrec_alloc_reg_out(reg_cache, _jit, reg_lo, 0);

	if (!op_flag_no_hi(flags))
		hi = lightrec_alloc_reg_out(reg_cache, _jit, reg_hi, 0);

	/* Jump to special handler if dividing by zero  */
	if (!no_check)
		branch = jit_beqi(rt, 0);

#if __WORDSIZE == 32
	/* The quotient of 0x80000000 / -1 is past 32 bits, which the host's
	 * division may trap on */
	if (is_signed)
		by_minus_one = jit_beqi(rt, -1);
#endif

	if (op_flag_no_lo(flags)) {
		if (is_signed)
			jit_remr(hi, rs, rt);
		else
			jit_remr_u(hi, rs, rt);
	} else if (op_flag_no_hi(flags)) {
		if (is_signed)
			jit_divr(lo, rs, rt);
		else
			jit_divr_u(lo, rs, rt);
	} else {
		if (is_signed)
			jit_qdivr(lo, hi, rs, rt);
		else
			jit_qdivr_u(lo, hi, rs, rt);
	}

#if __WORDSIZE == 32
	if (is_signed) {
		to_end = jit_b();
		jit_patch(by_minus_one);

		if (!op_flag_no_lo(flags))
			jit_negr(lo, rs);

		if (!op_flag_no_hi(flags))
			jit_movi(hi, 0);

		jit_patch(to_end);
	}
#endif

	if (!no_check) {
		/* Jump above the div-by-zero handler */
		to_end = jit_b();

		jit_patch(branch);

		if (!op_flag_no_lo(flags)) {
			if (is_signed) {
				jit_ltr(lo, rs, rt);
				jit_lshi(lo, lo, 1);
				jit_subi(lo, lo, 1);
			} else {
				jit_subi(lo, rt, 1);
			}
		}

		if (!op_flag_no_hi(flags))
			jit_movr(hi, rs);

		jit_patch(to_end);
	}

	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rt);

	if (!op_flag_no_lo(flags))
		lightrec_free_reg(reg_cache, lo);

	if (!op_flag_no_hi(flags))
		lightrec_free_reg(reg_cache, hi);
}

static void rec_special_MULT(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_mult(state, block, offset, true);
}

static void rec_special_MULTU(struct lightrec_cstate *state,
			      const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_mult(state, block, offset, false);
}

static void rec_special_DIV(struct lightrec_cstate *state,
			    const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_div(state, block, offset, true);
}

static void rec_special_DIVU(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_alu_div(state, block, offset, false);
}

static void rec_alu_mv_lo_hi(struct lightrec_cstate *state,
			     const struct block *block, u16 offset,
			     u8 dst, u8 src)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;

	jit_note(__FILE__, __LINE__);

	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			src, dst, 0, REG_EXT, &src, &dst);

	jit_extr_i(dst, src);

	lightrec_free_reg(reg_cache, src);
	lightrec_free_reg(reg_cache, dst);
}

static void rec_special_MFHI(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);
	rec_alu_mv_lo_hi(state, block, offset, c.r.rd, REG_HI);
}

static void rec_special_MTHI(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);
	rec_alu_mv_lo_hi(state, block, offset, REG_HI, c.r.rs);
}

static void rec_special_MFLO(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);
	rec_alu_mv_lo_hi(state, block, offset, c.r.rd, REG_LO);
}

static void rec_special_MTLO(struct lightrec_cstate *state,
			     const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);
	rec_alu_mv_lo_hi(state, block, offset, REG_LO, c.r.rs);
}

static void call_to_c_wrapper(struct lightrec_cstate *state,
			      const struct block *block, u32 arg,
			      enum c_wrappers wrapper)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	s8 tmp, tmp2;

	/* A free range's block is in free code for the call: its device
	 * accesses are at the time it was entered at (it counts no cycles)
	 * and bring no time of their own */
	if (state->free_block) {
		tmp2 = lightrec_alloc_reg_temp(reg_cache, _jit);
		jit_movi(tmp2, LIGHTREC_IN_FREE_COMPILED);
		jit_stxi_c(lightrec_offset(in_free), LIGHTREC_REG_STATE, tmp2);
		lightrec_free_reg(reg_cache, tmp2);
	}

	/* Make sure JIT_R1 is not mapped; it will be used in the C wrapper. */
	tmp2 = lightrec_alloc_reg(reg_cache, _jit, JIT_R1);

	jit_movi(tmp2, (unsigned int)wrapper << (1 + __WORDSIZE / 32));

	tmp = lightrec_get_reg_with_value(reg_cache,
					  (intptr_t) state->state->c_wrapper);
	if (tmp < 0) {
		tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
		jit_ldxi(tmp, LIGHTREC_REG_STATE, lightrec_offset(c_wrapper));

		lightrec_temp_set_value(reg_cache, tmp,
					(intptr_t) state->state->c_wrapper);
	}

	lightrec_free_reg(reg_cache, tmp2);

#ifdef __mips__
	/* On MIPS, register t9 is always used as the target register for JALR.
	 * Therefore if it does not contain the target address we must
	 * invalidate it. */
	if (tmp != _T9)
		lightrec_unload_reg(reg_cache, _jit, _T9);
#endif

	jit_prepare();
	jit_pushargi(arg);

	lightrec_regcache_mark_live(reg_cache, _jit);
	jit_callr(tmp);
	if (LIGHTREC_CYCLE_RETURNED)
		jit_retval_i(LIGHTREC_REG_CYCLE);

	lightrec_free_reg(reg_cache, tmp);
	lightrec_regcache_mark_live(reg_cache, _jit);

	if (state->free_block) {
		tmp2 = lightrec_alloc_reg_temp(reg_cache, _jit);
		jit_movi(tmp2, 0);
		jit_stxi_c(lightrec_offset(in_free), LIGHTREC_REG_STATE, tmp2);
		lightrec_free_reg(reg_cache, tmp2);
	}
}

static void rec_set_load_target(struct lightrec_cstate *state,
		const struct block *block, u16 offset)
{
	struct regcache *cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	u32 flags = block->opcode_list[offset].flags;
	u8 temporary;

	if (op_flag_load_discard(flags) ||
	    (op_flag_load_delay(flags) && !state->no_load_delay)) {
		temporary = lightrec_alloc_reg_temp_with_value(cache, _jit,
			op_flag_load_discard(flags) ? LIGHTREC_LOAD_UNUSED : LIGHTREC_LOAD_TEMP);
		jit_stxi_c(lightrec_offset(load_target), LIGHTREC_REG_STATE, temporary);
		lightrec_free_reg(cache, temporary);
	}
}

/* What an access that goes to the hardware registers calls */
static enum c_wrappers hw_wrapper(union code c)
{
	switch (c.i.op) {
	case OP_LB:
		return C_WRAPPER_HW_LB;
	case OP_LBU:
		return C_WRAPPER_HW_LBU;
	case OP_LH:
		return C_WRAPPER_HW_LH;
	case OP_LHU:
		return C_WRAPPER_HW_LHU;
	case OP_LW:
		return C_WRAPPER_HW_LW;
	case OP_SB:
		return C_WRAPPER_HW_SB;
	case OP_SH:
		return C_WRAPPER_HW_SH;
	case OP_SW:
		return C_WRAPPER_HW_SW;
	default:
		return C_WRAPPER_RW;
	}
}

/* What one calls where RAM has callbacks too */
static enum c_wrappers mem_wrapper(union code c)
{
	switch (c.i.op) {
	case OP_LB:
		return C_WRAPPER_MEM_LB;
	case OP_LBU:
		return C_WRAPPER_MEM_LBU;
	case OP_LH:
		return C_WRAPPER_MEM_LH;
	case OP_LHU:
		return C_WRAPPER_MEM_LHU;
	case OP_LW:
		return C_WRAPPER_MEM_LW;
	case OP_SB:
		return C_WRAPPER_MEM_SB;
	case OP_SH:
		return C_WRAPPER_MEM_SH;
	case OP_SW:
		return C_WRAPPER_MEM_SW;
	case OP_LWC2:
		return C_WRAPPER_MEM_LWC2;
	case OP_SWC2:
		return C_WRAPPER_MEM_SWC2;
	case OP_LWL:
		return C_WRAPPER_MEM_LWL;
	case OP_LWR:
		return C_WRAPPER_MEM_LWR;
	case OP_SWL:
		return C_WRAPPER_MEM_SWL;
	case OP_SWR:
		return C_WRAPPER_MEM_SWR;
	default:
		return C_WRAPPER_RW;
	}
}

static void rec_io(struct lightrec_cstate *state,
		   const struct block *block, u16 offset,
		   bool load_rt, bool read_rt)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	union code c = block->opcode_list[offset].c;
	u32 flags = block->opcode_list[offset].flags;
	bool is_tagged = LIGHTREC_FLAGS_GET_IO_MODE(flags);
	bool is_tagged_hw = LIGHTREC_FLAGS_GET_IO_MODE(flags) == LIGHTREC_IO_HW;
	bool load_delay = op_flag_load_discard(flags) ||
		(op_flag_load_delay(flags) && !state->no_load_delay);
	u8 reg = load_delay ? REG_TEMP : c.i.rt;
	u32 lut_entry;

	jit_note(__FILE__, __LINE__);

	lightrec_clean_reg_if_loaded(reg_cache, _jit, c.i.rs, false);

	if (read_rt && likely(c.i.rt))
		lightrec_clean_reg_if_loaded(reg_cache, _jit, reg, true);
	else if (load_rt)
		lightrec_clean_reg_if_loaded(reg_cache, _jit, reg, false);

	if (load_delay) {
		/* lightrec_rw() might read the actual target register (in case
		 * of LWL/LWR), so we need to keep it in sync. */
		lightrec_clean_reg_if_loaded(reg_cache, _jit, c.i.rt, false);

		rec_set_load_target(state, block, offset);
	}

	if (is_tagged) {
		/* These wrappers retain the memory-map callbacks, including PGXP. */
		enum c_wrappers wrapper = C_WRAPPER_RW;

		if (!load_delay && state->state->maps[PSX_MAP_KERNEL_USER_RAM].ops)
			wrapper = mem_wrapper(c);
		else if (!load_delay && is_tagged_hw)
			wrapper = hw_wrapper(c);
		call_to_c_wrapper(state, block, c.opcode, wrapper);
	} else {
		lut_entry = lightrec_get_lut_entry(block);
		call_to_c_wrapper(state, block, (lut_entry << 16) | offset,
				  C_WRAPPER_RW_GENERIC);
	}
}

/* SWC2 of, LWC2 to a screen position whose address cop2_store, cop2_load
 * are told: in C, where the address is at hand, by a path of its own
 * that has only this to do */
static void rec_cp2_sxy(struct lightrec_cstate *state,
			const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	union code c = block->opcode_list[offset].c;

	jit_note(__FILE__, __LINE__);

	lightrec_clean_reg_if_loaded(reg_cache, _jit, c.i.rs, false);

	call_to_c_wrapper(state, block, c.opcode, C_WRAPPER_CP2_SXY);
}

/* Only the moves the patch selected get a call. Reuse the instruction's
 * opcode field for the action, leaving both registers and offset intact. */
static void rec_sxy_move(struct lightrec_cstate *state, const struct block *block,
			 u16 offset, union code c)
{
	u32 action = state->state->ops.sxy_select(block->pc + (offset << 2), c.opcode);

	if (!action)
		return;

	if (c.i.op != OP_CP2) {
		lightrec_clean_reg_if_loaded(state->reg_cache, block->_jit, c.i.rs, false);
		if (c.i.op != OP_LW)
			lightrec_clean_reg_if_loaded(state->reg_cache, block->_jit, c.i.rt, false);
	}
	c.i.op = action;
	call_to_c_wrapper(state, block, c.opcode, C_WRAPPER_SXY_MOVE);
}

static u32 rec_ram_mask(const struct lightrec_state *state)
{
	return (state->mirrors_mapped ? RAM_WINDOW_SIZE : state->ram_size) - 1;
}

/* Patch memory's host mapping as compiled code sees it: its length, 0
 * while unmapped, and the offset from a kunseg address to the host. The
 * values are baked into blocks; the emulator makes a new state when it
 * maps or unmaps it. */
static u32 rec_patch_len(const struct lightrec_state *state)
{
	const struct lightrec_mem_map *map = &state->maps[PSX_MAP_PATCH];

	return map->address && state->patch_code_map ? map->length : 0;
}

static uintptr_t rec_patch_offset(const struct lightrec_state *state)
{
	return (uintptr_t)state->maps[PSX_MAP_PATCH].address - PATCH_MEM_BASE;
}

static u32 rec_io_mask(const struct lightrec_state *state)
{
	u32 length = state->maps[PSX_MAP_HW_REGISTERS].length;

	return 0x1f800000 | GENMASK(31 - clz32(length - 1), 0);
}

static void rec_add_offset(struct lightrec_cstate *cstate,
			   jit_state_t *_jit, u8 reg_out, u8 reg_in,
			   uintptr_t offset)
{
	struct regcache *reg_cache = cstate->reg_cache;
	u8 reg_imm;

	reg_imm = lightrec_alloc_reg_temp_with_value(reg_cache, _jit, offset);
	jit_addr(reg_out, reg_in, reg_imm);

	lightrec_free_reg(reg_cache, reg_imm);
}

static void rec_and_mask(struct lightrec_cstate *cstate,
			 jit_state_t *_jit, u8 reg_out, u8 reg_in, u32 mask)
{
	struct regcache *reg_cache = cstate->reg_cache;
	u8 reg_imm;

	if (arch_has_fast_mask()
	    && (is_low_mask(mask) || is_high_mask(mask))) {
		jit_andi(reg_out, reg_in, mask);
	} else {
		reg_imm = lightrec_alloc_reg_temp_with_value(reg_cache, _jit,
							     mask);
		jit_andr(reg_out, reg_in, reg_imm);

		lightrec_free_reg(reg_cache, reg_imm);
	}
}

static void rec_exit_early(struct lightrec_cstate *state,
			   const struct block *block, u16 offset,
			   u32 exit_code, u32 pc);
static void rec_exit_early_at(struct lightrec_cstate *state,
			      const struct block *block, u16 offset,
			      u32 exit_code, u32 pc, bool redo);

/* True for a store that executes in a branch's delay slot: after the
 * branch in the list, or before it where the optimizer switched them. */
static bool rec_store_in_ds(const struct block *block, u16 offset)
{
	return op_flag_no_ds(block->opcode_list[offset].flags) ||
		(offset > 0 && has_delay_slot(block->opcode_list[offset - 1].c));
}

/* True for a store that needs no test for cached code. In a state made with
 * patch memory every one that can reach RAM has it: the bits tested are
 * also those of a page that is watched (lightrec_watch_ram()), and $sp and
 * $gp are no exception to that. */
static bool rec_store_untested(const struct lightrec_state *state, u32 flags)
{
	return op_flag_no_invalidate(flags) &&
		(!state->patch_code_map ||
		 LIGHTREC_FLAGS_GET_IO_MODE(flags) == LIGHTREC_IO_SCRATCH);
}

/* tmp has an address in RAM: get in tmp2 the 32 words' flags of the
 * cached-code bitmap that its word's is among */
static void rec_code_flags(struct lightrec_cstate *cstate, jit_state_t *_jit,
			   u8 tmp2, u8 tmp)
{
	const struct lightrec_state *state = cstate->state;

	jit_rshi_u(tmp2, tmp, 7);
	jit_lshi(tmp2, tmp2, 2);
	jit_add_state(tmp2, tmp2);
	/* the bitmap follows the code LUT, patch memory's slots included
	 * (lightrec_init) */
	jit_ldxi_ui(tmp2, tmp2, lightrec_offset(code_lut)
		    + state->code_lut_size * lut_elm_size(state));
}

/* Emit the test of the per-word cached-code flag for the target address
 * of a store opcode; returns the branch taken when the word holds no
 * cached code, or, with_code, the one taken when it holds some. Mostly none
 * of the words around it does, which *none branches on. */
static jit_node_t *rec_store_code_test(struct lightrec_cstate *cstate,
				       const struct block *block, u16 offset,
				       bool with_code, jit_node_t **none)
{
	const struct lightrec_state *state = cstate->state;
	struct regcache *reg_cache = cstate->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	jit_node_t *no_code;
	u8 tmp, tmp2, rs;

	rs = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
	tmp2 = lightrec_alloc_reg_temp(reg_cache, _jit);

	if (c.i.imm)
		jit_addi(tmp, rs, (s16)c.i.imm);
	else
		jit_movr(tmp, rs);

	lightrec_free_reg(reg_cache, rs);

	jit_andi(tmp, tmp, state->ram_size - 1);
	rec_code_flags(cstate, _jit, tmp2, tmp);
	*none = jit_beqi(tmp2, 0);

	/* Test the bit for this word */
	jit_rshi_u(tmp, tmp, 2);
	jit_andi(tmp, tmp, 0x1f);
	jit_rshr_u(tmp2, tmp2, tmp);

	lightrec_free_reg(reg_cache, tmp);

	no_code = with_code ? jit_bmsi(tmp2, 1) : jit_bmci(tmp2, 1);

	lightrec_free_reg(reg_cache, tmp2);

	return no_code;
}

/* Emit a check of the per-page cached-code flags for the target address
 * of a store opcode. If the page contains cached code that has not been
 * re-validated since it was installed, exit the block early with
 * LIGHTREC_EXIT_CODE_INV; lightrec_execute() will re-validate the blocks
 * overlapping the written address and resume execution at this store
 * opcode, whose page check will then pass. This catches stores that
 * patch the interior of an already-cached block, which the inline LUT
 * invalidation cannot detect. The hot path costs a few ALU ops, one
 * 8-bit load and one normally-not-taken branch. */
static void rec_store_invalidate_blocks(struct lightrec_cstate *cstate,
					const struct block *block,
					u16 offset)
{
	struct regcache *reg_cache = cstate->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	jit_node_t *no_code, *none, *has_code, *none2, *to_store = NULL;
	struct regcache_snapshot regs_backup, regs_code;
	u8 tmp, tmp2, rs;

	/* Stores that the optimizer proved can never hit code do not need
	 * the check. Note that this deliberately does not depend on the
	 * DMA-only invalidation mode: this check is what keeps games that
	 * patch their own code working in that mode. */
	if (rec_store_untested(cstate->state, block->opcode_list[offset].flags))
		return;

	/* Exiting the block from a delay slot would lose the branch;
	 * skip the check there. */
	if (rec_store_in_ds(block, offset))
		return;

	no_code = rec_store_code_test(cstate, block, offset, false, &none);

	lightrec_regcache_enter_branch(reg_cache, &regs_backup);

	if (cstate->state->patch_code_map) {
		/* The bit may only say that the page is watched. The block is
		 * not left for that: resuming one at an opcode in its middle
		 * finds the registers as the optimizer has them there. After
		 * the call the bit is the cached code's. */
		lightrec_clean_reg_if_loaded(reg_cache, _jit, c.i.rs, false);
		call_to_c_wrapper(cstate, block, c.opcode, C_WRAPPER_STORE_WATCHED);

		has_code = rec_store_code_test(cstate, block, offset, true, &none2);
		jit_patch(none2);
		lightrec_regcache_enter_branch(reg_cache, &regs_code);
		lightrec_regcache_rejoin_branch(reg_cache, _jit, &regs_backup);
		to_store = jit_b();

		lightrec_regcache_leave_branch(reg_cache, &regs_code);
		jit_patch(has_code);
	}

	/* Cold path: record the store opcode and exit the block at the
	 * current PC. The end-of-block emission performs the register
	 * sync; any spill code it emits lives in this branched-over
	 * region and the register cache state is restored below, so the
	 * hot path is unaffected. */
	tmp2 = lightrec_alloc_reg_temp(reg_cache, _jit);
	jit_movi(tmp2, c.opcode);
	jit_stxi_i(lightrec_offset(code_inv_op), LIGHTREC_REG_STATE, tmp2);
	lightrec_free_reg(reg_cache, tmp2);

	rec_exit_early_at(cstate, block, offset, LIGHTREC_EXIT_CODE_INV,
			  get_ds_pc(block, offset, 0), true);

	lightrec_regcache_leave_branch(reg_cache, &regs_backup);

	jit_patch(no_code);
	jit_patch(none);
	if (to_store)
		jit_patch(to_store);
}

static void rec_store_memory(struct lightrec_cstate *cstate,
			     const struct block *block,
			     u16 offset, jit_code_t code,
			     jit_code_t swap_code, uintptr_t addr_offset,
			     u32 addr_mask)
{
	const struct lightrec_state *state = cstate->state;
	struct regcache *reg_cache = cstate->reg_cache;
	struct opcode *op = &block->opcode_list[offset];
	jit_state_t *_jit = block->_jit;
	union code c = op->c;
	u8 rs, rt, tmp = 0, tmp2 = 0, tmp3, addr_reg, addr_reg2, src_reg;
	s16 imm = (s16)c.i.imm;
	bool no_mask = op_flag_no_mask(op->flags);
	bool swc2 = c.i.op == OP_SWC2;
	u8 in_reg = swc2 ? REG_TEMP : c.i.rt;

	rs = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	addr_reg = rs;

	if (!no_mask) {
		tmp = lightrec_alloc_reg_temp(reg_cache, _jit);

		if (imm && !state->mirrors_mapped) {
			jit_addi(tmp, addr_reg, imm);
			lightrec_free_reg(reg_cache, rs);
			addr_reg = tmp;
			imm = 0;
		}

		rec_and_mask(cstate, _jit, tmp, addr_reg, addr_mask);
		addr_reg = tmp;
	}

	if (addr_offset) {
		tmp2 = lightrec_alloc_reg_temp(reg_cache, _jit);
		rec_add_offset(cstate, _jit, tmp2, addr_reg, addr_offset);
		addr_reg2 = tmp2;
	} else {
		addr_reg2 = addr_reg;
	}

	rt = lightrec_alloc_reg_in(reg_cache, _jit, in_reg, 0);
	src_reg = rt;

	if (is_big_endian() && swap_code && in_reg) {
		tmp3 = lightrec_alloc_reg_temp(reg_cache, _jit);

		jit_new_node_ww(swap_code, tmp3, rt);

		lightrec_free_reg(reg_cache, rt);
		src_reg = tmp3;
	}

	jit_new_node_www(code, imm, addr_reg2, src_reg);

	lightrec_free_reg(reg_cache, src_reg);

	if (addr_offset)
		lightrec_free_reg(reg_cache, tmp2);
	if (!no_mask)
		lightrec_free_reg(reg_cache, tmp);
	lightrec_free_reg(reg_cache, rs);
}

static void rec_store_ram(struct lightrec_cstate *cstate,
			  const struct block *block,
			  u16 offset, jit_code_t code,
			  jit_code_t swap_code)
{
	const struct lightrec_state *state = cstate->state;

	_jit_note(block->_jit, __FILE__, __LINE__);

	/* Stores to the scratchpad or to hardware registers also go
	 * through rec_store_memory, but cannot hit code; only emit the
	 * cached-code check for stores known to target RAM. */
	rec_store_invalidate_blocks(cstate, block, offset);

	return rec_store_memory(cstate, block, offset, code, swap_code,
				state->offset_ram, rec_ram_mask(state));
}

static void rec_store_scratch(struct lightrec_cstate *cstate,
			      const struct block *block, u16 offset,
			      jit_code_t code, jit_code_t swap_code)
{
	_jit_note(block->_jit, __FILE__, __LINE__);

	return rec_store_memory(cstate, block, offset, code, swap_code,
				cstate->state->offset_scratch,
				0x1fffffff);
}

static void rec_store_io(struct lightrec_cstate *cstate,
			 const struct block *block, u16 offset,
			 jit_code_t code, jit_code_t swap_code)
{
	_jit_note(block->_jit, __FILE__, __LINE__);

	return rec_store_memory(cstate, block, offset, code, swap_code,
				cstate->state->offset_io,
				rec_io_mask(cstate->state));
}

static void rec_pgxp_addu_identity(struct lightrec_cstate *state,
		const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	union code c = block->opcode_list[offset].c;
	union code identity = { .opcode = 0 };
	const struct lightrec_pgxp_plain *plain = state->state->ops.pgxp_plain;

	identity.r.op = OP_SPECIAL_ADDU;
	identity.r.rs = c.r.rs;
	identity.r.rd = c.r.rd;

	if (plain && c.r.rs && !is_big_endian()) {
		if (c.r.rd && c.r.rs != c.r.rd)
			rec_pgxp_move(state, block, plain->regs, c.r.rs,
				      plain->regs, c.r.rd, 0);
		return;
	}

	lightrec_clean_reg_if_loaded(reg_cache, _jit, c.r.rd, false);
	call_to_c_wrapper(state, block, identity.opcode,
			  C_WRAPPER_PGXP_ADDU_IDENTITY);
}

/* Store through a register the optimizer could not place (IO_DIRECT, or a
 * guarded $sp/$gp access): test the address at run time and store inline
 * when it is in physical RAM or the scratchpad, else call the
 * wrapper. Both the base and the final address must be in the region, so
 * the inline "(rs & mask) + imm" form is the true address.
 * Use the RAM arm's register mapping at the join and synchronize the
 * other arms to it, so the usual RAM store needs no extra spills. */
static void rec_store_guarded(struct lightrec_cstate *cstate,
			      const struct block *block, u16 offset,
			      jit_code_t code, jit_code_t swap_code)
{
	const struct lightrec_state *state = cstate->state;
	struct regcache *reg_cache = cstate->reg_cache;
	const union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	struct regcache_snapshot entry_regs, join_regs;
	jit_node_t *to_ram, *to_scratch, *to_slow1, *to_slow2, *to_slow3, *to_slow4;
	jit_node_t *end_ram, *end_scratch, *to_patch = NULL, *to_slow5 = NULL;
	jit_node_t *to_slow6 = NULL, *end_patch = NULL;
	u32 patch_len = rec_patch_len(cstate->state);
	bool patch = patch_len && !op_flag_no_mask(block->opcode_list[offset].flags);
	u8 rs, tmp, in_reg = c.i.op == OP_SWC2 ? REG_TEMP : c.i.rt;
	s16 imm = (s16)c.i.imm;

	_jit_note(block->_jit, __FILE__, __LINE__);

	lightrec_free_reg(reg_cache, lightrec_alloc_reg_in(reg_cache, _jit, in_reg, 0));
	rs  = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);

	jit_andi(tmp, rs, 0x1fffffff);
	lightrec_free_reg(reg_cache, rs);

	to_slow1 = jit_bgei_u(tmp, state->ram_size);
	if (imm)
		jit_addi(tmp, tmp, imm);
	to_ram = jit_blti_u(tmp, state->ram_size);
	to_slow2 = jit_jmpi();

	jit_patch(to_slow1);
	if (patch) {
		/* Patch memory, where the store hits no compiled code: the
		 * word's bit in patch_code_map is clear */
		jit_node_t *to_not_patch;

		jit_subi(tmp, tmp, PATCH_MEM_BASE);
		to_not_patch = jit_bgei_u(tmp, patch_len);
		if (imm)
			jit_addi(tmp, tmp, imm);
		to_slow5 = jit_bgei_u(tmp, patch_len);
		/* tmp alone: another temp here could spill a register
		 * on this arm only */
		jit_rshi_u(tmp, tmp, 2);
		jit_addi(tmp, tmp, (uintptr_t)cstate->state->patch_code_map);
		jit_ldr_uc(tmp, tmp);
		to_slow6 = jit_bnei(tmp, 0);
		to_patch = jit_jmpi();
		jit_patch(to_not_patch);
		jit_addi(tmp, tmp, PATCH_MEM_BASE);
	}
	jit_subi(tmp, tmp, 0x1f800000);
	to_slow3 = jit_bgei_u(tmp, 0x400);
	if (imm)
		jit_addi(tmp, tmp, imm);
	to_scratch = jit_blti_u(tmp, 0x400);
	to_slow4 = jit_jmpi();
	lightrec_free_reg(reg_cache, tmp);

	lightrec_regcache_enter_branch(reg_cache, &entry_regs);
	jit_patch(to_ram);
	rec_store_ram(cstate, block, offset, code, swap_code);
	lightrec_regcache_enter_branch(reg_cache, &join_regs);
	end_ram = jit_jmpi();

	lightrec_regcache_leave_branch(reg_cache, &entry_regs);
	jit_patch(to_scratch);
	rec_store_scratch(cstate, block, offset, code, swap_code);
	lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);
	end_scratch = jit_jmpi();

	if (patch) {
		lightrec_regcache_leave_branch(reg_cache, &entry_regs);
		jit_patch(to_patch);
		rec_store_memory(cstate, block, offset, code, swap_code,
				 rec_patch_offset(cstate->state), 0x1fffffff);
		lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);
		end_patch = jit_jmpi();
	}

	/* Anything else: the wrapper resolves the map. */
	lightrec_regcache_leave_branch(reg_cache, &entry_regs);
	jit_patch(to_slow2);
	jit_patch(to_slow3);
	jit_patch(to_slow4);
	if (patch) {
		jit_patch(to_slow5);
		jit_patch(to_slow6);
	}
	rec_io(cstate, block, offset, true, false);
	lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);

	jit_patch(end_ram);
	jit_patch(end_scratch);
	if (patch)
		jit_patch(end_patch);
}

/* LWL, LWR, SWL and SWR are inline where the word is in memory that needs no
 * callbacks. PGXP is told of each (unaligned_access). */
static bool rec_unaligned_inline(const struct lightrec_cstate *cstate,
				 const struct opcode *op)
{
	switch (LIGHTREC_FLAGS_GET_IO_MODE(op->flags)) {
	case LIGHTREC_IO_RAM:
	case LIGHTREC_IO_RAM_GUARDED:
	case LIGHTREC_IO_SCRATCH:
	case LIGHTREC_IO_BIOS:
	case LIGHTREC_IO_DIRECT:
		return !is_big_endian() && !cstate->state->ops.unaligned_access;
	default:
		return false;
	}
}

/* The most registers the functions below hold at a time */
#define UNALIGNED_REGS	5

/* 'shift' has an address and is given by how many bits what the instruction
 * takes of a word is apart from what it takes of a register; 'mask' is given
 * the bits that come from the other one. */
static void rec_unaligned_shift(jit_state_t *_jit, u8 op, u8 shift, u8 mask)
{
	bool left = op == OP_LWL || op == OP_SWL;
	bool load = op == OP_LWL || op == OP_LWR;

	if (left)
		jit_comr(shift, shift);
	jit_andi(shift, shift, 3);
	jit_lshi(shift, shift, 3);

	jit_movi(mask, 0xffffffff);
	if (left == load)
		jit_lshr(mask, mask, shift);
	else
		jit_rshr_u(mask, mask, shift);
	jit_comr(mask, mask);
}

static bool rec_unaligned_inline_regs(const struct lightrec_cstate *cstate,
				      const struct opcode *op)
{
	return NUM_REGS + NUM_TEMPS > UNALIGNED_REGS &&
		rec_unaligned_inline(cstate, op);
}

static void rec_load_unaligned(struct lightrec_cstate *cstate,
			       const struct block *block, u16 offset)
{
	const struct lightrec_state *state = cstate->state;
	struct regcache *reg_cache = cstate->reg_cache;
	const struct opcode *op = &block->opcode_list[offset];
	const union code c = op->c;
	jit_state_t *_jit = block->_jit;
	struct regcache_snapshot entry_regs, join_regs;
	jit_node_t *to_ram, *to_slow, *to_word, *to_end;
	u8 rs, rt, tmp, mask, word;

	/* With a load delay the register may have another load to come */
	if (!c.i.rt || op_flag_load_discard(op->flags) ||
	    (op_flag_load_delay(op->flags) && !cstate->no_load_delay) ||
	    !rec_unaligned_inline_regs(cstate, op)) {
		rec_io(cstate, block, offset, true, true);
		return;
	}

	_jit_note(block->_jit, __FILE__, __LINE__);

	/* All registers are there before the first branch: what is spilled for
	 * them is on every path */
	rs  = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
	if (c.i.imm)
		jit_addi(tmp, rs, (s16)c.i.imm);
	else
		jit_movr(tmp, rs);
	lightrec_free_reg(reg_cache, rs);
	jit_andi(tmp, tmp, 0x1fffffff);

	rt   = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rt, 0);
	word = lightrec_alloc_reg_temp(reg_cache, _jit);
	mask = lightrec_alloc_reg_temp(reg_cache, _jit);

	/* RAM and its mirrors, or the scratchpad */
	to_ram = jit_blti_u(tmp, RAM_WINDOW_SIZE);
	jit_subi(tmp, tmp, 0x1f800000);
	to_slow = jit_bgei_u(tmp, 0x400);

	jit_movi(word, state->offset_scratch + 0x1f800000);
	to_word = jit_jmpi();

	jit_patch(to_ram);
	if (!state->mirrors_mapped)
		jit_andi(tmp, tmp, state->ram_size - 1);
	jit_movi(word, state->offset_ram);

	jit_patch(to_word);
	jit_addr(word, word, tmp);
	jit_andi(word, word, ~(jit_word_t)3);
	jit_ldr_ui(word, word);

	rec_unaligned_shift(_jit, c.i.op, tmp, mask);
	if (c.i.op == OP_LWL)
		jit_lshr(word, word, tmp);
	else
		jit_rshr_u(word, word, tmp);
	jit_andr(mask, mask, rt);

	lightrec_regcache_enter_branch(reg_cache, &entry_regs);
	lightrec_free_reg(reg_cache, tmp);
	lightrec_free_reg(reg_cache, rt);
	rt = lightrec_alloc_reg_out(reg_cache, _jit, c.i.rt, REG_EXT);
	jit_orr(rt, word, mask);
#if __WORDSIZE == 64
	jit_extr_i(rt, rt);
#endif
	lightrec_free_reg(reg_cache, rt);
	lightrec_free_reg(reg_cache, mask);
	lightrec_free_reg(reg_cache, word);
	lightrec_regcache_enter_branch(reg_cache, &join_regs);
	to_end = jit_jmpi();

	lightrec_regcache_leave_branch(reg_cache, &entry_regs);
	jit_patch(to_slow);
	lightrec_free_reg(reg_cache, tmp);
	lightrec_free_reg(reg_cache, lightrec_alloc_reg_in(reg_cache, _jit, c.i.rt, 0));
	lightrec_free_reg(reg_cache, mask);
	lightrec_free_reg(reg_cache, word);
	rec_io(cstate, block, offset, true, true);
	lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);

	jit_patch(to_end);
}

/* To an address that is in memory which is at addr_offset on the host */
static void rec_store_unaligned_to(struct lightrec_cstate *cstate,
				   const struct block *block, u16 offset,
				   uintptr_t addr_offset)
{
	struct regcache *reg_cache = cstate->reg_cache;
	const union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rs, rt, tmp, mask, word, addr;

	rs  = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
	if (c.i.imm)
		jit_addi(tmp, rs, (s16)c.i.imm);
	else
		jit_movr(tmp, rs);
	lightrec_free_reg(reg_cache, rs);
	jit_andi(tmp, tmp, 0x1fffffff);

	word = lightrec_alloc_reg_temp(reg_cache, _jit);
	addr = lightrec_alloc_reg_temp(reg_cache, _jit);

	jit_movi(addr, addr_offset);
	jit_addr(addr, addr, tmp);
	jit_andi(addr, addr, ~(jit_word_t)3);
	jit_ldr_ui(word, addr);

	mask = lightrec_alloc_reg_temp(reg_cache, _jit);
	rec_unaligned_shift(_jit, c.i.op, tmp, mask);
	jit_andr(word, word, mask);

	/* What is above 32 bits must not be shifted in from there */
	rt = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rt, 0);
	if (c.i.op == OP_SWL) {
#if __WORDSIZE == 64
		jit_extr_ui(mask, rt);
		jit_rshr_u(mask, mask, tmp);
#else
		jit_rshr_u(mask, rt, tmp);
#endif
	} else {
		jit_lshr(mask, rt, tmp);
	}
	lightrec_free_reg(reg_cache, rt);

	jit_orr(word, word, mask);
	jit_str_i(addr, word);

	lightrec_free_reg(reg_cache, mask);
	lightrec_free_reg(reg_cache, addr);
	lightrec_free_reg(reg_cache, word);
	lightrec_free_reg(reg_cache, tmp);
}

/* As rec_store_guarded(), whose arms join the same way */
static void rec_store_unaligned(struct lightrec_cstate *cstate,
				const struct block *block, u16 offset)
{
	const struct lightrec_state *state = cstate->state;
	struct regcache *reg_cache = cstate->reg_cache;
	const struct opcode *op = &block->opcode_list[offset];
	const union code c = op->c;
	jit_state_t *_jit = block->_jit;
	struct regcache_snapshot entry_regs, join_regs;
	jit_node_t *to_ram, *to_slow, *end_ram, *end_scratch;
	u8 rs, tmp;

	if (!rec_unaligned_inline_regs(cstate, op)) {
		rec_io(cstate, block, offset, true, false);
		return;
	}

	_jit_note(block->_jit, __FILE__, __LINE__);

	lightrec_free_reg(reg_cache, lightrec_alloc_reg_in(reg_cache, _jit, c.i.rt, 0));
	rs  = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
	if (c.i.imm)
		jit_addi(tmp, rs, (s16)c.i.imm);
	else
		jit_movr(tmp, rs);
	lightrec_free_reg(reg_cache, rs);
	jit_andi(tmp, tmp, 0x1fffffff);

	to_ram = jit_blti_u(tmp, state->ram_size);
	jit_subi(tmp, tmp, 0x1f800000);
	to_slow = jit_bgei_u(tmp, 0x400);
	lightrec_free_reg(reg_cache, tmp);
	lightrec_regcache_enter_branch(reg_cache, &entry_regs);

	rec_store_unaligned_to(cstate, block, offset, state->offset_scratch);
	lightrec_regcache_enter_branch(reg_cache, &join_regs);
	end_scratch = jit_jmpi();

	lightrec_regcache_leave_branch(reg_cache, &entry_regs);
	jit_patch(to_ram);
	rec_store_invalidate_blocks(cstate, block, offset);
	rec_store_unaligned_to(cstate, block, offset, state->offset_ram);
	lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);
	end_ram = jit_jmpi();

	lightrec_regcache_leave_branch(reg_cache, &entry_regs);
	jit_patch(to_slow);
	rec_io(cstate, block, offset, true, false);
	lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);

	jit_patch(end_ram);
	jit_patch(end_scratch);
}

static jit_code_t rec_indexed(jit_code_t code)
{
	switch (code) {
	case jit_code_ldxi_c:	return jit_code_ldxr_c;
	case jit_code_ldxi_uc:	return jit_code_ldxr_uc;
	case jit_code_ldxi_s:	return jit_code_ldxr_s;
	case jit_code_ldxi_us:	return jit_code_ldxr_us;
	case jit_code_ldxi_i:	return jit_code_ldxr_i;
	case jit_code_stxi_c:	return jit_code_stxr_c;
	case jit_code_stxi_s:	return jit_code_stxr_s;
	default:		return jit_code_stxr_i;
	}
}

/* The most registers the functions below hold at a time */
#define ACCESS_REGS	5

/* Whether a load or a store can have its address made once, tested, and
 * added to where RAM is on the host */
static bool rec_access_once(const struct opcode *op)
{
	return !is_big_endian() && NUM_REGS + NUM_TEMPS > ACCESS_REGS
		&& op->i.op != OP_META_LWU;
}

/* tmp has an address that is not in RAM, less *base. Where it is in the len
 * bytes at 'at', which are at addr_offset + at on the host, make it what
 * added to state->offset_ram gives them, and go to 'access'. */
static void rec_access_elsewhere(const struct lightrec_state *state,
				 jit_state_t *_jit, u8 tmp, u32 *base, u32 at,
				 u32 len, uintptr_t addr_offset, jit_node_t *access)
{
	jit_node_t *to_next;

	jit_subi(tmp, tmp, (jit_word_t)at - (jit_word_t)*base);
	*base = at;

	to_next = jit_bgei_u(tmp, len);
	jit_addi(tmp, tmp, (jit_word_t)(addr_offset + at - state->offset_ram));
	jit_patch_at(jit_jmpi(), access);
	jit_patch(to_next);
}

/* A store whose address is tested at run time, for being in RAM where the
 * optimizer could not tell (known_ram: it could), and for cached code. It is
 * inline where no cached code is near. What it takes for a word that has
 * some (rec_store_ram(), or the wrapper in a delay slot) is out of the way,
 * as are the scratchpad, patch memory and everything else, which the wrapper
 * resolves. All of them join with the registers as the first leaves them. */
static void rec_store_once(struct lightrec_cstate *cstate,
			   const struct block *block, u16 offset,
			   jit_code_t code, jit_code_t swap_code, bool known_ram)
{
	const struct lightrec_state *state = cstate->state;
	struct regcache *reg_cache = cstate->reg_cache;
	const struct opcode *op = &block->opcode_list[offset];
	const union code c = op->c;
	jit_state_t *_jit = block->_jit;
	struct regcache_snapshot entry_regs, free_regs, join_regs, code_regs;
	jit_node_t *access, *to_io = NULL, *to_other = NULL, *to_code = NULL, *to_end[3];
	jit_node_t *none, *has_code = NULL, *has_code2 = NULL, *to_not_patch;
	bool test = !rec_store_untested(state, op->flags);
	bool in_ds = rec_store_in_ds(block, offset);
	u32 patch_len = op_flag_no_mask(op->flags) ? 0 : rec_patch_len(state);
	u8 rs, rt, tmp, tmp2, ram, in_reg = c.i.op == OP_SWC2 ? REG_TEMP : c.i.rt;
	unsigned int i, nb_end = 0;
	u32 base = 0;

	_jit_note(block->_jit, __FILE__, __LINE__);

	/* All registers are there before the first branch: what is spilled for
	 * them is on every path */
	rs  = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
	if (c.i.imm)
		jit_addi(tmp, rs, (s16)c.i.imm);
	else
		jit_movr(tmp, rs);
	lightrec_free_reg(reg_cache, rs);
	jit_andi(tmp, tmp, known_ram ? state->ram_size - 1 : 0x1fffffff);

	rt   = lightrec_alloc_reg_in(reg_cache, _jit, in_reg, 0);
	ram  = lightrec_alloc_reg_temp_with_value(reg_cache, _jit, state->offset_ram);
	tmp2 = lightrec_alloc_reg_temp(reg_cache, _jit);
	lightrec_regcache_enter_branch(reg_cache, &entry_regs);

	if (!known_ram)
		to_other = jit_bgei_u(tmp, state->ram_size);
	if (test) {
		rec_code_flags(cstate, _jit, tmp2, tmp);
		to_code = jit_bnei(tmp2, 0);
	}

	access = jit_label();
	jit_new_node_www(rec_indexed(code), ram, tmp, rt);

	lightrec_free_reg(reg_cache, tmp2);
	lightrec_free_reg(reg_cache, ram);
	lightrec_free_reg(reg_cache, rt);
	lightrec_free_reg(reg_cache, tmp);
	lightrec_regcache_enter_branch(reg_cache, &join_regs);
	to_end[nb_end++] = jit_jmpi();
	lightrec_regcache_enter_branch(reg_cache, &free_regs);

	if (test) {
		/* Some of the 32 words have cached code: this one? */
		jit_patch(to_code);
		if (in_ds) {
			has_code = rec_store_code_test(cstate, block, offset,
						       true, &none);
			jit_patch(none);
			lightrec_regcache_enter_branch(reg_cache, &code_regs);
			rec_store_memory(cstate, block, offset, code, swap_code,
					 state->offset_ram, rec_ram_mask(state));
		} else {
			rec_store_ram(cstate, block, offset, code, swap_code);
		}
		lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);
		to_end[nb_end++] = jit_jmpi();
	}

	if (!known_ram) {
		lightrec_regcache_leave_branch(reg_cache, &entry_regs);
		jit_patch(to_other);
		rec_access_elsewhere(state, _jit, tmp, &base, 0x1f800000, 0x400,
				     state->offset_scratch, access);

		if (patch_len) {
			/* Where the store hits no compiled code: the word's
			 * bit in patch_code_map is clear */
			jit_subi(tmp, tmp, (jit_word_t)PATCH_MEM_BASE - 0x1f800000);
			base = PATCH_MEM_BASE;
			to_not_patch = jit_bgei_u(tmp, patch_len);
			jit_rshi_u(tmp2, tmp, 2);
			jit_addi(tmp2, tmp2, (uintptr_t)state->patch_code_map);
			jit_ldr_uc(tmp2, tmp2);
			has_code2 = jit_bnei(tmp2, 0);
			rec_access_elsewhere(state, _jit, tmp, &base,
					     PATCH_MEM_BASE, patch_len,
					     rec_patch_offset(state), access);
			jit_patch(to_not_patch);
			jit_patch(has_code2);
		}
	}

	if (!known_ram || has_code) {
		if (has_code) {
			/* The test has taken registers of its own: what the
			 * other ways here have in them is put back */
			if (!known_ram)
				to_io = jit_jmpi();
			jit_patch(has_code);
			lightrec_regcache_leave_branch(reg_cache, &code_regs);
			lightrec_regcache_rejoin_branch(reg_cache, _jit, &free_regs);
			if (to_io)
				jit_patch(to_io);
		}
		lightrec_regcache_leave_branch(reg_cache, &free_regs);
		rec_io(cstate, block, offset, true, false);
		lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);
	}

	for (i = 0; i < nb_end; i++)
		jit_patch(to_end[i]);
}

/* As rec_store_once(): in RAM or one of its mirrors, else in the scratchpad,
 * the BIOS or patch memory, else wherever the wrapper finds it */
static void rec_load_once(struct lightrec_cstate *cstate,
			  const struct block *block, u16 offset,
			  jit_code_t code, bool is_unsigned)
{
	const struct lightrec_state *state = cstate->state;
	struct regcache *reg_cache = cstate->reg_cache;
	const struct opcode *op = &block->opcode_list[offset];
	const union code c = op->c;
	bool load_delay = op_flag_load_discard(op->flags) ||
		(op_flag_load_delay(op->flags) && !cstate->no_load_delay);
	u8 out_reg = load_delay || c.i.op == OP_LWC2 ? REG_TEMP : c.i.rt;
	u32 patch_len = op_flag_no_mask(op->flags) ? 0 : rec_patch_len(state);
	jit_state_t *_jit = block->_jit;
	struct regcache_snapshot entry_regs, join_regs;
	jit_node_t *access, *to_other, *to_end;
	u8 rs, rt, tmp, ram;
	u32 base = 0;

	_jit_note(block->_jit, __FILE__, __LINE__);

	rs  = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
	if (c.i.imm)
		jit_addi(tmp, rs, (s16)c.i.imm);
	else
		jit_movr(tmp, rs);
	lightrec_free_reg(reg_cache, rs);
	jit_andi(tmp, tmp, 0x1fffffff);

	ram = lightrec_alloc_reg_temp_with_value(reg_cache, _jit, state->offset_ram);
	lightrec_regcache_enter_branch(reg_cache, &entry_regs);

	to_other = jit_bgei_u(tmp, RAM_WINDOW_SIZE);
	if (!state->mirrors_mapped)
		jit_andi(tmp, tmp, state->ram_size - 1);

	access = jit_label();
	lightrec_free_reg(reg_cache, tmp);
	lightrec_free_reg(reg_cache, ram);
	rt = lightrec_alloc_reg_out(reg_cache, _jit, out_reg,
				    is_unsigned ? REG_EXT | REG_ZEXT : REG_EXT);
	jit_new_node_www(rec_indexed(code), rt, ram, tmp);
	lightrec_free_reg(reg_cache, rt);
	lightrec_regcache_enter_branch(reg_cache, &join_regs);
	to_end = jit_jmpi();

	lightrec_regcache_leave_branch(reg_cache, &entry_regs);
	jit_patch(to_other);
	rec_access_elsewhere(state, _jit, tmp, &base, 0x1f800000, 0x400,
			     state->offset_scratch, access);
	rec_access_elsewhere(state, _jit, tmp, &base, 0x1fc00000, BIOS_SIZE,
			     state->offset_bios, access);
	if (patch_len)
		rec_access_elsewhere(state, _jit, tmp, &base, PATCH_MEM_BASE,
				     patch_len, rec_patch_offset(state), access);

	lightrec_free_reg(reg_cache, ram);
	lightrec_free_reg(reg_cache, tmp);
	rec_io(cstate, block, offset, false, true);
	lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);

	jit_patch(to_end);
}

/* The most registers rec_pgxp_plain_access() holds at a time */
#define PGXP_PLAIN_REGS	5

/* The GTE's data registers whose moves are PGXP's own: of a FIFO, whose place
 * there changes, and those that are others' bits or a count */
#define PGXP_GTE_NOT_PLAIN	0xf070f000

static unsigned int cp2d_i_offset(u8 reg);
static unsigned int cp2d_s_offset(u8 reg);

static bool rec_pgxp_plain(const struct lightrec_cstate *cstate,
			   const struct opcode *op)
{
	const struct lightrec_state *state = cstate->state;

	if (!state->ops.pgxp_plain || is_big_endian()
	    || NUM_REGS + NUM_TEMPS <= PGXP_PLAIN_REGS
	    || !state->maps[PSX_MAP_KERNEL_USER_RAM].ops
	    || LIGHTREC_FLAGS_GET_IO_MODE(op->flags) != LIGHTREC_IO_HW)
		return false;

	switch (op->i.op) {
	case OP_LB: case OP_LBU: case OP_LH: case OP_LHU: case OP_LW:
		return op->i.rt && !op_flag_load_discard(op->flags)
			&& (!op_flag_load_delay(op->flags) || cstate->no_load_delay);
	case OP_SH: case OP_SW:
		/* ($zero has a value: 0, 0) */
		return op->i.rt;
	case OP_SB:
		return true;
	case OP_LWC2:
		return !(PGXP_GTE_NOT_PLAIN & BIT(op->i.rt));
	default:
		return false;
	}
}

static jit_pointer_t rec_pgxp_reg(const struct lightrec_cstate *cstate,
				  union code c, u32 field)
{
	const struct lightrec_pgxp_plain *plain = cstate->state->ops.pgxp_plain;
	const void *regs = c.i.op == OP_LWC2 ? plain->gte_data : plain->regs;

	return (jit_pointer_t)((uintptr_t)regs + c.i.rt * plain->stride + field);
}

/* tmp has an address less *base. Where it is in the len bytes at 'at', give
 * in word the number of its word to PGXP, make tmp as
 * rec_access_elsewhere() does and go to 'access', but not where code_map, if
 * there is one, has the word as cached code. */
static void rec_pgxp_elsewhere(const struct lightrec_state *state,
			       jit_state_t *_jit, u8 tmp, u8 word, u32 *base,
			       u32 at, u32 len, uintptr_t addr_offset,
			       u32 first, const u8 *code_map,
			       jit_node_t *access)
{
	jit_node_t *to_next, *has_code = NULL;

	jit_subi(tmp, tmp, (jit_word_t)at - (jit_word_t)*base);
	*base = at;

	to_next = jit_bgei_u(tmp, len);
	jit_rshi_u(word, tmp, 2);
	if (code_map) {
		jit_addi(word, word, (uintptr_t)code_map);
		jit_ldr_uc(word, word);
		has_code = jit_bnei(word, 0);
		jit_rshi_u(word, tmp, 2);
	}
	jit_addi(word, word, first);
	jit_addi(tmp, tmp, (jit_word_t)(addr_offset + at - state->offset_ram));
	jit_patch_at(jit_jmpi(), access);
	jit_patch(to_next);
	if (has_code)
		jit_patch(has_code);
}

/* An access of the size PGXP follows: where neither the word nor, for a
 * store, the register has a value it knows, and no cached code is near what
 * is stored to, it is inline. Else the wrapper has it all to do. The two
 * join with the registers as the first leaves them. */
static void rec_pgxp_plain_access(struct lightrec_cstate *cstate,
				  const struct block *block, u16 offset,
				  jit_code_t code, bool is_unsigned)
{
	const struct lightrec_state *state = cstate->state;
	const struct lightrec_pgxp_plain *plain = state->ops.pgxp_plain;
	struct regcache *reg_cache = cstate->reg_cache;
	const struct opcode *op = &block->opcode_list[offset];
	const union code c = op->c;
	const u8 rt_no = c.i.rt;
	bool store = c.i.op == OP_SB || c.i.op == OP_SH || c.i.op == OP_SW;
	bool half = c.i.op == OP_LH || c.i.op == OP_LHU;
	bool cop2 = c.i.op == OP_LWC2;
	/* what a load of a byte leaves does not depend on the word */
	bool look = c.i.op != OP_LB && c.i.op != OP_LBU;
	u32 patch_len = rec_patch_len(state);
	jit_state_t *_jit = block->_jit;
	struct regcache_snapshot entry_regs, join_regs;
	jit_node_t *to_io[3], *to_other, *to_end, *access;
	unsigned int i, nb_io = 0;
	u8 rs, rt = 0, tmp, tmp2, word, ram;
	u32 base = 0;

	_jit_note(block->_jit, __FILE__, __LINE__);

	/* All registers are there before the first branch: what is spilled for
	 * them is on every path */
	rs  = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
	if (c.i.imm)
		jit_addi(tmp, rs, (s16)c.i.imm);
	else
		jit_movr(tmp, rs);
	lightrec_free_reg(reg_cache, rs);
	jit_andi(tmp, tmp, 0x1fffffff);

	if (store)
		rt = lightrec_alloc_reg_in(reg_cache, _jit, rt_no, 0);
	ram  = lightrec_alloc_reg_temp_with_value(reg_cache, _jit, state->offset_ram);
	word = lightrec_alloc_reg_temp(reg_cache, _jit);
	tmp2 = lightrec_alloc_reg_temp(reg_cache, _jit);
	lightrec_regcache_enter_branch(reg_cache, &entry_regs);

	to_other = jit_bgei_u(tmp, state->ram_size);
	if (store && !rec_store_untested(state, op->flags)) {
		rec_code_flags(cstate, _jit, tmp2, tmp);
		to_io[nb_io++] = jit_bnei(tmp2, 0);
	}
	if (look)
		jit_rshi_u(word, tmp, 2);

	access = jit_label();
	if (look) {
		jit_rshi_u(tmp2, word, 5);
		jit_lshi(tmp2, tmp2, 2);
		jit_ldxi_ui(tmp2, tmp2, (jit_word_t)(uintptr_t)plain->words);
		jit_andi(word, word, 0x1f);
		jit_rshr_u(tmp2, tmp2, word);
		jit_andi(tmp2, tmp2, 1);
		to_io[nb_io++] = jit_bnei(tmp2, 0);
	}

	if (store) {
		if (c.i.op != OP_SB) {
			jit_ldi_ui(tmp2, rec_pgxp_reg(cstate, c, plain->flags));
			if (c.i.op == OP_SH)
				jit_andi(tmp2, tmp2, plain->low_flags);
			to_io[nb_io++] = jit_bnei(tmp2, 0);
		}
		jit_new_node_www(rec_indexed(code), ram, tmp, rt);
	} else {
		if (!look)
			jit_movi(tmp2, 0);
		/* (tmp2 is 0) */
		jit_sti_i(rec_pgxp_reg(cstate, c, plain->count), tmp2);
		if (c.i.op == OP_LHU)
			jit_sti_i(rec_pgxp_reg(cstate, c, plain->upper), tmp2);
		if (half)
			jit_movi(tmp2, plain->half_flags);
		jit_sti_i(rec_pgxp_reg(cstate, c, plain->flags), tmp2);

		jit_new_node_www(rec_indexed(code), tmp2, ram, tmp);
		if (half)
			jit_sti_i(rec_pgxp_reg(cstate, c, plain->value), tmp2);
		if (c.i.op == OP_LH) {
			jit_rshi(word, tmp2, 31);
			jit_andi(word, word, 0xbf800000);
			jit_sti_i(rec_pgxp_reg(cstate, c, plain->upper), word);
		}
	}
	lightrec_free_reg(reg_cache, word);
	lightrec_free_reg(reg_cache, ram);
	lightrec_free_reg(reg_cache, tmp);
	if (store) {
		lightrec_free_reg(reg_cache, rt);
	} else if (cop2) {
		jit_stxi_i(cp2d_i_offset(rt_no), LIGHTREC_REG_STATE, tmp2);
	} else {
		rt = lightrec_alloc_reg_out(reg_cache, _jit, rt_no,
					    is_unsigned ? REG_EXT | REG_ZEXT : REG_EXT);
		jit_movr(rt, tmp2);
		lightrec_free_reg(reg_cache, rt);
	}
	lightrec_free_reg(reg_cache, tmp2);
	lightrec_regcache_enter_branch(reg_cache, &join_regs);
	to_end = jit_jmpi();

	lightrec_regcache_leave_branch(reg_cache, &entry_regs);
	jit_patch(to_other);
	rec_pgxp_elsewhere(state, _jit, tmp, word, &base, 0x1f800000, 0x400,
			   state->offset_scratch, plain->scratch, NULL, access);
	if (patch_len)
		rec_pgxp_elsewhere(state, _jit, tmp, word, &base, PATCH_MEM_BASE,
				   patch_len, rec_patch_offset(state),
				   plain->patch,
				   store ? state->patch_code_map : NULL, access);
	for (i = 0; i < nb_io; i++)
		jit_patch(to_io[i]);
	lightrec_free_reg(reg_cache, tmp2);
	lightrec_free_reg(reg_cache, word);
	lightrec_free_reg(reg_cache, ram);
	if (store)
		lightrec_free_reg(reg_cache, rt);
	lightrec_free_reg(reg_cache, tmp);
	rec_io(cstate, block, offset, store, !store && !cop2);
	lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);

	jit_patch(to_end);
}

/* PGXP's half of a move from register from_no of 'from' to register to_no of
 * 'to': all it has there but the flags in 'drop', or that there is nothing. A
 * value has the word that it is of, and is none to who finds the register with
 * another: whether it still has this one is not looked at here. */
static void rec_pgxp_move(struct lightrec_cstate *cstate,
			  const struct block *block, const void *from,
			  u8 from_no, const void *to, u8 to_no, u32 drop)
{
	const struct lightrec_pgxp_plain *plain = cstate->state->ops.pgxp_plain;
	struct regcache *reg_cache = cstate->reg_cache;
	jit_state_t *_jit = block->_jit;
	uintptr_t src = (uintptr_t)from + from_no * plain->stride;
	uintptr_t dst = (uintptr_t)to + to_no * plain->stride;
	uintptr_t first = src < dst ? src : dst;
	jit_word_t src_at = src - first, dst_at = dst - first;
	jit_node_t *to_plain, *to_end;
	u8 base, flags, tmp;
	u32 field;

	_jit_note(block->_jit, __FILE__, __LINE__);

	base  = lightrec_alloc_reg_temp(reg_cache, _jit);
	flags = lightrec_alloc_reg_temp(reg_cache, _jit);
	tmp   = lightrec_alloc_reg_temp(reg_cache, _jit);

	jit_movi(base, first);
	jit_ldxi_ui(flags, base, src_at + plain->flags);
	to_plain = jit_beqi(flags, 0);

	/* By field: a wide load of what was just stored in parts waits */
	for (field = 0; field < plain->stride; field += sizeof(u32)) {
		if (field == plain->flags)
			continue;
		jit_ldxi_i(tmp, base, src_at + field);
		jit_stxi_i(dst_at + field, base, tmp);
	}
	if (drop)
		jit_andi(flags, flags, (u32)~drop);
	jit_stxi_i(dst_at + plain->flags, base, flags);
	to_end = jit_jmpi();

	jit_patch(to_plain);
	/* (flags is 0) */
	jit_stxi_i(dst_at + plain->flags, base, flags);
	jit_stxi_i(dst_at + plain->count, base, flags);
	jit_patch(to_end);

	lightrec_free_reg(reg_cache, tmp);
	lightrec_free_reg(reg_cache, flags);
	lightrec_free_reg(reg_cache, base);
}

/* MFC2, MTC2 and CTC2 while PGXP follows them, all inline */
static bool rec_pgxp_gte_move(struct lightrec_cstate *cstate,
			      const struct block *block, u16 offset)
{
	const struct lightrec_ops *ops = &cstate->state->ops;
	const struct lightrec_pgxp_plain *plain = ops->pgxp_plain;
	const struct opcode *op = &block->opcode_list[offset];
	const union code c = op->c;
	u8 rd = c.r.rd, rt = c.r.rt;

	if (!plain || !ops->pgxp_mfc2 || !ops->pgxp_mtc2 || !rt
	    || is_big_endian())
		return false;

	switch (c.r.rs) {
	case OP_CP2_BASIC_MFC2:
		if ((PGXP_GTE_NOT_PLAIN & BIT(rd)) || rec_mfc_is_delayed(cstate, op))
			return false;
		rec_cp2_word_mfc2(cstate, block, rd, rt);
		rec_pgxp_move(cstate, block, plain->gte_data, rd,
			      plain->regs, rt, plain->mfc2_drop);
		return true;
	case OP_CP2_BASIC_MTC2:
		if (PGXP_GTE_NOT_PLAIN & BIT(rd))
			return false;
		rec_cp2_word_mtc2(cstate, block, rd, rt);
		rec_pgxp_move(cstate, block, plain->regs, rt,
			      plain->gte_data, rd, plain->mtc2_drop);
		return true;
	case OP_CP2_BASIC_CTC2:
		rec_cp2_word_ctc2(cstate, block, rd, rt);
		rec_pgxp_move(cstate, block, plain->regs, rt,
			      plain->gte_ctrl, rd, 0);
		return true;
	default:
		return false;
	}
}

/* The data registers whose word is not in one piece (rec_cp2_word_mfc2), and
 * the last position once more, 15 */
#define PGXP_GTE_NOT_STORED	0xf0808000

/* SWC2 with PGXP on, inline in RAM and the scratchpad with all that PGXP has
 * for the word. The others, a store that hits code and a value that is not the
 * register's any more are the console's. */
static bool rec_pgxp_swc2(struct lightrec_cstate *cstate,
			  const struct block *block, u16 offset)
{
	const struct lightrec_state *state = cstate->state;
	const struct lightrec_pgxp_plain *plain = state->ops.pgxp_plain;
	struct regcache *reg_cache = cstate->reg_cache;
	const struct opcode *op = &block->opcode_list[offset];
	const union code c = op->c;
	const u8 reg = c.i.rt;
	const bool sxy = reg >= 12 && reg < 15, rgb = reg >= 20 && reg < 23;
	jit_state_t *_jit = block->_jit;
	struct regcache_snapshot entry_regs, join_regs;
	jit_node_t *to_io[3], *to_other, *to_plain, *to_none, *to_end[2];
	jit_node_t *skip, *common;
	unsigned int i, nb_io = 0;
	u8 rs, addr, val, src, dst, tmp;
	u32 field;

	if (!plain || !plain->ram_entries || is_big_endian()
	    || NUM_REGS + NUM_TEMPS <= PGXP_PLAIN_REGS
	    || !state->maps[PSX_MAP_KERNEL_USER_RAM].ops
	    || LIGHTREC_FLAGS_GET_IO_MODE(op->flags) != LIGHTREC_IO_HW
	    || (PGXP_GTE_NOT_STORED & BIT(reg)))
		return false;

	_jit_note(block->_jit, __FILE__, __LINE__);

	rs   = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	addr = lightrec_alloc_reg_temp(reg_cache, _jit);
	if (c.i.imm)
		jit_addi(addr, rs, (s16)c.i.imm);
	else
		jit_movr(addr, rs);
	lightrec_free_reg(reg_cache, rs);
	jit_andi(addr, addr, 0x1fffffff);

	val = lightrec_alloc_reg_temp(reg_cache, _jit);
	src = lightrec_alloc_reg_temp(reg_cache, _jit);
	dst = lightrec_alloc_reg_temp(reg_cache, _jit);
	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
	lightrec_regcache_enter_branch(reg_cache, &entry_regs);

	/* The word */
	if (BIT(reg) & 0x00000f2a)
		jit_ldxi_s(val, LIGHTREC_REG_STATE, cp2d_s_offset(reg));
	else if (BIT(reg) & 0x000f0080)
		jit_ldxi_us(val, LIGHTREC_REG_STATE, cp2d_s_offset(reg));
	else
		jit_ldxi_i(val, LIGHTREC_REG_STATE, cp2d_i_offset(reg));

	/* What PGXP has for the register, and whether it is that word's */
	if (sxy || rgb) {
		jit_ldi_ui(src, (jit_pointer_t)(sxy ? plain->sxy_first
						: plain->rgb_first));
		i = reg - (sxy ? 12 : 20);
		if (i) {
			jit_addi(src, src, i);
			skip = jit_blti_u(src, 3);
			jit_subi(src, src, 3);
			jit_patch(skip);
		}
		jit_muli(src, src, plain->stride);
		jit_movi(tmp, (uintptr_t)(sxy ? plain->sxy : plain->rgb));
		jit_addr(src, src, tmp);
	} else {
		jit_movi(src, (uintptr_t)plain->gte_data + reg * plain->stride);
	}
	jit_ldxi_ui(tmp, src, plain->flags);
	to_plain = jit_beqi(tmp, 0);
	jit_ldxi_i(tmp, src, plain->value);
	to_io[nb_io++] = jit_bner(tmp, val);
	jit_patch(to_plain);

	/* Store it; then val is the word's place among PGXP's, and dst has the
	 * entries from place 0 on */
	to_other = jit_bgei_u(addr, state->ram_size);
	if (!rec_store_untested(state, op->flags)) {
		rec_code_flags(cstate, _jit, tmp, addr);
		to_io[nb_io++] = jit_bnei(tmp, 0);
	}
	jit_movi(dst, state->offset_ram);
	jit_stxr_i(dst, addr, val);
	jit_movi(dst, (uintptr_t)plain->ram_entries);
	jit_rshi_u(val, addr, 2);

	common = jit_label();
	jit_ldxi_ui(tmp, src, plain->flags);
	to_plain = jit_beqi(tmp, 0);

	jit_muli(addr, val, plain->stride);
	jit_addr(dst, dst, addr);
	/* By field: as rec_pgxp_move() */
	for (field = 0; field < plain->stride; field += sizeof(u32)) {
		jit_ldxi_i(tmp, src, field);
		jit_stxi_i(field, dst, tmp);
	}

	jit_rshi_u(dst, val, 5);
	jit_lshi(dst, dst, 2);
	jit_ldxi_ui(tmp, dst, (jit_word_t)(uintptr_t)plain->words);
	jit_andi(addr, val, 0x1f);
	jit_movi(src, 1);
	jit_lshr(src, src, addr);
	jit_orr(tmp, tmp, src);
	jit_stxi_i((jit_word_t)(uintptr_t)plain->words, dst, tmp);
	jit_movi(tmp, 1);
	jit_rshi_u(val, val, plain->changed_shift);
	jit_stxi_c((jit_word_t)(uintptr_t)plain->entry_changed, val, tmp);
	to_end[0] = jit_jmpi();

	/* None: nor has the word one now */
	jit_patch(to_plain);
	jit_rshi_u(dst, val, 5);
	jit_lshi(dst, dst, 2);
	jit_ldxi_ui(tmp, dst, (jit_word_t)(uintptr_t)plain->words);
	jit_andi(addr, val, 0x1f);
	jit_rshr_u(src, tmp, addr);
	jit_andi(src, src, 1);
	to_none = jit_beqi(src, 0);
	jit_lshr(src, src, addr);
	jit_xorr(tmp, tmp, src);
	jit_stxi_i((jit_word_t)(uintptr_t)plain->words, dst, tmp);
	jit_movi(tmp, 1);
	jit_rshi_u(val, val, plain->changed_shift);
	jit_stxi_c((jit_word_t)(uintptr_t)plain->entry_changed, val, tmp);
	jit_patch(to_none);
	to_end[1] = jit_jmpi();

	/* The scratchpad */
	jit_patch(to_other);
	jit_subi(addr, addr, 0x1f800000);
	to_io[nb_io++] = jit_bgei_u(addr, 0x400);
	jit_movi(dst, state->offset_scratch + 0x1f800000);
	jit_stxr_i(dst, addr, val);
	jit_movi(dst, (uintptr_t)plain->scratch_entries
		 - (uintptr_t)plain->scratch * plain->stride);
	jit_rshi_u(val, addr, 2);
	jit_addi(val, val, plain->scratch);
	jit_patch_at(jit_jmpi(), common);

	lightrec_free_reg(reg_cache, tmp);
	lightrec_free_reg(reg_cache, dst);
	lightrec_free_reg(reg_cache, src);
	lightrec_free_reg(reg_cache, val);
	lightrec_free_reg(reg_cache, addr);
	lightrec_regcache_enter_branch(reg_cache, &join_regs);

	lightrec_regcache_leave_branch(reg_cache, &entry_regs);
	for (i = 0; i < nb_io; i++)
		jit_patch(to_io[i]);
	lightrec_free_reg(reg_cache, tmp);
	lightrec_free_reg(reg_cache, dst);
	lightrec_free_reg(reg_cache, src);
	lightrec_free_reg(reg_cache, val);
	lightrec_free_reg(reg_cache, addr);
	rec_io(cstate, block, offset, false, false);
	lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);

	jit_patch(to_end[0]);
	jit_patch(to_end[1]);
	return true;
}

static void rec_store_mode(struct lightrec_cstate *state,
			   const struct block *block, u16 offset,
			   jit_code_t code, jit_code_t swap_code)
{
	u32 flags = block->opcode_list[offset].flags;
	u32 mode = LIGHTREC_FLAGS_GET_IO_MODE(flags);
	union code c = block->opcode_list[offset].c;
	bool is_swc2 = c.i.op == OP_SWC2;

	if (rec_pgxp_plain(state, &block->opcode_list[offset])) {
		rec_pgxp_plain_access(state, block, offset, code, false);
		return;
	}

	if (c.i.op == OP_SWC2 && rec_pgxp_swc2(state, block, offset))
		return;

	if (c.i.op == OP_SWL || c.i.op == OP_SWR) {
		rec_store_unaligned(state, block, offset);
		return;
	}

	if (is_swc2) {
		switch (mode) {
		case LIGHTREC_IO_RAM:
		case LIGHTREC_IO_RAM_GUARDED:
		case LIGHTREC_IO_SCRATCH:
		case LIGHTREC_IO_DIRECT:
		case LIGHTREC_IO_DIRECT_HW:
			rec_cp2_do_mfc2(state, block, offset, c.i.rt, REG_TEMP);
			break;
		default:
			break;
		}
	}

	switch (mode) {
	case LIGHTREC_IO_RAM:
		if (!rec_store_untested(state->state, flags)
		    && rec_access_once(&block->opcode_list[offset])) {
			rec_store_once(state, block, offset, code, swap_code, true);
			break;
		}
		rec_store_ram(state, block, offset, code, swap_code);
		break;
	case LIGHTREC_IO_SCRATCH:
		/* The scratchpad direct store masks with 0x1fffffff and adds a
		 * fixed offset with no runtime bounds check; on a sub-par map a
		 * strayed address escapes the scratchpad region into unmapped
		 * space and faults: test it at run time there. */
		if (state->state->mirrors_mapped) {
			rec_store_scratch(state, block, offset, code, swap_code);
			break;
		}
		fallthrough;
	case LIGHTREC_IO_RAM_GUARDED:
	case LIGHTREC_IO_DIRECT:
		/* The host backs RAM, with or without its mirrors, but not the
		 * hardware-register window, and the emitter cannot tell at
		 * compile time whether the address is in it: test it at run
		 * time. */
		if (rec_access_once(&block->opcode_list[offset])) {
			rec_store_once(state, block, offset, code, swap_code, false);
			break;
		}
		rec_store_guarded(state, block, offset, code, swap_code);
		break;
	case LIGHTREC_IO_DIRECT_HW:
		rec_store_io(state, block, offset, code, swap_code);
		break;
	default:
		rec_io(state, block, offset, true, false);
		return;
	}

	if (is_swc2)
		lightrec_discard_reg_if_loaded(state->reg_cache, REG_TEMP);
}

/* A store in a branch delay slot cannot exit the block to have the blocks
 * it overwrites re-validated (code loaded over code that ran before, by a
 * copy loop whose store is in the branch's delay slot). Where the word holds
 * cached code the store is done by the generic path, which invalidates the
 * blocks overlapping it; elsewhere inline.
 *
 * The two arms join, so the generic one has to leave every register as
 * the inline one does: its call takes JIT_R1 and a temporary, and what
 * the inline arm spills or maps is not what it does. It comes second and
 * is brought to the inline arm's mapping (a guest register held dirty in
 * JIT_R1 across the join was stored back after it as whatever the call
 * left there). */
static void rec_store(struct lightrec_cstate *state,
		      const struct block *block, u16 offset,
		      jit_code_t code, jit_code_t swap_code)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	u32 flags = block->opcode_list[offset].flags;
	u32 mode = LIGHTREC_FLAGS_GET_IO_MODE(flags);
	union code c = block->opcode_list[offset].c;
	struct regcache_snapshot entry_regs, join_regs;
	jit_node_t *has_code, *none, *to_end;
	bool in_ds = rec_store_in_ds(block, offset);
	bool to_ram = mode == LIGHTREC_IO_RAM || mode == LIGHTREC_IO_RAM_GUARDED
		|| mode == LIGHTREC_IO_DIRECT;

	if (!in_ds || rec_store_untested(state->state, flags) || !to_ram || (c.i.op != OP_SWL && c.i.op != OP_SWR
	    && rec_access_once(&block->opcode_list[offset]))) {
		/* rec_store_once() has the second arm itself */
		rec_store_mode(state, block, offset, code, swap_code);
		return;
	}

	has_code = rec_store_code_test(state, block, offset, true, &none);
	jit_patch(none);

	lightrec_regcache_enter_branch(reg_cache, &entry_regs);
	rec_store_mode(state, block, offset, code, swap_code);
	lightrec_regcache_enter_branch(reg_cache, &join_regs);
	to_end = jit_b();

	jit_patch(has_code);
	lightrec_regcache_leave_branch(reg_cache, &entry_regs);
	rec_io(state, block, offset, true, false);
	lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);

	jit_patch(to_end);
}

static void rec_SB(struct lightrec_cstate *state,
		   const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_store(state, block, offset, jit_code_stxi_c, 0);
}

static void rec_SH(struct lightrec_cstate *state,
		   const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	if (state->state->ops.sxy_select)
		rec_sxy_move(state, block, offset, block->opcode_list[offset].c);
	rec_store(state, block, offset,
		  jit_code_stxi_s, jit_code_bswapr_us);
}

static void rec_SW(struct lightrec_cstate *state,
		   const struct block *block, u16 offset)

{
	union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, c.i.op == OP_SWC2 ? "rec_SWC2" : "rec_SW");
	if (c.i.op == OP_SW && state->state->ops.sxy_select)
		rec_sxy_move(state, block, offset, c);
	/* cop2_store is told where a screen position goes */
	if (c.i.op == OP_SWC2 && state->state->ops.cop2_store
	    && c.i.rt >= 12 && c.i.rt <= 14) {
		rec_cp2_sxy(state, block, offset);
		return;
	}
	rec_store(state, block, offset,
		  jit_code_stxi_i, jit_code_bswapr_ui);
}

static void rec_SWL(struct lightrec_cstate *state,
		    const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_store(state, block, offset, jit_code_stxi_i, jit_code_bswapr_ui);
}

static void rec_SWR(struct lightrec_cstate *state,
		    const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_store(state, block, offset, jit_code_stxi_i, jit_code_bswapr_ui);
}

static void rec_load_memory(struct lightrec_cstate *cstate,
			    const struct block *block, u16 offset,
			    jit_code_t code, jit_code_t swap_code, bool is_unsigned,
			    uintptr_t addr_offset, u32 addr_mask)
{
	struct lightrec_state *state = cstate->state;
	struct regcache *reg_cache = cstate->reg_cache;
	struct opcode *op = &block->opcode_list[offset];
	bool load_delay = op_flag_load_discard(op->flags) ||
		(op_flag_load_delay(op->flags) && !cstate->no_load_delay);
	jit_state_t *_jit = block->_jit;
	u8 rs, rt, out_reg, addr_reg, flags = REG_EXT;
	bool no_mask = op_flag_no_mask(op->flags);
	union code c = op->c;
	s16 imm;

	if (load_delay || c.i.op == OP_LWC2)
		out_reg = REG_TEMP;
	else if (c.i.rt)
		out_reg = c.i.rt;
	else
		return;

	if (is_unsigned)
		flags |= REG_ZEXT;

	rs = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	rt = lightrec_alloc_reg_out(reg_cache, _jit, out_reg, flags);

	if ((op->i.op == OP_META_LWU && c.i.imm)
	    || (!state->mirrors_mapped && c.i.imm && !no_mask)) {
		jit_addi(rt, rs, (s16)c.i.imm);
		addr_reg = rt;
		imm = 0;
	} else {
		addr_reg = rs;
		imm = (s16)c.i.imm;
	}

	if (op->i.op == OP_META_LWU)
		imm = LIGHTNING_UNALIGNED_32BIT;

	if (!no_mask) {
		rec_and_mask(cstate, _jit, rt, addr_reg, addr_mask);
		addr_reg = rt;
	}

	if (addr_offset) {
		rec_add_offset(cstate, _jit, rt, addr_reg, addr_offset);
		addr_reg = rt;
	}

	jit_new_node_www(code, rt, addr_reg, imm);

	if (is_big_endian() && swap_code) {
		jit_new_node_ww(swap_code, rt, rt);

		if (c.i.op == OP_LH)
			jit_extr_s(rt, rt);
		else if (c.i.op == OP_LW && __WORDSIZE == 64)
			jit_extr_i(rt, rt);
	}

	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rt);
}

static void rec_load_ram(struct lightrec_cstate *cstate,
			 const struct block *block, u16 offset,
			 jit_code_t code, jit_code_t swap_code, bool is_unsigned)
{
	_jit_note(block->_jit, __FILE__, __LINE__);

	rec_load_memory(cstate, block, offset, code, swap_code, is_unsigned,
			cstate->state->offset_ram, rec_ram_mask(cstate->state));
}

static void rec_load_direct(struct lightrec_cstate *cstate,
			    const struct block *block, u16 offset,
			    jit_code_t code, jit_code_t swap_code,
			    bool is_unsigned);

/* Guarded direct load for the general IO_DIRECT pool and $sp/$gp accesses.
 * commit 749e0dfa removed the inline direct load/store entirely and routed every
 * IO_DIRECT access through the runtime wrapper, because an IO_DIRECT op whose
 * address resolves to the unbacked hardware-register window at runtime would fault
 * on the inline path. That fixed the fault but cost ~20% (the dominant load class
 * now does a JIT->C->JIT round-trip on every execution).
 *
 * Recover the fast path safely: at runtime, take the inline rec_load_direct path
 * only when the address lands in a region rec_load_direct addresses correctly and
 * that is host-backed - RAM (a mirror is RAM's own address where the host has no
 * mapping of it), scratchpad, or BIOS. Everything else
 * (hardware registers, parallel port and mirror, cache control, unmapped gaps)
 * branches to the wrapper cold path, which then moves its registers to where
 * the inline path leaves them, so the two can join. */
static void rec_load_direct_guarded_io(struct lightrec_cstate *cstate,
				       const struct block *block, u16 offset,
				       jit_code_t code, jit_code_t swap_code,
				       bool is_unsigned)
{
	struct regcache *reg_cache = cstate->reg_cache;
	const union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	struct regcache_snapshot entry_regs, join_regs;
	jit_node_t *to_ram, *to_scratch, *to_bios, *to_slow, *to_end;
	jit_node_t *to_patch = NULL, *end_patch = NULL;
	u32 patch_len = rec_patch_len(cstate->state);
	bool patch = patch_len && !op_flag_no_mask(block->opcode_list[offset].flags);
	u8 rs, tmp;

	_jit_note(block->_jit, __FILE__, __LINE__);

	rs  = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
	if (c.i.imm)
		jit_addi(tmp, rs, (s16)c.i.imm);
	else
		jit_movr(tmp, rs);
	lightrec_free_reg(reg_cache, rs);
	jit_andi(tmp, tmp, 0x1fffffff);

	/* rec_load_direct only computes correct host addresses for the regions
	 * it knows: RAM + mirrors [0, 0x800000), scratchpad
	 * [0x1f800000, 0x1f800400) and BIOS [0x1fc00000, 0x1fc80000). Every
	 * other address an IO_DIRECT op can resolve to (hardware registers,
	 * parallel port and its mirror, cache control, unmapped gaps) is either
	 * unbacked or uses a different offset, so it must go through the wrapper.
	 * Take the inline fast path only for the three backed ranges; branch to
	 * the wrapper cold path otherwise. */
	to_ram = jit_blti_u(tmp, RAM_WINDOW_SIZE);	/* < 0x800000: RAM+mirrors */
	/* scratchpad: 0x1f800000..0x1f800400 */
	jit_subi(tmp, tmp, 0x1f800000);
	to_scratch = jit_blti_u(tmp, 0x400);
	/* BIOS: 0x1fc00000..0x1fc80000 -> (addr-0x1f800000) in [0x400000,0x480000) */
	jit_subi(tmp, tmp, 0x400000);
	to_bios = jit_blti_u(tmp, 0x80000);
	/* patch memory: (addr - 0x1fc00000) back to (addr - its base) */
	if (patch) {
		jit_addi(tmp, tmp, 0x1fc00000 - PATCH_MEM_BASE);
		to_patch = jit_blti_u(tmp, patch_len);
	}
	lightrec_free_reg(reg_cache, tmp);

	to_slow = jit_jmpi();

	/* The inline load's register mapping is the join's; the wrapper path,
	 * which leaves the loaded value in memory and can take JIT_R1 and a
	 * temp for the call, is synchronized to it. */
	lightrec_regcache_enter_branch(reg_cache, &entry_regs);
	jit_patch(to_ram);
	jit_patch(to_scratch);
	jit_patch(to_bios);
	rec_load_direct(cstate, block, offset, code, swap_code, is_unsigned);
	lightrec_regcache_enter_branch(reg_cache, &join_regs);
	to_end = jit_jmpi();

	if (patch) {
		lightrec_regcache_leave_branch(reg_cache, &entry_regs);
		jit_patch(to_patch);
		rec_load_memory(cstate, block, offset, code, swap_code,
				is_unsigned, rec_patch_offset(cstate->state),
				0x1fffffff);
		lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);
		end_patch = jit_jmpi();
	}

	lightrec_regcache_leave_branch(reg_cache, &entry_regs);
	jit_patch(to_slow);
	rec_io(cstate, block, offset, false, true);
	lightrec_regcache_rejoin_branch(reg_cache, _jit, &join_regs);

	jit_patch(to_end);
	if (patch)
		jit_patch(end_patch);
}


static void rec_load_bios(struct lightrec_cstate *cstate,
			  const struct block *block, u16 offset,
			  jit_code_t code, jit_code_t swap_code, bool is_unsigned)
{
	_jit_note(block->_jit, __FILE__, __LINE__);

	rec_load_memory(cstate, block, offset, code, swap_code, is_unsigned,
			cstate->state->offset_bios, 0x1fffffff);
}

static void rec_load_scratch(struct lightrec_cstate *cstate,
			     const struct block *block, u16 offset,
			     jit_code_t code, jit_code_t swap_code, bool is_unsigned)
{
	_jit_note(block->_jit, __FILE__, __LINE__);

	rec_load_memory(cstate, block, offset, code, swap_code, is_unsigned,
			cstate->state->offset_scratch, 0x1fffffff);
}

static void rec_load_io(struct lightrec_cstate *cstate,
			const struct block *block, u16 offset,
			jit_code_t code, jit_code_t swap_code, bool is_unsigned)
{
	_jit_note(block->_jit, __FILE__, __LINE__);

	rec_load_memory(cstate, block, offset, code, swap_code, is_unsigned,
			cstate->state->offset_io, rec_io_mask(cstate->state));
}

static void rec_load_direct(struct lightrec_cstate *cstate,
			    const struct block *block, u16 offset,
			    jit_code_t code, jit_code_t swap_code,
			    bool is_unsigned)
{
	const struct lightrec_state *state = cstate->state;
	struct regcache *reg_cache = cstate->reg_cache;
	struct opcode *op = &block->opcode_list[offset];
	bool load_delay = op_flag_load_discard(op->flags) ||
		(op_flag_load_delay(op->flags) && !cstate->no_load_delay);
	jit_state_t *_jit = block->_jit;
	jit_node_t *to_not_ram, *to_not_bios, *to_end, *to_end2;
	u8 tmp, rs, rt, out_reg, addr_reg, flags = REG_EXT;
	bool different_offsets = state->offset_bios != state->offset_scratch;
	union code c = op->c;
	s32 addr_mask;
	u32 reg_imm;
	s8 offt_reg;
	s16 imm;

	if (load_delay || c.i.op == OP_LWC2)
		out_reg = REG_TEMP;
	else if (c.i.rt)
		out_reg = c.i.rt;
	else
		return;

	if (is_unsigned)
		flags |= REG_ZEXT;

	jit_note(__FILE__, __LINE__);
	rs = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, 0);
	rt = lightrec_alloc_reg_out(reg_cache, _jit, out_reg, flags);

	if ((state->offset_ram == state->offset_bios &&
	    state->offset_ram == state->offset_scratch &&
	    state->mirrors_mapped && c.i.op != OP_META_LWU)
	    || !c.i.imm) {
		addr_reg = rs;
		imm = (s16)c.i.imm;
	} else {
		jit_addi(rt, rs, (s16)c.i.imm);
		addr_reg = rt;
		imm = 0;

		if (c.i.rs != c.i.rt)
			lightrec_free_reg(reg_cache, rs);
	}

	if (op->i.op == OP_META_LWU)
		imm = LIGHTNING_UNALIGNED_32BIT;

	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);

	if (state->offset_ram == state->offset_bios &&
	    state->offset_ram == state->offset_scratch) {
		if (!state->mirrors_mapped)
			addr_mask = 0x1f800000 | (state->ram_size - 1);
		else
			addr_mask = 0x1fffffff;

		if (!state->mirrors_mapped) {
			reg_imm = lightrec_alloc_reg_temp_with_value(reg_cache, _jit,
								     addr_mask);
			jit_andi(tmp, addr_reg, BIT(28));
			jit_rshi_u(tmp, tmp, 28 - 22);
			jit_orr(tmp, tmp, reg_imm);
			jit_andr(rt, addr_reg, tmp);

			lightrec_free_reg(reg_cache, reg_imm);
		} else {
			rec_and_mask(cstate, _jit, rt, addr_reg, addr_mask);
		}

		if (state->offset_ram) {
			offt_reg = lightrec_get_reg_with_value(reg_cache,
							       state->offset_ram);
			if (offt_reg < 0) {
				jit_movi(tmp, state->offset_ram);
				lightrec_temp_set_value(reg_cache, tmp,
							state->offset_ram);
			} else {
				lightrec_free_reg(reg_cache, tmp);
				tmp = offt_reg;
			}
		}
	} else {
		to_not_ram = jit_bmsi(addr_reg, BIT(28));

		/* Convert to KUNSEG and avoid RAM mirrors */
		jit_andi(rt, addr_reg, state->ram_size - 1);

		if (state->offset_ram)
			jit_movi(tmp, state->offset_ram);

		to_end = jit_b();

		jit_patch(to_not_ram);

		if (different_offsets)
			to_not_bios = jit_bmci(addr_reg, BIT(22));

		/* Convert to KUNSEG */
		jit_andi(rt, addr_reg, 0x1fc00000 | (BIOS_SIZE - 1));

		jit_movi(tmp, state->offset_bios);

		if (different_offsets) {
			to_end2 = jit_b();

			jit_patch(to_not_bios);

			/* Convert to KUNSEG */
			jit_andi(rt, addr_reg, 0x1f800fff);

			if (state->offset_scratch)
				jit_movi(tmp, state->offset_scratch);

			jit_patch(to_end2);
		}

		jit_patch(to_end);
	}

	if (state->offset_ram || state->offset_bios || state->offset_scratch)
		jit_addr(rt, rt, tmp);

	jit_new_node_www(code, rt, rt, imm);

	if (is_big_endian() && swap_code) {
		jit_new_node_ww(swap_code, rt, rt);

		if (c.i.op == OP_LH)
			jit_extr_s(rt, rt);
		else if (c.i.op == OP_LW && __WORDSIZE == 64)
			jit_extr_i(rt, rt);
	}

	lightrec_free_reg(reg_cache, addr_reg);
	lightrec_free_reg(reg_cache, rt);
	lightrec_free_reg(reg_cache, tmp);
}

static void rec_load(struct lightrec_cstate *state, const struct block *block,
		     u16 offset, jit_code_t code, jit_code_t swap_code,
		     bool is_unsigned)
{
	const struct opcode *op = &block->opcode_list[offset];
	u32 flags = op->flags;

	if (rec_pgxp_plain(state, op)) {
		rec_pgxp_plain_access(state, block, offset, code, is_unsigned);
		return;
	}

	switch (LIGHTREC_FLAGS_GET_IO_MODE(flags)) {
	case LIGHTREC_IO_RAM:
		rec_load_ram(state, block, offset, code, swap_code, is_unsigned);
		break;
	case LIGHTREC_IO_BIOS:
	case LIGHTREC_IO_SCRATCH:
		/* The BIOS and scratchpad direct loads mask the address with
		 * 0x1fffffff and add a fixed offset with no runtime bounds
		 * check. On a sub-par map an address that const propagation
		 * tagged as BIOS/scratchpad but that strays at runtime (e.g.
		 * into the 0x1f801xxx hardware window) would be offset-loaded
		 * from unmapped space and fault. The tight RAM path
		 * (rec_load_ram) is safe because its mask keeps the address
		 * inside the RAM window, but these wider-masked paths are not:
		 * test the address at run time there. */
		if (state->state->mirrors_mapped) {
			if (LIGHTREC_FLAGS_GET_IO_MODE(flags) == LIGHTREC_IO_BIOS)
				rec_load_bios(state, block, offset, code, swap_code, is_unsigned);
			else
				rec_load_scratch(state, block, offset, code, swap_code, is_unsigned);
			break;
		}
		fallthrough;
	case LIGHTREC_IO_RAM_GUARDED:
	case LIGHTREC_IO_DIRECT:
		/* As the stores: the hardware-register window (0x1f801xxx) has
		 * no memory behind it on any host */
		if (rec_access_once(op) && (op->i.rt || op->i.op == OP_LWC2)) {
			rec_load_once(state, block, offset, code, is_unsigned);
			break;
		}
		rec_load_direct_guarded_io(state, block, offset, code, swap_code, is_unsigned);
		break;
	case LIGHTREC_IO_DIRECT_HW:
		rec_load_io(state, block, offset, code, swap_code, is_unsigned);
		break;
	default:
		rec_io(state, block, offset, false, true);
		return;
	}

	if (op->i.op == OP_LWC2) {
		rec_cp2_do_mtc2(state, block, offset, op->i.rt, REG_TEMP);
		lightrec_discard_reg_if_loaded(state->reg_cache, REG_TEMP);
	}
}

static void rec_LB(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_load(state, block, offset, jit_code_ldxi_c, 0, false);
}

static void rec_LBU(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_load(state, block, offset, jit_code_ldxi_uc, 0, true);
}

static void rec_LH(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	jit_code_t code = is_big_endian() ? jit_code_ldxi_us : jit_code_ldxi_s;

	_jit_name(block->_jit, __func__);
	rec_load(state, block, offset, code, jit_code_bswapr_us, false);
}

static void rec_LHU(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_load(state, block, offset, jit_code_ldxi_us, jit_code_bswapr_us, true);
}

static void rec_LWL(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_load_unaligned(state, block, offset);
}

static void rec_LWR(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_load_unaligned(state, block, offset);
}

static void rec_LW(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;
	jit_code_t code;

	if (is_big_endian() && __WORDSIZE == 64)
		code = jit_code_ldxi_ui;
	else
		code = jit_code_ldxi_i;

	_jit_name(block->_jit, c.i.op == OP_LWC2 ? "rec_LWC2" : "rec_LW");
	if (c.i.op == OP_LW && state->state->ops.sxy_select)
		rec_sxy_move(state, block, offset, c);
	/* cop2_load is told where a screen position comes from */
	if (c.i.op == OP_LWC2 && state->state->ops.cop2_load
	    && c.i.rt >= 12 && c.i.rt <= 15) {
		rec_cp2_sxy(state, block, offset);
		return;
	}
	rec_load(state, block, offset, code, jit_code_bswapr_ui, false);
}

static void rec_exit_early(struct lightrec_cstate *state,
			   const struct block *block, u16 offset,
			   u32 exit_code, u32 pc)
{
	rec_exit_early_at(state, block, offset, exit_code, pc, false);
}

/* redo: execution resumes at the opcode at offset, so its cycles are not
 * charged here. */
/* What goes on where a block is left early is the program's own code, where a
 * LUI folded into an opcode further on has been executed */
static void rec_pending_movi(struct lightrec_cstate *state, jit_state_t *_jit)
{
	struct regcache *reg_cache = state->reg_cache;
	u8 reg, rt;

	for (reg = 1; reg < 32; reg++) {
		if (!(state->movi_pending & BIT(reg)))
			continue;

		rt = lightrec_alloc_reg_out(reg_cache, _jit, reg, REG_EXT);
		jit_movi(rt, (s32)((u32)state->movi_temp[reg] << 16));
		lightrec_free_reg(reg_cache, rt);
	}
}

static void rec_exit_early_at(struct lightrec_cstate *state,
			      const struct block *block, u16 offset,
			      u32 exit_code, u32 pc, bool redo)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	u8 tmp;

	_jit_note(block->_jit, __FILE__, __LINE__);

	rec_pending_movi(state, _jit);

	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);

	jit_movi(tmp, exit_code);
	jit_stxi_i(lightrec_offset(exit_flags), LIGHTREC_REG_STATE, tmp);

	jit_ldxi_i(tmp, LIGHTREC_REG_STATE, lightrec_offset(target_cycle));
	jit_subr(tmp, tmp, LIGHTREC_REG_CYCLE);
	jit_movi(LIGHTREC_REG_CYCLE, redo ? lightrec_rec_cycles_of_opcode(state,
				block->opcode_list[offset].c) : 0);
	jit_stxi_i(lightrec_offset(target_cycle), LIGHTREC_REG_STATE, tmp);
	jit_stxi_i(lightrec_offset(current_cycle), LIGHTREC_REG_STATE, tmp);

	lightrec_free_reg(reg_cache, tmp);

	state->exits = true;
	lightrec_emit_end_of_block(state, block, offset, -1, pc, 31, 0, true);
	state->exits = false;
}

static void rec_special_SYSCALL(struct lightrec_cstate *state,
				const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);

	/* TODO: the return address should be "pc - 4" if we're a delay slot */
	rec_exit_early(state, block, offset, LIGHTREC_EXIT_SYSCALL,
		       get_ds_pc(block, offset, 0));
}

static void rec_special_BREAK(struct lightrec_cstate *state,
			      const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_exit_early(state, block, offset, LIGHTREC_EXIT_BREAK,
		       get_ds_pc(block, offset, 0));
}

static void rec_mfc(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;

	jit_note(__FILE__, __LINE__);

	if (c.i.op != OP_SWC2) {
		if (op_flag_load_discard(block->opcode_list[offset].flags) ||
		    (op_flag_load_delay(block->opcode_list[offset].flags) && !state->no_load_delay)) {
			lightrec_clean_reg_if_loaded(reg_cache, _jit, c.i.rt, false);
			lightrec_clean_reg_if_loaded(reg_cache, _jit, REG_TEMP, true);
			rec_set_load_target(state, block, offset);
		} else {
			lightrec_clean_reg_if_loaded(reg_cache, _jit, c.i.rt, true);
			if (c.i.op == OP_CP2 && c.r.rs == OP_CP2_BASIC_MFC2 &&
			    state->state->ops.pgxp_mfc2) {
				call_to_c_wrapper(state, block, c.opcode,
						  C_WRAPPER_PGXP_MFC2);
				return;
			}
		}
	}

	call_to_c_wrapper(state, block, c.opcode, C_WRAPPER_MFC);
}

static void rec_mtc(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;

	jit_note(__FILE__, __LINE__);
	if (c.i.op == OP_CP2 && c.r.rs == OP_CP2_BASIC_MTC2 &&
	    state->state->ops.pgxp_mtc2) {
		lightrec_clean_reg_if_loaded(reg_cache, _jit, c.i.rt, false);
		call_to_c_wrapper(state, block, c.opcode, C_WRAPPER_PGXP_MTC2);
		return;
	}

	lightrec_clean_reg_if_loaded(reg_cache, _jit, c.i.rs, false);
	lightrec_clean_reg_if_loaded(reg_cache, _jit, c.i.rt, false);
	lightrec_clean_reg_if_loaded(reg_cache, _jit, REG_TEMP, false);

	call_to_c_wrapper(state, block, c.opcode, C_WRAPPER_MTC);

	if (c.i.op == OP_CP0 &&
	    !op_flag_no_ds(block->opcode_list[offset].flags) &&
	    (c.r.rd == 12 || c.r.rd == 13))
		lightrec_emit_end_of_block(state, block, offset, -1,
					   get_ds_pc(block, offset, 1),
					   0, 0, true);
}

static void
rec_mfc0(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rt;

	jit_note(__FILE__, __LINE__);

	if (rec_mfc_is_delayed(state, &block->opcode_list[offset])) {
		rec_mfc(state, block, offset);
		return;
	}

	rt = lightrec_alloc_reg_out(reg_cache, _jit, c.i.rt, REG_EXT);

	jit_ldxi_i(rt, LIGHTREC_REG_STATE, lightrec_offset(regs.cp0[c.r.rd]));

	lightrec_free_reg(reg_cache, rt);
}

static bool block_uses_icache(const struct lightrec_cstate *state,
			      const struct block *block)
{
	const struct lightrec_mem_map *map = &state->state->maps[PSX_MAP_KERNEL_USER_RAM];
	u32 pc = kunseg(block->pc);

	if (pc < map->pc || pc >= map->pc + map->length)
		return false;

	return (block->pc >> 28) < 0xa;
}

static void
rec_mtc0(struct lightrec_cstate *state, const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	const union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rt, tmp = 0, tmp2, status;
	jit_node_t *to_end;

	jit_note(__FILE__, __LINE__);

	switch(c.r.rd) {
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

	if (!block_uses_icache(state, block) && c.r.rd == 12) {
		/* If we are not running code from the RAM through kuseg or
		 * kseg0, handle writes to the Status register in C; as the
		 * code may toggle bit 16 which isolates the cache. Code
		 * running from kuseg or kseg0 in RAM cannot do that. */
		rec_mtc(state, block, offset);
		return;
	}

	rt = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rt, 0);

	if (c.r.rd != 13)
		jit_stxi_i(lightrec_offset(regs.cp0[c.r.rd]), LIGHTREC_REG_STATE, rt);

	if (c.r.rd == 12 || c.r.rd == 13) {
		tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
		jit_ldxi_i(tmp, LIGHTREC_REG_STATE, lightrec_offset(regs.cp0[13]));

		tmp2 = lightrec_alloc_reg_temp(reg_cache, _jit);
	}

	if (c.r.rd == 12) {
		status = rt;
	} else if (c.r.rd == 13) {
		/* Cause = (Cause & ~0x0300) | (value & 0x0300) */
		jit_andi(tmp2, rt, 0x0300);
		jit_ori(tmp, tmp, 0x0300);
		jit_xori(tmp, tmp, 0x0300);
		jit_orr(tmp, tmp, tmp2);
		jit_ldxi_i(tmp2, LIGHTREC_REG_STATE, lightrec_offset(regs.cp0[12]));
		jit_stxi_i(lightrec_offset(regs.cp0[13]), LIGHTREC_REG_STATE, tmp);
		status = tmp2;
	}

	if (c.r.rd == 12 || c.r.rd == 13) {
		/* Exit dynarec in case there's a software interrupt.
		 * exit_flags = !!(status & tmp & 0x0300) & status; */
		jit_andr(tmp, tmp, status);
		jit_andi(tmp, tmp, 0x0300);
		jit_nei(tmp, tmp, 0);
		jit_andr(tmp, tmp, status);
	}

	if (c.r.rd == 12) {
		/* Exit dynarec in case we unmask a hardware interrupt.
		 * exit_flags = !(~status & 0x401) */

		jit_comr(tmp2, status);
		jit_andi(tmp2, tmp2, 0x401);
		jit_eqi(tmp2, tmp2, 0);
		jit_orr(tmp, tmp, tmp2);
	}

	lightrec_free_reg(reg_cache, rt);

	if (c.r.rd == 12 || c.r.rd == 13) {
		to_end = jit_beqi(tmp, 0);

		jit_ldxi_i(tmp2, LIGHTREC_REG_STATE, lightrec_offset(target_cycle));
		jit_subr(tmp2, tmp2, LIGHTREC_REG_CYCLE);
		jit_movi(LIGHTREC_REG_CYCLE, 0);
		jit_stxi_i(lightrec_offset(target_cycle), LIGHTREC_REG_STATE, tmp2);
		jit_stxi_i(lightrec_offset(current_cycle), LIGHTREC_REG_STATE, tmp2);


		jit_patch(to_end);
	}

	if (!op_flag_no_ds(block->opcode_list[offset].flags) &&
	    (c.r.rd == 12 || c.r.rd == 13)) {
		state->cycles += lightrec_rec_cycles_of_opcode(state, c);
		lightrec_emit_eob(state, block, offset + 1);
	}
}

static void rec_cp0_MFC0(struct lightrec_cstate *state,
			 const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_mfc0(state, block, offset);
}

static void rec_cp0_CFC0(struct lightrec_cstate *state,
			 const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_mfc0(state, block, offset);
}

static void rec_cp0_MTC0(struct lightrec_cstate *state,
			 const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_mtc0(state, block, offset);
}

static void rec_cp0_CTC0(struct lightrec_cstate *state,
			 const struct block *block, u16 offset)
{
	_jit_name(block->_jit, __func__);
	rec_mtc0(state, block, offset);
}

static unsigned int cp2d_i_offset(u8 reg)
{
	return lightrec_offset(regs.cp2d[reg]);
}

static unsigned int cp2d_s_offset(u8 reg)
{
	return cp2d_i_offset(reg) + is_big_endian() * 2;
}

static unsigned int cp2c_i_offset(u8 reg)
{
	return lightrec_offset(regs.cp2c[reg]);
}

static unsigned int cp2c_s_offset(u8 reg)
{
	return cp2c_i_offset(reg) + is_big_endian() * 2;
}

static void rec_cp2_do_mfc2(struct lightrec_cstate *state,
			    const struct block *block, u16 offset,
			    u8 reg, u8 out_reg)
{
	_jit_name(block->_jit, __func__);

	if (rec_cop2_notified(state, reg) ||
	    rec_mfc_is_delayed(state, &block->opcode_list[offset])) {
		/* We must call cop2_notify, handle that in C. */
		rec_mfc(state, block, offset);
		return;
	}

	rec_cp2_word_mfc2(state, block, reg, out_reg);
}

static void rec_cp2_word_mfc2(struct lightrec_cstate *state,
			      const struct block *block, u8 reg, u8 out_reg)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	const u32 zext_regs = 0x300f0080;
	u8 rt, tmp, tmp2, tmp3, out, flags;
	unsigned int i;

	flags = (zext_regs & BIT(reg)) ? REG_ZEXT : REG_EXT;
	rt = lightrec_alloc_reg_out(reg_cache, _jit, out_reg, flags);

	if (reg == 15)
		reg = 14;

	switch (reg) {
	case 1:
	case 3:
	case 5:
	case 8:
	case 9:
	case 10:
	case 11:
		jit_ldxi_s(rt, LIGHTREC_REG_STATE, cp2d_s_offset(reg));
		break;
	case 7:
	case 16:
	case 17:
	case 18:
	case 19:
		jit_ldxi_us(rt, LIGHTREC_REG_STATE, cp2d_s_offset(reg));
		break;
	case 28:
	case 29:
		tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
		tmp2 = lightrec_alloc_reg_temp(reg_cache, _jit);
		tmp3 = lightrec_alloc_reg_temp(reg_cache, _jit);

		for (i = 0; i < 3; i++) {
			out = i == 0 ? rt : tmp;

			jit_ldxi_s(tmp, LIGHTREC_REG_STATE, cp2d_s_offset(9 + i));
			jit_movi(tmp2, 0x1f);
			jit_rshi(out, tmp, 7);

			jit_ltr(tmp3, tmp2, out);
			jit_movnr(out, tmp2, tmp3);

			jit_gei(tmp2, out, 0);
			jit_movzr(out, tmp2, tmp2);

			if (i > 0) {
				jit_lshi(tmp, tmp, 5 * i);
				jit_orr(rt, rt, tmp);
			}
		}


		lightrec_free_reg(reg_cache, tmp);
		lightrec_free_reg(reg_cache, tmp2);
		lightrec_free_reg(reg_cache, tmp3);
		break;
	default:
		jit_ldxi_i(rt, LIGHTREC_REG_STATE, cp2d_i_offset(reg));
		break;
	}

	lightrec_free_reg(reg_cache, rt);
}

static void rec_cp2_basic_MFC2(struct lightrec_cstate *state,
			       const struct block *block, u16 offset)
{
	const union code c = block->opcode_list[offset].c;

	if (rec_pgxp_gte_move(state, block, offset))
		return;

	if (c.r.rd == 14 && state->state->ops.sxy_select)
		rec_sxy_move(state, block, offset, c);
	rec_cp2_do_mfc2(state, block, offset, c.r.rd, c.r.rt);
}

static void rec_cp2_basic_CFC2(struct lightrec_cstate *state,
			       const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	const union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rt;

	_jit_name(block->_jit, __func__);

	if (rec_cop2_notified(state, 0) ||
	    rec_mfc_is_delayed(state, &block->opcode_list[offset])) {
		/* We must call cop2_notify, handle that in C. */
		rec_mfc(state, block, offset);
		return;
	}

	switch (c.r.rd) {
	case 4:
	case 12:
	case 20:
	case 26:
	case 27:
	case 29:
	case 30:
		rt = lightrec_alloc_reg_out(reg_cache, _jit, c.r.rt, REG_EXT);
		jit_ldxi_s(rt, LIGHTREC_REG_STATE, cp2c_s_offset(c.r.rd));
		break;
	default:
		rt = lightrec_alloc_reg_out(reg_cache, _jit, c.r.rt, REG_ZEXT);
		jit_ldxi_ui(rt, LIGHTREC_REG_STATE, cp2c_i_offset(c.r.rd));
		break;
	}

	lightrec_free_reg(reg_cache, rt);
}

static void rec_cp2_do_mtc2(struct lightrec_cstate *state,
			    const struct block *block, u16 offset,
			    u8 reg, u8 in_reg)
{
	_jit_name(block->_jit, __func__);

	if (rec_cop2_notified(state, reg)) {
		/* We must call cop2_notify, handle that in C. */
		rec_mtc(state, block, offset);
		return;
	}

	rec_cp2_word_mtc2(state, block, reg, in_reg);
}

static void rec_cp2_word_mtc2(struct lightrec_cstate *state,
			      const struct block *block, u8 reg, u8 in_reg)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	u8 rt, tmp, tmp2, flags = 0;

	if (reg == 31)
		return;

	if (reg == 30)
		flags |= REG_EXT;

	rt = lightrec_alloc_reg_in(reg_cache, _jit, in_reg, flags);

	switch (reg) {
	case 15:
		tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
		jit_ldxi_i(tmp, LIGHTREC_REG_STATE, cp2d_i_offset(13));

		tmp2 = lightrec_alloc_reg_temp(reg_cache, _jit);
		jit_ldxi_i(tmp2, LIGHTREC_REG_STATE, cp2d_i_offset(14));

		jit_stxi_i(cp2d_i_offset(12), LIGHTREC_REG_STATE, tmp);
		jit_stxi_i(cp2d_i_offset(13), LIGHTREC_REG_STATE, tmp2);
		jit_stxi_i(cp2d_i_offset(14), LIGHTREC_REG_STATE, rt);

		lightrec_free_reg(reg_cache, tmp);
		lightrec_free_reg(reg_cache, tmp2);
		break;
	case 28:
		tmp = lightrec_alloc_reg_temp(reg_cache, _jit);

		jit_lshi(tmp, rt, 7);
		jit_andi(tmp, tmp, 0xf80);
		jit_stxi_s(cp2d_s_offset(9), LIGHTREC_REG_STATE, tmp);

		jit_lshi(tmp, rt, 2);
		jit_andi(tmp, tmp, 0xf80);
		jit_stxi_s(cp2d_s_offset(10), LIGHTREC_REG_STATE, tmp);

		jit_rshi(tmp, rt, 3);
		jit_andi(tmp, tmp, 0xf80);
		jit_stxi_s(cp2d_s_offset(11), LIGHTREC_REG_STATE, tmp);

		lightrec_free_reg(reg_cache, tmp);
		break;
	case 30:
		tmp = lightrec_alloc_reg_temp(reg_cache, _jit);

		/* if (rt < 0) rt = ~rt; */
		jit_rshi(tmp, rt, 31);
		jit_xorr(tmp, rt, tmp);

		/* Count leading zeros */
		jit_clzr(tmp, tmp);
		if (__WORDSIZE != 32)
			jit_subi(tmp, tmp, __WORDSIZE - 32);

		jit_stxi_i(cp2d_i_offset(31), LIGHTREC_REG_STATE, tmp);

		lightrec_free_reg(reg_cache, tmp);
		fallthrough;
	default:
		jit_stxi_i(cp2d_i_offset(reg), LIGHTREC_REG_STATE, rt);
		break;
	}

	lightrec_free_reg(reg_cache, rt);
}

static void rec_cp2_basic_MTC2(struct lightrec_cstate *state,
			       const struct block *block, u16 offset)
{
	const union code c = block->opcode_list[offset].c;

	if (rec_pgxp_gte_move(state, block, offset))
		return;

	rec_cp2_do_mtc2(state, block, offset, c.r.rd, c.r.rt);
}

static void rec_cp2_basic_CTC2(struct lightrec_cstate *state,
			       const struct block *block, u16 offset)
{
	const union code c = block->opcode_list[offset].c;

	_jit_name(block->_jit, __func__);

	if (rec_pgxp_gte_move(state, block, offset))
		return;

	if (rec_cop2_notified(state, 0)) {
		/* We must call cop2_notify, handle that in C. */
		rec_mtc(state, block, offset);
		return;
	}

	rec_cp2_word_ctc2(state, block, c.r.rd, c.r.rt);
}

static void rec_cp2_word_ctc2(struct lightrec_cstate *state,
			      const struct block *block, u8 reg, u8 in_reg)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	u8 rt, tmp, tmp2;

	rt = lightrec_alloc_reg_in(reg_cache, _jit, in_reg, 0);

	switch (reg) {
	case 4:
	case 12:
	case 20:
	case 26:
	case 27:
	case 29:
	case 30:
		jit_stxi_s(cp2c_s_offset(reg), LIGHTREC_REG_STATE, rt);
		break;
	case 31:
		tmp = lightrec_alloc_reg_temp(reg_cache, _jit);
		tmp2 = lightrec_alloc_reg_temp(reg_cache, _jit);

		jit_andi(tmp, rt, 0x7f87e000);
		jit_nei(tmp, tmp, 0);
		jit_lshi(tmp, tmp, 31);

		jit_andi(tmp2, rt, 0x7ffff000);
		jit_orr(tmp, tmp2, tmp);

		jit_stxi_i(cp2c_i_offset(31), LIGHTREC_REG_STATE, tmp);

		lightrec_free_reg(reg_cache, tmp);
		lightrec_free_reg(reg_cache, tmp2);
		break;

	default:
		jit_stxi_i(cp2c_i_offset(reg), LIGHTREC_REG_STATE, rt);
	}

	lightrec_free_reg(reg_cache, rt);
}

static void rec_cp0_RFE(struct lightrec_cstate *state,
			const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	u8 status, tmp;

	jit_name(__func__);
	jit_note(__FILE__, __LINE__);

	status = lightrec_alloc_reg_temp(reg_cache, _jit);
	jit_ldxi_i(status, LIGHTREC_REG_STATE, lightrec_offset(regs.cp0[12]));

	tmp = lightrec_alloc_reg_temp(reg_cache, _jit);

	/* status = ((status >> 2) & 0xf) | status & ~0xf; */
	jit_rshi(tmp, status, 2);
	jit_andi(tmp, tmp, 0xf);
	jit_andi(status, status, ~0xful);
	jit_orr(status, status, tmp);

	jit_ldxi_i(tmp, LIGHTREC_REG_STATE, lightrec_offset(regs.cp0[13]));
	jit_stxi_i(lightrec_offset(regs.cp0[12]), LIGHTREC_REG_STATE, status);

	/* Exit dynarec in case there's a software interrupt.
	 * exit_flags = !!(status & cause & 0x0300) & status; */
	jit_andr(tmp, tmp, status);
	jit_andi(tmp, tmp, 0x0300);
	jit_nei(tmp, tmp, 0);
	jit_andr(tmp, tmp, status);
	jit_stxi_i(lightrec_offset(exit_flags), LIGHTREC_REG_STATE, tmp);

	lightrec_free_reg(reg_cache, status);
	lightrec_free_reg(reg_cache, tmp);
}

static void rec_CP(struct lightrec_cstate *state,
		   const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;

	jit_name(__func__);
	jit_note(__FILE__, __LINE__);

	call_to_c_wrapper(state, block, c.opcode, C_WRAPPER_CP);
}

static void rec_meta_MOV(struct lightrec_cstate *state,
			 const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	const struct opcode *op = &block->opcode_list[offset];
	union code c = op->c;
	jit_state_t *_jit = block->_jit;
	bool unload_rd;
	bool unload_rs, discard_rs;
	u8 rs, rd;

	_jit_name(block->_jit, __func__);
	jit_note(__FILE__, __LINE__);

	/* A shift by a known zero can move a register to itself. Unloading the
	 * destination first would lose the value. */
	if (c.m.rs == c.m.rd)
		goto track_identity;

	unload_rs = OPT_EARLY_UNLOAD
		&& LIGHTREC_FLAGS_GET_RS(op->flags) == LIGHTREC_REG_UNLOAD;
	discard_rs = OPT_EARLY_UNLOAD
		&& LIGHTREC_FLAGS_GET_RS(op->flags) == LIGHTREC_REG_DISCARD;

	if ((unload_rs || discard_rs) && c.m.rs) {
		/* If the source register is going to be unloaded or discarded,
		 * then we can simply mark its host register as now pointing to
		 * the destination register. */
		pr_debug("Remap %s to %s at offset 0x%x\n",
			 lightrec_reg_name(c.m.rs), lightrec_reg_name(c.m.rd),
			 offset << 2);
		rs = lightrec_alloc_reg_in(reg_cache, _jit, c.m.rs, 0);
		lightrec_remap_reg(reg_cache, _jit, rs, c.m.rd, discard_rs);
		lightrec_free_reg(reg_cache, rs);
		goto track_identity;
	}

	unload_rd = OPT_EARLY_UNLOAD
		&& LIGHTREC_FLAGS_GET_RD(op->flags) == LIGHTREC_REG_UNLOAD;

	if (unload_rd) {
		/* If the destination register will be unloaded right after the
		 * MOV meta-opcode, we don't actually need to write any host
		 * register - we can just store the source register directly to
		 * the register cache, at the offset corresponding to the
		 * destination register. */
		lightrec_discard_reg_if_loaded(reg_cache, c.m.rd);

		rs = lightrec_alloc_reg_in(reg_cache, _jit, c.m.rs, 0);

		jit_stxi_i(lightrec_offset(regs.gpr) + (c.m.rd << 2), LIGHTREC_REG_STATE, rs);

		lightrec_free_reg(reg_cache, rs);
	} else {
		if (c.m.rs)
			rs = lightrec_alloc_reg_in(reg_cache, _jit, c.m.rs, 0);

		rd = lightrec_alloc_reg_out(reg_cache, _jit, c.m.rd, REG_EXT);

		if (c.m.rs == 0) {
			jit_movi(rd, 0);
		} else {
			jit_extr_i(rd, rs);
			lightrec_free_reg(reg_cache, rs);
		}

		lightrec_free_reg(reg_cache, rd);
	}

track_identity:
	if (state->state->ops.pgxp_addu_identity &&
	    op_flag_pgxp_addu_identity(op->flags))
		rec_pgxp_addu_identity(state, block, offset);
}

static void rec_meta_EXTC_EXTS(struct lightrec_cstate *state,
			       const struct block *block,
			       u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rs, rd;

	_jit_name(block->_jit, __func__);
	jit_note(__FILE__, __LINE__);

	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			c.m.rs, c.m.rd, 0, REG_EXT, &rs, &rd);

	if (c.m.op == OP_META_EXTC)
		jit_extr_c(rd, rs);
	else
		jit_extr_s(rd, rs);

	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rd);
}

static void rec_meta_MULT2(struct lightrec_cstate *state,
			   const struct block *block,
			   u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 reg_lo = get_mult_div_lo(c);
	u8 reg_hi = get_mult_div_hi(c);
	u32 flags = block->opcode_list[offset].flags;
	bool is_signed = c.i.op == OP_META_MULT2;
	u8 rs, lo, hi, rflags = 0, hiflags = 0;
	unsigned int i;

	if (!op_flag_no_hi(flags) && c.r.op < 32) {
		rflags = is_signed ? REG_EXT : REG_ZEXT;
		hiflags = is_signed ? REG_EXT : (REG_EXT | REG_ZEXT);
	}

	_jit_name(block->_jit, __func__);
	jit_note(__FILE__, __LINE__);

	rs = lightrec_alloc_reg_in(reg_cache, _jit, c.i.rs, rflags);

	/*
	 * We must handle the case where one of the output registers is our rs
	 * input register. Thanksfully, computing LO/HI can be done in any
	 * order. Here, we make sure that the computation that overwrites the
	 * input register is always performed last.
	 */
	for (i = 0; i < 2; i++) {
		if ((!i ^ (reg_lo == c.i.rs)) && !op_flag_no_lo(flags)) {
			lo = lightrec_alloc_reg_out(reg_cache, _jit, reg_lo, 0);

			if (c.r.op < 32)
				jit_lshi(lo, rs, c.r.op);
			else
				jit_movi(lo, 0);

			lightrec_free_reg(reg_cache, lo);
			continue;
		}

		if ((!!i ^ (reg_lo == c.i.rs)) && !op_flag_no_hi(flags)) {
			hi = lightrec_alloc_reg_out(reg_cache, _jit,
						    reg_hi, hiflags);

			if (c.r.op >= 32) {
				jit_lshi(hi, rs, c.r.op - 32);
			} else if (is_signed) {
				if (c.r.op)
					jit_rshi(hi, rs, 32 - c.r.op);
				else
					jit_rshi(hi, rs, 31);
			} else {
				if (c.r.op)
					jit_rshi_u(hi, rs, 32 - c.r.op);
				else
					jit_movi(hi, 0);
			}

			lightrec_free_reg(reg_cache, hi);
		}
	}

	lightrec_free_reg(reg_cache, rs);

	_jit_name(block->_jit, __func__);
	jit_note(__FILE__, __LINE__);
}

static void rec_meta_COM(struct lightrec_cstate *state,
			 const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;
	u8 rd, rs, flags;

	jit_note(__FILE__, __LINE__);

	rec_alloc_rs_rd(reg_cache, _jit, &block->opcode_list[offset],
			c.m.rs, c.m.rd, 0, 0, &rs, &rd);

	flags = lightrec_get_reg_in_flags(reg_cache, rs);

	lightrec_set_reg_out_flags(reg_cache, rd,
				   flags & REG_EXT);

	jit_comr(rd, rs);

	lightrec_free_reg(reg_cache, rs);
	lightrec_free_reg(reg_cache, rd);
}

static void rec_meta_LWU(struct lightrec_cstate *state,
			 const struct block *block,
			 u16 offset)
{
	jit_code_t code;

	if (is_big_endian() && __WORDSIZE == 64)
		code = jit_code_unldr_u;
	else
		code = jit_code_unldr;

	_jit_name(block->_jit, __func__);
	rec_load(state, block, offset, code, jit_code_bswapr_ui, false);
}

static void unknown_opcode(struct lightrec_cstate *state,
			   const struct block *block, u16 offset)
{
	rec_exit_early(state, block, offset, LIGHTREC_EXIT_UNKNOWN_OP,
		       block->pc + (offset << 2));
}

static const lightrec_rec_func_t rec_standard[64] = {
	SET_DEFAULT_ELM(rec_standard, unknown_opcode),
	[OP_SPECIAL]		= rec_SPECIAL,
	[OP_REGIMM]		= rec_REGIMM,
	[OP_J]			= rec_J,
	[OP_JAL]		= rec_JAL,
	[OP_BEQ]		= rec_BEQ,
	[OP_BNE]		= rec_BNE,
	[OP_BLEZ]		= rec_BLEZ,
	[OP_BGTZ]		= rec_BGTZ,
	[OP_ADDI]		= rec_ADDI,
	[OP_ADDIU]		= rec_ADDIU,
	[OP_SLTI]		= rec_SLTI,
	[OP_SLTIU]		= rec_SLTIU,
	[OP_ANDI]		= rec_ANDI,
	[OP_ORI]		= rec_ORI,
	[OP_XORI]		= rec_XORI,
	[OP_LUI]		= rec_LUI,
	[OP_CP0]		= rec_CP0,
	[OP_CP2]		= rec_CP2,
	[OP_LB]			= rec_LB,
	[OP_LH]			= rec_LH,
	[OP_LWL]		= rec_LWL,
	[OP_LW]			= rec_LW,
	[OP_LBU]		= rec_LBU,
	[OP_LHU]		= rec_LHU,
	[OP_LWR]		= rec_LWR,
	[OP_SB]			= rec_SB,
	[OP_SH]			= rec_SH,
	[OP_SWL]		= rec_SWL,
	[OP_SW]			= rec_SW,
	[OP_SWR]		= rec_SWR,
	[OP_LWC2]		= rec_LW,
	[OP_SWC2]		= rec_SW,

	[OP_META]		= rec_META,
	[OP_META_MULT2]		= rec_meta_MULT2,
	[OP_META_MULTU2]	= rec_meta_MULT2,
	[OP_META_LWU]		= rec_meta_LWU,
};

static const lightrec_rec_func_t rec_special[64] = {
	SET_DEFAULT_ELM(rec_special, unknown_opcode),
	[OP_SPECIAL_SLL]	= rec_special_SLL,
	[OP_SPECIAL_SRL]	= rec_special_SRL,
	[OP_SPECIAL_SRA]	= rec_special_SRA,
	[OP_SPECIAL_SLLV]	= rec_special_SLLV,
	[OP_SPECIAL_SRLV]	= rec_special_SRLV,
	[OP_SPECIAL_SRAV]	= rec_special_SRAV,
	[OP_SPECIAL_JR]		= rec_special_JR,
	[OP_SPECIAL_JALR]	= rec_special_JALR,
	[OP_SPECIAL_SYSCALL]	= rec_special_SYSCALL,
	[OP_SPECIAL_BREAK]	= rec_special_BREAK,
	[OP_SPECIAL_MFHI]	= rec_special_MFHI,
	[OP_SPECIAL_MTHI]	= rec_special_MTHI,
	[OP_SPECIAL_MFLO]	= rec_special_MFLO,
	[OP_SPECIAL_MTLO]	= rec_special_MTLO,
	[OP_SPECIAL_MULT]	= rec_special_MULT,
	[OP_SPECIAL_MULTU]	= rec_special_MULTU,
	[OP_SPECIAL_DIV]	= rec_special_DIV,
	[OP_SPECIAL_DIVU]	= rec_special_DIVU,
	[OP_SPECIAL_ADD]	= rec_special_ADD,
	[OP_SPECIAL_ADDU]	= rec_special_ADDU,
	[OP_SPECIAL_SUB]	= rec_special_SUB,
	[OP_SPECIAL_SUBU]	= rec_special_SUBU,
	[OP_SPECIAL_AND]	= rec_special_AND,
	[OP_SPECIAL_OR]		= rec_special_OR,
	[OP_SPECIAL_XOR]	= rec_special_XOR,
	[OP_SPECIAL_NOR]	= rec_special_NOR,
	[OP_SPECIAL_SLT]	= rec_special_SLT,
	[OP_SPECIAL_SLTU]	= rec_special_SLTU,
};

static const lightrec_rec_func_t rec_regimm[64] = {
	SET_DEFAULT_ELM(rec_regimm, unknown_opcode),
	[OP_REGIMM_BLTZ]	= rec_regimm_BLTZ,
	[OP_REGIMM_BGEZ]	= rec_regimm_BGEZ,
	[OP_REGIMM_BLTZAL]	= rec_regimm_BLTZAL,
	[OP_REGIMM_BGEZAL]	= rec_regimm_BGEZAL,
};

static const lightrec_rec_func_t rec_cp0[64] = {
	SET_DEFAULT_ELM(rec_cp0, rec_CP),
	[OP_CP0_MFC0]		= rec_cp0_MFC0,
	[OP_CP0_CFC0]		= rec_cp0_CFC0,
	[OP_CP0_MTC0]		= rec_cp0_MTC0,
	[OP_CP0_CTC0]		= rec_cp0_CTC0,
	[OP_CP0_RFE]		= rec_cp0_RFE,
};

static const lightrec_rec_func_t rec_cp2_basic[64] = {
	SET_DEFAULT_ELM(rec_cp2_basic, rec_CP),
	[OP_CP2_BASIC_MFC2]	= rec_cp2_basic_MFC2,
	[OP_CP2_BASIC_CFC2]	= rec_cp2_basic_CFC2,
	[OP_CP2_BASIC_MTC2]	= rec_cp2_basic_MTC2,
	[OP_CP2_BASIC_CTC2]	= rec_cp2_basic_CTC2,
};

static const lightrec_rec_func_t rec_meta[64] = {
	SET_DEFAULT_ELM(rec_meta, unknown_opcode),
	[OP_META_MOV]		= rec_meta_MOV,
	[OP_META_EXTC]		= rec_meta_EXTC_EXTS,
	[OP_META_EXTS]		= rec_meta_EXTC_EXTS,
	[OP_META_COM]		= rec_meta_COM,
};

static void rec_SPECIAL(struct lightrec_cstate *state,
			const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;
	lightrec_rec_func_t f = rec_special[c.r.op];

	if (!HAS_DEFAULT_ELM && unlikely(!f))
		unknown_opcode(state, block, offset);
	else
		(*f)(state, block, offset);
}

static void rec_REGIMM(struct lightrec_cstate *state,
		       const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;
	lightrec_rec_func_t f = rec_regimm[c.r.rt];

	if (!HAS_DEFAULT_ELM && unlikely(!f))
		unknown_opcode(state, block, offset);
	else
		(*f)(state, block, offset);
}

static void rec_CP0(struct lightrec_cstate *state,
		    const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;
	lightrec_rec_func_t f = rec_cp0[c.r.rs];

	if (!HAS_DEFAULT_ELM && unlikely(!f))
		rec_CP(state, block, offset);
	else
		(*f)(state, block, offset);
}

static void rec_CP2(struct lightrec_cstate *state,
		    const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;
	jit_state_t *_jit = block->_jit;

	if (c.r.op == OP_CP2_BASIC) {
		lightrec_rec_func_t f = rec_cp2_basic[c.r.rs];

		if (HAS_DEFAULT_ELM || likely(f)) {
			(*f)(state, block, offset);
			return;
		}
	}

	/* GTE compute opcode: emit a direct call to the specialised COP2
	 * wrapper.  Functionally identical to the generic rec_CP() path
	 * (same cop2_op, same latency accounting) but skips lightrec_cp()'s
	 * OP_CP0 dispatch test, which is constant-false for these opcodes. */
	jit_name(__func__);
	jit_note(__FILE__, __LINE__);
	call_to_c_wrapper(state, block, c.opcode, C_WRAPPER_CP2_GTE);
}

static void rec_META(struct lightrec_cstate *state,
		     const struct block *block, u16 offset)
{
	union code c = block->opcode_list[offset].c;
	lightrec_rec_func_t f = rec_meta[c.m.op];

	if (!HAS_DEFAULT_ELM && unlikely(!f))
		unknown_opcode(state, block, offset);
	else
		(*f)(state, block, offset);
}

static enum c_wrappers pgxp_cpu_wrapper(union code c)
{
	switch (c.i.op) {
	case OP_ADDI:
	case OP_ADDIU:
		return C_WRAPPER_PGXP_ADDI;
	case OP_ANDI:
		return C_WRAPPER_PGXP_ANDI;
	case OP_LUI:
		return C_WRAPPER_PGXP_LUI;
	case OP_META:
		if (c.m.op == OP_META_MOV)
			return C_WRAPPER_PGXP_MOV;
		break;
	case OP_SPECIAL:
		switch (c.r.op) {
		case OP_SPECIAL_ADD:
		case OP_SPECIAL_ADDU:
			return C_WRAPPER_PGXP_ADD;
		case OP_SPECIAL_SUB:
		case OP_SPECIAL_SUBU:
			return C_WRAPPER_PGXP_SUB;
		case OP_SPECIAL_OR:
			return C_WRAPPER_PGXP_OR;
		case OP_SPECIAL_AND:
			return C_WRAPPER_PGXP_AND;
		case OP_SPECIAL_SLT:
			return C_WRAPPER_PGXP_SLT;
		case OP_SPECIAL_SLTU:
			return C_WRAPPER_PGXP_SLTU;
		case OP_SPECIAL_SLL:
			return C_WRAPPER_PGXP_SLL;
		case OP_SPECIAL_SRL:
			return C_WRAPPER_PGXP_SRL;
		case OP_SPECIAL_SRA:
			return C_WRAPPER_PGXP_SRA;
		}
		break;
	}
	return C_WRAPPER_PGXP_CPU;
}

/* Emit the PGXP CPU-tracking call for a non-memory op.  This runs *before*
 * the native op: the tracker reads the source registers from the GPR file
 * and computes the result itself (lightrec_pgxp_cpu_track), so the sources
 * must be synced back but the destination is left alone. */
static void rec_pgxp_cpu_track(struct lightrec_cstate *state,
			       const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	jit_state_t *_jit = block->_jit;
	union code c = block->opcode_list[offset].c;
	enum c_wrappers wrapper = C_WRAPPER_PGXP_CPU;

	jit_note(__FILE__, __LINE__);

	/* Sync actual operands. Destination fields and unrelated HI/LO values
	 * are not inputs to this instruction's precision calculation. */
	if (opcode_reads_register(c, c.r.rs))
		lightrec_clean_reg_if_loaded(reg_cache, _jit, c.r.rs, false);
	if (opcode_reads_register(c, c.r.rt))
		lightrec_clean_reg_if_loaded(reg_cache, _jit, c.r.rt, false);
	if (opcode_reads_register(c, REG_HI))
		lightrec_clean_reg_if_loaded(reg_cache, _jit, REG_HI, false);
	if (opcode_reads_register(c, REG_LO))
		lightrec_clean_reg_if_loaded(reg_cache, _jit, REG_LO, false);

	/* The compiled opcode already identifies the PGXP handler. */
	if (state->state->ops.pgxp_alu) {
		wrapper = pgxp_cpu_wrapper(c);
		if (wrapper == C_WRAPPER_PGXP_MOV) {
			/* Give the existing ADD handler the same ADDU encoding
			 * the generic tracker would reconstruct for this move. */
			union code move = { .opcode = 0 };
			move.r.op = OP_SPECIAL_ADDU;
			move.r.rs = c.m.rs;
			move.r.rd = c.m.rd;
			c = move;
		}
	}
	call_to_c_wrapper(state, block, c.opcode, wrapper);
}

static bool is_local_branch_target(const struct block *block, u16 offset)
{
	const struct opcode *list = block->opcode_list;
	unsigned int i;
	s32 target;

	for (i = 0; i < block->nb_ops; i++) {
		if (!has_delay_slot(list[i].c) ||
		    !op_flag_local_branch(list[i].flags))
			continue;

		if (list[i].c.i.op == OP_J)
			target = get_j_target_offset(block, list[i].c);
		else
			target = i + 1 - op_flag_no_ds(list[i].flags)
				+ (s16)list[i].i.imm;

		if (target == offset)
			return true;
	}

	return false;
}

void lightrec_rec_opcode(struct lightrec_cstate *state,
			 const struct block *block, u16 offset)
{
	struct regcache *reg_cache = state->reg_cache;
	struct lightrec_branch_target *target;
	const struct opcode *op = &block->opcode_list[offset];
	jit_state_t *_jit = block->_jit;
	lightrec_rec_func_t f;
	u16 unload_offset;

	if (op_flag_sync(op->flags)) {
		if (state->cycles)
			jit_subi(LIGHTREC_REG_CYCLE, LIGHTREC_REG_CYCLE, state->cycles);
		state->cycles = 0;

		lightrec_storeback_regs(reg_cache, _jit);
		lightrec_regcache_reset(reg_cache);

		/* The table has room for the targets of all the local branches
		 * (see lightrec_local_branches()), and for as many places that
		 * are only resumed at: these can do without. */
		if (state->nb_targets < LIGHTREC_MAX_TARGETS / 2 ||
		    is_local_branch_target(block, offset)) {
			pr_debug("Adding branch target at offset 0x%x\n",
				 offset << 2);
			target = &state->targets[state->nb_targets++];
			target->offset = offset;
			target->label = jit_indirect();
		}
	}

	if (likely(op->opcode)) {
		f = rec_standard[op->i.op];

		/* PGXP CPU-mode tracking: when the host has installed a
		 * pgxp_cpu hook, report each tracked non-memory op before
		 * it executes so recompiled code maintains the same
		 * per-register precision metadata the interpreter would.
		 * Loads and stores are reported by the memory-map ops. */
		if (state->state->ops.pgxp_cpu &&
		    lightrec_pgxp_cpu_tracked(op->c)
#if LIGHTREC_HAS_LIVE_PGXP_ALU
		    && pgxp_live_offset(state->state, op) < 0
#endif
		    )
			rec_pgxp_cpu_track(state, block, offset);

		if (!HAS_DEFAULT_ELM && unlikely(!f))
			unknown_opcode(state, block, offset);
		else
			(*f)(state, block, offset);

		if (opcode_has_load_delay(op->c) &&
		    op_flag_load_early(op->flags)) {
			/* The next opcode is run with the load pending */
			rec_pending_movi(state, _jit);
			lightrec_emit_end_of_block(state, block, offset, -1,
						   get_ds_pc(block, offset, 1),
						   31, 0, true);
			state->no_load_delay = false;
			return;
		}
	}

	if (OPT_EARLY_UNLOAD) {
		unload_offset = offset +
			(has_delay_slot(op->c) && !op_flag_no_ds(op->flags));

		lightrec_do_early_unload(state, block, unload_offset);
	}

	state->no_load_delay = false;
}
