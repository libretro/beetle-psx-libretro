// SPDX-License-Identifier: LGPL-2.1-or-later
/*
 * Copyright (C) 2019-2021 Paul Cercueil <paul@crapouillou.net>
 */

#include "disassembler.h"
#include "interpreter.h"
#include "lightrec-private.h"
#include "optimizer.h"
#include "regcache.h"

#include <stdbool.h>

struct interpreter;

static u32 int_CP0(struct interpreter *inter);
static u32 int_CP2(struct interpreter *inter);
static u32 int_SPECIAL(struct interpreter *inter);
static u32 int_META(struct interpreter *inter);
static u32 int_REGIMM(struct interpreter *inter);
static u32 int_branch(struct interpreter *inter, u32 pc,
		      union code code, bool branch);

typedef u32 (*lightrec_int_func_t)(struct interpreter *inter);

static const lightrec_int_func_t int_standard[64];

struct interpreter {
	struct lightrec_state *state;
	struct block *block;
	struct opcode *op;
	u32 cycles;
	bool delay_slot;
	bool load_delay;
	u16 offset;
};

static u32 int_get_branch_pc(const struct interpreter *inter)
{
	return get_branch_pc(inter->block, inter->offset, 0);
}

static inline u32 int_get_ds_pc(const struct interpreter *inter, s16 imm)
{
	/* Opcodes run on their own, out of a block, do not decide what comes
	 * next: nobody looks at what they return. */
	if (!inter->block)
		return 0;

	return get_ds_pc(inter->block, inter->offset, imm);
}

static inline struct opcode *next_op(const struct interpreter *inter)
{
	return &inter->op[1];
}

static inline u32 execute(lightrec_int_func_t func, struct interpreter *inter)
{
	return (*func)(inter);
}

/* A load that the next opcode does not see yet: go on after it with its value
 * pending */
static u32 int_early_load(struct interpreter *inter)
{
	lightrec_load_to_temp(inter->state, inter->op->c);

	return lightrec_check_load_delay(inter->state, int_get_ds_pc(inter, 1),
					 inter->op->i.rt);
}

static inline u32 lightrec_int_op(struct interpreter *inter)
{
	if (unlikely(inter->state->ops.sxy_select) && inter->block &&
	    (inter->op->i.op == OP_LW || inter->op->i.op == OP_SW ||
	     inter->op->i.op == OP_SH ||
	     (inter->op->i.op == OP_CP2 && inter->op->r.rs == OP_CP2_BASIC_MFC2 &&
	      inter->op->r.rd == 14))) {
		union code c = inter->op->c;
		u32 pc = inter->block->pc + (inter->offset << 2);
		u32 action = inter->state->ops.sxy_select(pc, c.opcode);

		if (action)
			inter->state->ops.sxy_move(action, c.i.rt,
				inter->state->regs.gpr[c.i.rs] + (s16)c.i.imm,
				inter->state->regs.gpr[c.i.rt]);
	}

	if (unlikely(op_flag_load_early(inter->op->flags)) &&
	    opcode_has_load_delay(inter->op->c))
		return int_early_load(inter);

	/* PGXP CPU-mode tracking: report non-memory ops before they
	 * execute, mirroring the recompiler.  Loads and stores are
	 * reported by the memory-map ops. */
	if (unlikely(inter->state->ops.pgxp_cpu) &&
	    lightrec_pgxp_cpu_tracked(inter->op->c))
		lightrec_pgxp_cpu_track(inter->state, inter->op->c);

	return execute(int_standard[inter->op->i.op], inter);
}

/* Run an opcode as it is in memory: blocks have none that write $zero, the
 * program can. */
static u32 lightrec_int_raw_op(struct interpreter *inter)
{
	u32 pc = lightrec_int_op(inter);

	inter->state->regs.gpr[0] = 0;

	return pc;
}

static inline u32 jump_skip(struct interpreter *inter)
{
	inter->op = next_op(inter);
	inter->offset++;

	if (op_flag_sync(inter->op->flags)) {
		inter->state->current_cycle += inter->cycles;
		inter->cycles = 0;
	}

	return lightrec_int_op(inter);
}

static inline u32 jump_next(struct interpreter *inter)
{
	inter->cycles += lightrec_cycles_of_opcode(inter->state, inter->op->c);

	if (unlikely(inter->delay_slot))
		return 0;

	return jump_skip(inter);
}

static inline u32 jump_after_branch(struct interpreter *inter)
{
	inter->cycles += lightrec_cycles_of_opcode(inter->state, inter->op->c);

	if (unlikely(inter->delay_slot))
		return 0;

	inter->op = next_op(inter);
	inter->offset++;

	return jump_skip(inter);
}

static void update_cycles_before_branch(struct interpreter *inter)
{
	u32 cycles;

	if (!inter->delay_slot) {
		cycles = lightrec_cycles_of_opcode(inter->state, inter->op->c);

		if (!op_flag_no_ds(inter->op->flags) &&
		    has_delay_slot(inter->op->c))
			cycles += lightrec_cycles_of_opcode(inter->state, next_op(inter)->c);

		inter->cycles += cycles;
		inter->state->current_cycle += inter->cycles;
		inter->cycles = -cycles;
	}
}

static bool is_branch_taken(const u32 *reg_cache, union code op)
{
	switch (op.i.op) {
	case OP_SPECIAL:
		return op.r.op == OP_SPECIAL_JR || op.r.op == OP_SPECIAL_JALR;
	case OP_J:
	case OP_JAL:
		return true;
	case OP_BEQ:
		return reg_cache[op.r.rs] == reg_cache[op.r.rt];
	case OP_BNE:
		return reg_cache[op.r.rs] != reg_cache[op.r.rt];
	case OP_BLEZ:
		return (s32)reg_cache[op.r.rs] <= 0;
	case OP_BGTZ:
		return (s32)reg_cache[op.r.rs] > 0;
	case OP_REGIMM:
		switch (op.r.rt) {
		case OP_REGIMM_BLTZ:
		case OP_REGIMM_BLTZAL:
			return (s32)reg_cache[op.r.rs] < 0;
		case OP_REGIMM_BGEZ:
		case OP_REGIMM_BGEZAL:
			return (s32)reg_cache[op.r.rs] >= 0;
		}
	default:
		break;
	}

	return false;
}

static u32 branch_get_next_pc(struct lightrec_state *state, union code c, u32 pc)
{
	switch (c.i.op) {
	case OP_SPECIAL:
		/* JR / JALR */
		return state->regs.gpr[c.r.rs];
	case OP_J:
	case OP_JAL:
		return (pc & 0xf0000000) | (c.j.imm << 2);
	default:
		/* Branch opcodes */
		return pc + 4 + ((s16)c.i.imm << 2);
	}
}

/* Branches in delay slots: each one runs as the delay slot of the one before
 * it, and its own delay slot is whatever comes next on the path taken so far.
 * "code" is the first branch found in a delay slot, "pc" the address of the
 * opcode that runs after it. Returns the address to go on from. */
#define MAX_BRANCH_CHAIN 64

static u32 int_branch_chain(struct interpreter *inter, union code code, u32 pc)
{
	struct lightrec_state *state = inter->state;
	struct interpreter inter2 = {
		.state = state,
		.delay_slot = true,
		.load_delay = true,
	};
	struct opcode op = {
		.flags = 0,
	};
	unsigned int i;
	u32 next_pc, mask;

	/* Branches can lead to each other for ever; stop somewhere, so that
	 * the caller gets to see its interrupts. */
	for (i = 0; has_delay_slot(code) && i < MAX_BRANCH_CHAIN; i++) {
		/* The base of a branch is the address of its delay slot */
		if (is_branch_taken(state->regs.gpr, code))
			next_pc = branch_get_next_pc(state, code, pc - 4);
		else
			next_pc = pc + 4;

		mask = (u32)opcode_write_mask(code);
		if (mask & ~BIT(0))
			state->regs.gpr[ctz32(mask)] = pc + 4;

		inter->cycles += lightrec_cycles_of_opcode(state, code);

		code = lightrec_read_opcode(state, pc);
		pc = next_pc;
	}

	if (has_delay_slot(code))
		return pc;

	op.c = code;
	inter2.op = &op;
	inter2.cycles = inter->cycles;
	lightrec_int_raw_op(&inter2);

	inter->cycles += lightrec_cycles_of_opcode(state, code);

	return pc;
}

static u32 int_delay_slot(struct interpreter *inter, u32 pc, bool branch)
{
	struct lightrec_state *state = inter->state;
	struct opcode *op = next_op(inter);
	union code op_next;
	struct interpreter inter2 = {
		.state = state,
		.cycles = inter->cycles,
		.delay_slot = true,
		.load_delay = true,
	};
	bool load_in_ds;
	u32 epc;

	if (op->i.op == OP_CP0 && op->r.rs == OP_CP0_RFE) {
		/* When an IRQ happens, the PSX exception handlers (when done)
		 * will jump back to the instruction that was executed right
		 * before the IRQ, unless it was a GTE opcode; in that case, it
		 * jumps to the instruction right after.
		 * Since we will never handle the IRQ right after a GTE opcode,
		 * but on branch boundaries, we need to adjust the return
		 * address so that the GTE opcode is effectively executed.
		 */
		epc = state->regs.cp0[14];

		if (epc == pc - 4) {
			op_next = lightrec_read_opcode(state, epc);
			if (op_next.i.op == OP_CP2)
				pc -= 4;
		}
	}

	if (inter->delay_slot) {
		/* The branch opcode was in a delay slot of another branch
		 * opcode. Just return the target address of the second
		 * branch. */
		return pc;
	}

	/* An opcode located in the delay slot performing a delayed read
	 * requires special handling; we will always resort to using the
	 * interpreter in that case. */
	/* A free-range load must finish before a taken branch returns to
	 * ordinary code. Do not consume the target instruction here. */
	load_in_ds = opcode_has_load_delay(op->c) &&
		!(state->in_free && branch && !lightrec_pc_is_free(state, pc));

	if (has_delay_slot(op->c))
		return int_branch_chain(inter, op->c,
					branch ? pc : int_get_ds_pc(inter, 2));

	if (load_in_ds && (branch || op_flag_emulate_branch(inter->op->flags))) {
		/* What comes next may read the register before it is loaded */
		if (!branch)
			pc = int_get_ds_pc(inter, 2);

		lightrec_load_to_temp(state, op->c);
		inter->cycles += lightrec_cycles_of_opcode(state, op->c);

		return lightrec_check_load_delay(state, pc, op->i.rt);
	}

	inter2.block = inter->block;
	inter2.op = op;
	inter2.offset = inter->offset + 1;

	/* Execute delay slot opcode */
	lightrec_int_raw_op(&inter2);

	inter->cycles += lightrec_cycles_of_opcode(state, op->c);

	return branch ? pc : int_get_ds_pc(inter, 2);
}

static u32 int_unimplemented(struct interpreter *inter)
{
	lightrec_set_exit_flags(inter->state, LIGHTREC_EXIT_UNKNOWN_OP);

	return inter->block ? inter->block->pc + (inter->offset << 2) : 0;
}

static u32 int_jump(struct interpreter *inter, bool link)
{
	struct lightrec_state *state = inter->state;
	u32 old_pc = int_get_branch_pc(inter);
	u32 pc = (old_pc & 0xf0000000) | (inter->op->j.imm << 2);

	if (link)
		state->regs.gpr[31] = old_pc + 8;

	if (op_flag_no_ds(inter->op->flags))
		return pc;

	return int_delay_slot(inter, pc, true);
}

static u32 int_J(struct interpreter *inter)
{
	return int_jump(inter, false);
}

static u32 int_JAL(struct interpreter *inter)
{
	return int_jump(inter, true);
}

static u32 int_jumpr(struct interpreter *inter, u8 link_reg)
{
	struct lightrec_state *state = inter->state;
	u32 old_pc = int_get_branch_pc(inter);
	u32 next_pc = state->regs.gpr[inter->op->r.rs];

	if (link_reg)
		state->regs.gpr[link_reg] = old_pc + 8;

	if (op_flag_no_ds(inter->op->flags))
		return next_pc;

	return int_delay_slot(inter, next_pc, true);
}

static u32 int_special_JR(struct interpreter *inter)
{
	return int_jumpr(inter, 0);
}

static u32 int_special_JALR(struct interpreter *inter)
{
	return int_jumpr(inter, inter->op->r.rd);
}

/* The delay slot has written over this block: it is not gone on with */
static bool int_smc_in_ds(const struct interpreter *inter)
{
	return !op_flag_no_ds(inter->op->flags) &&
		op_flag_smc(next_op(inter)->flags);
}

static u32 int_do_branch(struct interpreter *inter, u32 old_pc, u32 next_pc)
{
	if (!inter->delay_slot && op_flag_local_branch(inter->op->flags) &&
	    (s16)inter->op->c.i.imm >= 0 && !int_smc_in_ds(inter)) {
		next_pc = old_pc + ((1 + (s16)inter->op->c.i.imm) << 2);
		next_pc = lightrec_emulate_block(inter->state, inter->block, next_pc);
	}

	return next_pc;
}

static u32 int_branch(struct interpreter *inter, u32 pc,
		      union code code, bool branch)
{
	u32 next_pc = pc + 4 + ((s16)code.i.imm << 2);

	update_cycles_before_branch(inter);

	if (op_flag_no_ds(inter->op->flags)) {
		if (branch)
			return int_do_branch(inter, pc, next_pc);
		else
			return jump_next(inter);
	}

	if (!inter->delay_slot)
		next_pc = int_delay_slot(inter, next_pc, branch);

	if (branch)
		return int_do_branch(inter, pc, next_pc);

	if (!inter->delay_slot && has_delay_slot(next_op(inter)->c))
		return next_pc;

	if (op_flag_emulate_branch(inter->op->flags) ||
	    (!inter->delay_slot && int_smc_in_ds(inter)))
		return inter->delay_slot ? pc + 8 : next_pc;
	else
		return jump_after_branch(inter);
}

static u32 int_beq(struct interpreter *inter, bool bne)
{
	u32 rs, rt, old_pc = int_get_branch_pc(inter);

	rs = inter->state->regs.gpr[inter->op->i.rs];
	rt = inter->state->regs.gpr[inter->op->i.rt];

	return int_branch(inter, old_pc, inter->op->c, (rs == rt) ^ bne);
}

static u32 int_BEQ(struct interpreter *inter)
{
	return int_beq(inter, false);
}

static u32 int_BNE(struct interpreter *inter)
{
	return int_beq(inter, true);
}

static u32 int_bgez(struct interpreter *inter, bool link, bool lt, bool regimm)
{
	u32 old_pc = int_get_branch_pc(inter);
	s32 rs;

	/* The test comes first: $ra itself can be what is tested */
	rs = (s32)inter->state->regs.gpr[inter->op->i.rs];

	if (link)
		inter->state->regs.gpr[31] = old_pc + 8;

	return int_branch(inter, old_pc, inter->op->c,
			  ((regimm && !rs) || rs > 0) ^ lt);
}

static u32 int_regimm_BLTZ(struct interpreter *inter)
{
	return int_bgez(inter, false, true, true);
}

static u32 int_regimm_BGEZ(struct interpreter *inter)
{
	return int_bgez(inter, false, false, true);
}

static u32 int_regimm_BLTZAL(struct interpreter *inter)
{
	return int_bgez(inter, true, true, true);
}

static u32 int_regimm_BGEZAL(struct interpreter *inter)
{
	return int_bgez(inter, true, false, true);
}

static u32 int_BLEZ(struct interpreter *inter)
{
	return int_bgez(inter, false, true, false);
}

static u32 int_BGTZ(struct interpreter *inter)
{
	return int_bgez(inter, false, false, false);
}

static u32 int_cfc(struct interpreter *inter)
{
	struct lightrec_state *state = inter->state;
	const struct opcode *op = inter->op;
	u32 val;
	bool discard = op_flag_load_discard(op->flags);

	if (discard && state->ops.load_delay)
		state->ops.load_delay(state, op->r.rt, 0, LIGHTREC_LOAD_SAVE);
	val = lightrec_mfc(state, op->c);
	if (discard && state->ops.load_delay)
		state->ops.load_delay(state, op->r.rt, val, LIGHTREC_LOAD_DISCARD);

	if (!discard && likely(op->r.rt))
		state->regs.gpr[op->r.rt] = val;

	return jump_next(inter);
}

static u32 int_ctc(struct interpreter *inter)
{
	struct lightrec_state *state = inter->state;
	const struct opcode *op = inter->op;

	lightrec_mtc(state, op->c, op->r.rd, state->regs.gpr[op->r.rt]);

	/* If we have a MTC0 or CTC0 to CP0 register 12 (Status) or 13 (Cause),
	 * return early so that the emulator will be able to check software
	 * interrupt status. */
	if (!op_flag_no_ds(inter->op->flags) &&
	    op->i.op == OP_CP0 && (op->r.rd == 12 || op->r.rd == 13))
		return int_get_ds_pc(inter, 1);
	else
		return jump_next(inter);
}

static u32 int_cp0_RFE(struct interpreter *inter)
{
	lightrec_rfe(inter->state);

	return jump_next(inter);
}

static u32 int_CP(struct interpreter *inter)
{
	lightrec_cp(inter->state, inter->op->c);

	return jump_next(inter);
}

static u32 int_ADDI(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_i *op = &inter->op->i;

	if (likely(op->rt))
		reg_cache[op->rt] = reg_cache[op->rs] + (s32)(s16)op->imm;

	return jump_next(inter);
}

static u32 int_SLTI(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_i *op = &inter->op->i;

	if (likely(op->rt))
		reg_cache[op->rt] = (s32)reg_cache[op->rs] < (s32)(s16)op->imm;

	return jump_next(inter);
}

static u32 int_SLTIU(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_i *op = &inter->op->i;

	if (likely(op->rt))
		reg_cache[op->rt] = reg_cache[op->rs] < (u32)(s32)(s16)op->imm;

	return jump_next(inter);
}

static u32 int_ANDI(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_i *op = &inter->op->i;

	if (likely(op->rt))
		reg_cache[op->rt] = reg_cache[op->rs] & op->imm;

	return jump_next(inter);
}

static u32 int_ORI(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_i *op = &inter->op->i;

	if (likely(op->rt))
		reg_cache[op->rt] = reg_cache[op->rs] | op->imm;

	return jump_next(inter);
}

static u32 int_XORI(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_i *op = &inter->op->i;

	if (likely(op->rt))
		reg_cache[op->rt] = reg_cache[op->rs] ^ op->imm;

	return jump_next(inter);
}

static u32 int_LUI(struct interpreter *inter)
{
	struct opcode_i *op = &inter->op->i;

	inter->state->regs.gpr[op->rt] = op->imm << 16;

	return jump_next(inter);
}

static u32 int_io(struct interpreter *inter, bool is_load)
{
	struct opcode_i *op = &inter->op->i;
	u32 *reg_cache = inter->state->regs.gpr;
	u32 val, *flags = NULL;
	bool discard = op_flag_load_discard(inter->op->flags);

	if (!inter->load_delay && inter->block)
		flags = &inter->op->flags;

	if (is_load && discard && inter->state->ops.load_delay)
		inter->state->ops.load_delay(inter->state, op->rt, 0, LIGHTREC_LOAD_SAVE);

	val = lightrec_rw(inter->state, inter->op->c,
			  reg_cache[op->rs], reg_cache[op->rt],
			  flags, inter->block, inter->offset);

	if (is_load && discard && inter->state->ops.load_delay)
		inter->state->ops.load_delay(inter->state, op->rt, val, LIGHTREC_LOAD_DISCARD);
	if (is_load && !discard && op->rt)
		reg_cache[op->rt] = val;

	return jump_next(inter);
}

static u32 int_load(struct interpreter *inter)
{
	return int_io(inter, true);
}

static u32 int_store(struct interpreter *inter)
{
	u32 next_pc, pc, cycles;

	if (likely(!op_flag_smc(inter->op->flags)))
		return int_io(inter, false);

	lightrec_rw(inter->state, inter->op->c,
		    inter->state->regs.gpr[inter->op->i.rs],
		    inter->state->regs.gpr[inter->op->i.rt],
		    &inter->op->flags, inter->block, inter->offset);

	next_pc = int_get_ds_pc(inter, 1);

	if (!inter->delay_slot && op_flag_no_ds(inter->op->flags)) {
		/* The branch whose delay slot this is comes next, and says
		 * where to go. As in a delay slot, it does not go on with the
		 * block itself, and gives 0 if it is not taken. (The end of
		 * the block adds its cycles, as the last opcode's.) */
		cycles = inter->cycles
			+ lightrec_cycles_of_opcode(inter->state, inter->op->c);
		inter->op = next_op(inter);
		inter->offset++;
		inter->delay_slot = true;
		pc = lightrec_int_op(inter);
		inter->delay_slot = false;
		inter->cycles = cycles;

		if (pc || inter->op->i.op == OP_SPECIAL)
			next_pc = pc;
	}

	/* Invalidate next PC, to force the rest of the block to be rebuilt */
	lightrec_invalidate(inter->state, next_pc, 4);

	return next_pc;
}

static u32 int_LWC2(struct interpreter *inter)
{
	return int_io(inter, false);
}

static u32 int_special_SLL(struct interpreter *inter)
{
	struct opcode *op = inter->op;
	u32 rt;

	if (op->opcode) { /* Handle NOPs */
		rt = inter->state->regs.gpr[op->r.rt];
		inter->state->regs.gpr[op->r.rd] = rt << op->r.imm;
	}

	return jump_next(inter);
}

static u32 int_special_SRL(struct interpreter *inter)
{
	struct opcode *op = inter->op;
	u32 rt = inter->state->regs.gpr[op->r.rt];

	inter->state->regs.gpr[op->r.rd] = rt >> op->r.imm;

	return jump_next(inter);
}

static u32 int_special_SRA(struct interpreter *inter)
{
	struct opcode *op = inter->op;
	s32 rt = inter->state->regs.gpr[op->r.rt];

	inter->state->regs.gpr[op->r.rd] = rt >> op->r.imm;

	return jump_next(inter);
}

static u32 int_special_SLLV(struct interpreter *inter)
{
	struct opcode *op = inter->op;
	u32 rs = inter->state->regs.gpr[op->r.rs];
	u32 rt = inter->state->regs.gpr[op->r.rt];

	inter->state->regs.gpr[op->r.rd] = rt << (rs & 0x1f);

	return jump_next(inter);
}

static u32 int_special_SRLV(struct interpreter *inter)
{
	struct opcode *op = inter->op;
	u32 rs = inter->state->regs.gpr[op->r.rs];
	u32 rt = inter->state->regs.gpr[op->r.rt];

	inter->state->regs.gpr[op->r.rd] = rt >> (rs & 0x1f);

	return jump_next(inter);
}

static u32 int_special_SRAV(struct interpreter *inter)
{
	struct opcode *op = inter->op;
	u32 rs = inter->state->regs.gpr[op->r.rs];
	s32 rt = inter->state->regs.gpr[op->r.rt];

	inter->state->regs.gpr[op->r.rd] = rt >> (rs & 0x1f);

	return jump_next(inter);
}

static u32 int_syscall_break(struct interpreter *inter)
{

	if (inter->op->r.op == OP_SPECIAL_BREAK)
		lightrec_set_exit_flags(inter->state, LIGHTREC_EXIT_BREAK);
	else
		lightrec_set_exit_flags(inter->state, LIGHTREC_EXIT_SYSCALL);

	return int_get_ds_pc(inter, 0);
}

static u32 int_special_MFHI(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_r *op = &inter->op->r;

	if (likely(op->rd))
		reg_cache[op->rd] = reg_cache[REG_HI];

	return jump_next(inter);
}

static u32 int_special_MTHI(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;

	reg_cache[REG_HI] = reg_cache[inter->op->r.rs];

	return jump_next(inter);
}

static u32 int_special_MFLO(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_r *op = &inter->op->r;

	if (likely(op->rd))
		reg_cache[op->rd] = reg_cache[REG_LO];

	return jump_next(inter);
}

static u32 int_special_MTLO(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;

	reg_cache[REG_LO] = reg_cache[inter->op->r.rs];

	return jump_next(inter);
}

static u32 int_special_MULT(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	s32 rs = reg_cache[inter->op->r.rs];
	s32 rt = reg_cache[inter->op->r.rt];
	u8 reg_lo = get_mult_div_lo(inter->op->c);
	u8 reg_hi = get_mult_div_hi(inter->op->c);
	u64 res = (s64)rs * (s64)rt;

	if (!op_flag_no_hi(inter->op->flags))
		reg_cache[reg_hi] = res >> 32;
	if (!op_flag_no_lo(inter->op->flags))
		reg_cache[reg_lo] = res;

	return jump_next(inter);
}

static u32 int_special_MULTU(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	u32 rs = reg_cache[inter->op->r.rs];
	u32 rt = reg_cache[inter->op->r.rt];
	u8 reg_lo = get_mult_div_lo(inter->op->c);
	u8 reg_hi = get_mult_div_hi(inter->op->c);
	u64 res = (u64)rs * (u64)rt;

	if (!op_flag_no_hi(inter->op->flags))
		reg_cache[reg_hi] = res >> 32;
	if (!op_flag_no_lo(inter->op->flags))
		reg_cache[reg_lo] = res;

	return jump_next(inter);
}

static u32 int_special_DIV(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	s32 rs = reg_cache[inter->op->r.rs];
	s32 rt = reg_cache[inter->op->r.rt];
	u8 reg_lo = get_mult_div_lo(inter->op->c);
	u8 reg_hi = get_mult_div_hi(inter->op->c);
	u32 lo, hi;

	if (rt == 0) {
		hi = rs;
		lo = (rs < 0) * 2 - 1;
	} else if (rt == -1) {
		/* The host may raise an exception for 0x80000000 / -1 */
		lo = 0 - (u32) rs;
		hi = 0;
	} else {
		lo = rs / rt;
		hi = rs % rt;
	}

	if (!op_flag_no_hi(inter->op->flags))
		reg_cache[reg_hi] = hi;
	if (!op_flag_no_lo(inter->op->flags))
		reg_cache[reg_lo] = lo;

	return jump_next(inter);
}

static u32 int_special_DIVU(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	u32 rs = reg_cache[inter->op->r.rs];
	u32 rt = reg_cache[inter->op->r.rt];
	u8 reg_lo = get_mult_div_lo(inter->op->c);
	u8 reg_hi = get_mult_div_hi(inter->op->c);
	u32 lo, hi;

	if (rt == 0) {
		hi = rs;
		lo = (u32)-1;
	} else {
		lo = rs / rt;
		hi = rs % rt;
	}

	if (!op_flag_no_hi(inter->op->flags))
		reg_cache[reg_hi] = hi;
	if (!op_flag_no_lo(inter->op->flags))
		reg_cache[reg_lo] = lo;

	return jump_next(inter);
}

static u32 int_special_ADD(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_r *op = &inter->op->r;
	s32 rs = reg_cache[op->rs];
	s32 rt = reg_cache[op->rt];

	if (likely(op->rd)) {
		reg_cache[op->rd] = rs + rt;

		if (inter->state->ops.pgxp_addu_identity &&
		    (op_flag_pgxp_addu_identity(inter->op->flags) ||
		     opcode_is_addu_identity(inter->op->c)))
			(*inter->state->ops.pgxp_addu_identity)(
					inter->state, inter->op->opcode,
					reg_cache[op->rd]);
	}

	return jump_next(inter);
}

static u32 int_special_SUB(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_r *op = &inter->op->r;
	u32 rs = reg_cache[op->rs];
	u32 rt = reg_cache[op->rt];

	if (likely(op->rd))
		reg_cache[op->rd] = rs - rt;

	return jump_next(inter);
}

static u32 int_special_AND(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_r *op = &inter->op->r;
	u32 rs = reg_cache[op->rs];
	u32 rt = reg_cache[op->rt];

	if (likely(op->rd))
		reg_cache[op->rd] = rs & rt;

	return jump_next(inter);
}

static u32 int_special_OR(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_r *op = &inter->op->r;
	u32 rs = reg_cache[op->rs];
	u32 rt = reg_cache[op->rt];

	if (likely(op->rd))
		reg_cache[op->rd] = rs | rt;

	return jump_next(inter);
}

static u32 int_special_XOR(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_r *op = &inter->op->r;
	u32 rs = reg_cache[op->rs];
	u32 rt = reg_cache[op->rt];

	if (likely(op->rd))
		reg_cache[op->rd] = rs ^ rt;

	return jump_next(inter);
}

static u32 int_special_NOR(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_r *op = &inter->op->r;
	u32 rs = reg_cache[op->rs];
	u32 rt = reg_cache[op->rt];

	if (likely(op->rd))
		reg_cache[op->rd] = ~(rs | rt);

	return jump_next(inter);
}

static u32 int_special_SLT(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_r *op = &inter->op->r;
	s32 rs = reg_cache[op->rs];
	s32 rt = reg_cache[op->rt];

	if (likely(op->rd))
		reg_cache[op->rd] = rs < rt;

	return jump_next(inter);
}

static u32 int_special_SLTU(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_r *op = &inter->op->r;
	u32 rs = reg_cache[op->rs];
	u32 rt = reg_cache[op->rt];

	if (likely(op->rd))
		reg_cache[op->rd] = rs < rt;

	return jump_next(inter);
}

static u32 int_META_MOV(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_m *op = &inter->op->m;
	union code identity = { .opcode = 0 };

	if (likely(op->rd)) {
		reg_cache[op->rd] = reg_cache[op->rs];

		if (op_flag_pgxp_addu_identity(inter->op->flags) &&
		    inter->state->ops.pgxp_addu_identity) {
			identity.r.op = OP_SPECIAL_ADDU;
			identity.r.rs = op->rs;
			identity.r.rd = op->rd;
			(*inter->state->ops.pgxp_addu_identity)(
					inter->state, identity.opcode,
					reg_cache[op->rd]);
		}
	}

	return jump_next(inter);
}

static u32 int_META_EXTC(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_m *op = &inter->op->m;

	if (likely(op->rd))
		reg_cache[op->rd] = (u32)(s32)(s8)reg_cache[op->rs];

	return jump_next(inter);
}

static u32 int_META_EXTS(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	struct opcode_m *op = &inter->op->m;

	if (likely(op->rd))
		reg_cache[op->rd] = (u32)(s32)(s16)reg_cache[op->rs];

	return jump_next(inter);
}

static u32 int_META_MULT2(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	union code c = inter->op->c;
	u32 rs = reg_cache[c.r.rs];
	u8 reg_lo = get_mult_div_lo(c);
	u8 reg_hi = get_mult_div_hi(c);

	if (!op_flag_no_lo(inter->op->flags)) {
		if (c.r.op < 32)
			reg_cache[reg_lo] = rs << c.r.op;
		else
			reg_cache[reg_lo] = 0;
	}

	if (!op_flag_no_hi(inter->op->flags)) {
		if (c.r.op >= 32) {
			reg_cache[reg_hi] = rs << (c.r.op - 32);
		}
		else if (c.i.op == OP_META_MULT2) {
			if (c.r.op)
				reg_cache[reg_hi] = (s32) rs >> (32 - c.r.op);
			else
				reg_cache[reg_hi] = (s32) rs >> 31;
		} else {
			if (c.r.op)
				reg_cache[reg_hi] = rs >> (32 - c.r.op);
			else
				reg_cache[reg_hi] = 0;
		}
	}

	return jump_next(inter);
}

static u32 int_META_COM(struct interpreter *inter)
{
	u32 *reg_cache = inter->state->regs.gpr;
	union code c = inter->op->c;

	if (likely(c.m.rd))
		reg_cache[c.m.rd] = ~reg_cache[c.m.rs];

	return jump_next(inter);
}

static const lightrec_int_func_t int_standard[64] = {
	SET_DEFAULT_ELM(int_standard, int_unimplemented),
	[OP_SPECIAL]		= int_SPECIAL,
	[OP_REGIMM]		= int_REGIMM,
	[OP_J]			= int_J,
	[OP_JAL]		= int_JAL,
	[OP_BEQ]		= int_BEQ,
	[OP_BNE]		= int_BNE,
	[OP_BLEZ]		= int_BLEZ,
	[OP_BGTZ]		= int_BGTZ,
	[OP_ADDI]		= int_ADDI,
	[OP_ADDIU]		= int_ADDI,
	[OP_SLTI]		= int_SLTI,
	[OP_SLTIU]		= int_SLTIU,
	[OP_ANDI]		= int_ANDI,
	[OP_ORI]		= int_ORI,
	[OP_XORI]		= int_XORI,
	[OP_LUI]		= int_LUI,
	[OP_CP0]		= int_CP0,
	[OP_CP2]		= int_CP2,
	[OP_LB]			= int_load,
	[OP_LH]			= int_load,
	[OP_LWL]		= int_load,
	[OP_LW]			= int_load,
	[OP_LBU]		= int_load,
	[OP_LHU]		= int_load,
	[OP_LWR]		= int_load,
	[OP_SB]			= int_store,
	[OP_SH]			= int_store,
	[OP_SWL]		= int_store,
	[OP_SW]			= int_store,
	[OP_SWR]		= int_store,
	[OP_LWC2]		= int_LWC2,
	[OP_SWC2]		= int_store,

	[OP_META]		= int_META,
	[OP_META_MULT2]		= int_META_MULT2,
	[OP_META_MULTU2]	= int_META_MULT2,
	[OP_META_LWU]		= int_load,
};

static const lightrec_int_func_t int_special[64] = {
	SET_DEFAULT_ELM(int_special, int_unimplemented),
	[OP_SPECIAL_SLL]	= int_special_SLL,
	[OP_SPECIAL_SRL]	= int_special_SRL,
	[OP_SPECIAL_SRA]	= int_special_SRA,
	[OP_SPECIAL_SLLV]	= int_special_SLLV,
	[OP_SPECIAL_SRLV]	= int_special_SRLV,
	[OP_SPECIAL_SRAV]	= int_special_SRAV,
	[OP_SPECIAL_JR]		= int_special_JR,
	[OP_SPECIAL_JALR]	= int_special_JALR,
	[OP_SPECIAL_SYSCALL]	= int_syscall_break,
	[OP_SPECIAL_BREAK]	= int_syscall_break,
	[OP_SPECIAL_MFHI]	= int_special_MFHI,
	[OP_SPECIAL_MTHI]	= int_special_MTHI,
	[OP_SPECIAL_MFLO]	= int_special_MFLO,
	[OP_SPECIAL_MTLO]	= int_special_MTLO,
	[OP_SPECIAL_MULT]	= int_special_MULT,
	[OP_SPECIAL_MULTU]	= int_special_MULTU,
	[OP_SPECIAL_DIV]	= int_special_DIV,
	[OP_SPECIAL_DIVU]	= int_special_DIVU,
	[OP_SPECIAL_ADD]	= int_special_ADD,
	[OP_SPECIAL_ADDU]	= int_special_ADD,
	[OP_SPECIAL_SUB]	= int_special_SUB,
	[OP_SPECIAL_SUBU]	= int_special_SUB,
	[OP_SPECIAL_AND]	= int_special_AND,
	[OP_SPECIAL_OR]		= int_special_OR,
	[OP_SPECIAL_XOR]	= int_special_XOR,
	[OP_SPECIAL_NOR]	= int_special_NOR,
	[OP_SPECIAL_SLT]	= int_special_SLT,
	[OP_SPECIAL_SLTU]	= int_special_SLTU,
};

static const lightrec_int_func_t int_regimm[64] = {
	SET_DEFAULT_ELM(int_regimm, int_unimplemented),
	[OP_REGIMM_BLTZ]	= int_regimm_BLTZ,
	[OP_REGIMM_BGEZ]	= int_regimm_BGEZ,
	[OP_REGIMM_BLTZAL]	= int_regimm_BLTZAL,
	[OP_REGIMM_BGEZAL]	= int_regimm_BGEZAL,
};

static const lightrec_int_func_t int_cp0[64] = {
	SET_DEFAULT_ELM(int_cp0, int_CP),
	[OP_CP0_MFC0]		= int_cfc,
	[OP_CP0_CFC0]		= int_cfc,
	[OP_CP0_MTC0]		= int_ctc,
	[OP_CP0_CTC0]		= int_ctc,
	[OP_CP0_RFE]		= int_cp0_RFE,
};

static const lightrec_int_func_t int_cp2_basic[64] = {
	SET_DEFAULT_ELM(int_cp2_basic, int_CP),
	[OP_CP2_BASIC_MFC2]	= int_cfc,
	[OP_CP2_BASIC_CFC2]	= int_cfc,
	[OP_CP2_BASIC_MTC2]	= int_ctc,
	[OP_CP2_BASIC_CTC2]	= int_ctc,
};

static const lightrec_int_func_t int_meta[64] = {
	SET_DEFAULT_ELM(int_meta, int_unimplemented),
	[OP_META_MOV]		= int_META_MOV,
	[OP_META_EXTC]		= int_META_EXTC,
	[OP_META_EXTS]		= int_META_EXTS,
	[OP_META_COM]		= int_META_COM,
};

static u32 int_SPECIAL(struct interpreter *inter)
{
	lightrec_int_func_t f = int_special[inter->op->r.op];

	if (!HAS_DEFAULT_ELM && unlikely(!f))
		return int_unimplemented(inter);

	return execute(f, inter);
}

static u32 int_REGIMM(struct interpreter *inter)
{
	lightrec_int_func_t f = int_regimm[inter->op->r.rt];

	if (!HAS_DEFAULT_ELM && unlikely(!f))
		return int_unimplemented(inter);

	return execute(f, inter);
}

static u32 int_CP0(struct interpreter *inter)
{
	lightrec_int_func_t f = int_cp0[inter->op->r.rs];

	if (!HAS_DEFAULT_ELM && unlikely(!f))
		return int_CP(inter);

	return execute(f, inter);
}

static u32 int_CP2(struct interpreter *inter)
{
	if (inter->op->r.op == OP_CP2_BASIC) {
		lightrec_int_func_t f = int_cp2_basic[inter->op->r.rs];
		if (HAS_DEFAULT_ELM || likely(f))
			return execute(f, inter);
	}

	return int_CP(inter);
}

static u32 int_META(struct interpreter *inter)
{
	lightrec_int_func_t f = int_meta[inter->op->m.op];

	if (!HAS_DEFAULT_ELM && unlikely(!f))
		return int_unimplemented(inter);

	return execute(f, inter);
}

static u32 lightrec_emulate_block_list(struct lightrec_state *state,
				       struct block *block, u32 offset)
{
	struct interpreter inter = {
		.block = block,
		.state = state,
		.offset = offset,
		.op = &block->opcode_list[offset],
	};
	u32 pc;

	pc = lightrec_int_op(&inter);

	/* Add the cycles of the last branch */
	inter.cycles += lightrec_cycles_of_opcode(inter.state, inter.op->c);

	state->current_cycle += inter.cycles;

	return pc;
}

/* A block of a free range: no time passes in it, the count goes on from
 * where it was, or from where the frontend put it */
static u32
lightrec_emulate_free_block(struct lightrec_state *state, struct block *block,
			    u32 offset)
{
	u32 pc;

	state->in_free = true;
	state->free_cycle = state->current_cycle;
	pc = lightrec_emulate_block_list(state, block, offset);
	state->current_cycle = state->free_cycle;
	state->in_free = false;
	return pc;
}

u32 lightrec_emulate_block(struct lightrec_state *state, struct block *block, u32 pc)
{
	u32 offset = (kunseg(pc) - kunseg(block->pc)) >> 2;

	if (offset < block->nb_ops)
		return lightrec_emulate_block_list(state, block, offset);

	pr_err(PC_FMT" is outside block at "PC_FMT"\n", pc, block->pc);

	lightrec_set_exit_flags(state, LIGHTREC_EXIT_SEGFAULT);

	return 0;
}

/* Go on at pc with a load to the register pending in temp_reg, up to where
 * none is */
u32 lightrec_handle_load_delay(struct lightrec_state *state, u32 pc, u32 reg)
{
	union code c = lightrec_read_opcode(state, pc);
	struct opcode op[2] = { { .flags = 0 }, { .flags = 0 } };
	struct block block = { .opcode_list = op, .nb_ops = 2 };
	struct interpreter inter = {
		.block = &block,
		.state = state,
		.op = op,
		.load_delay = true,
	};
	u32 *reg_cache = state->regs.gpr;
	u32 reg_mask, next_pc, val, old;
	bool branch_taken, merge;

	while (opcode_has_load_delay(c)) {
		/* This one's register is pending in turn. LWL and LWR take the
		 * value that is, and what comes next sees the one before. */
		merge = c.i.rt == reg && c.i.rs != reg &&
			(c.i.op == OP_LWL || c.i.op == OP_LWR);
		val = state->temp_reg;
		old = reg_cache[reg];

		if (state->ops.load_delay)
			state->ops.load_delay(state, reg, val,
					      c.i.rt == reg && !merge ?
					      LIGHTREC_LOAD_CANCEL : LIGHTREC_LOAD_COMMIT);
		if (merge)
			reg_cache[reg] = val;

		lightrec_load_to_temp(state, c);

		if (merge)
			reg_cache[reg] = old;
		else if (c.i.rt != reg)
			reg_cache[reg] = val;

		inter.cycles += lightrec_cycles_of_opcode(state, c);
		reg = c.i.rt;
		pc += 4;

		if (!reg)
			goto out;

		c = lightrec_read_opcode(state, pc);
		if (opcode_reads_register(c, reg))
			continue;

		merge = opcode_writes_register(c, reg);
		if (!merge)
			reg_cache[reg] = state->temp_reg;
		if (state->ops.load_delay)
			state->ops.load_delay(state, reg, state->temp_reg,
					      merge ? LIGHTREC_LOAD_CANCEL :
					      LIGHTREC_LOAD_COMMIT);
		goto out;
	}

	op[0].c = c;
	block.pc = pc;

	if (has_delay_slot(c)) {
		op[0].flags = LIGHTREC_EMULATE_BRANCH;
		op[1].c = lightrec_read_opcode(state, pc + 4);

		branch_taken = is_branch_taken(reg_cache, c);
		next_pc = branch_get_next_pc(state, c, pc);

		/* Branch was evaluated, we can write the load opcode's target
		 * register now. */
		reg_cache[reg] = state->temp_reg;
		if (state->ops.load_delay)
			state->ops.load_delay(state, reg, state->temp_reg, LIGHTREC_LOAD_COMMIT);

		/* Handle JALR / regimm opcodes setting $ra (or any other
		 * register in the case of JALR) */
		reg_mask = (u32)opcode_write_mask(c);
		if (reg_mask & ~BIT(0))
			reg_cache[ctz32(reg_mask)] = pc + 8;

		inter.cycles += lightrec_cycles_of_opcode(state, c);

		/* Handle delay slot of the branch opcode */
		pc = int_delay_slot(&inter, next_pc, branch_taken);
	} else {
		/* Make sure we only run one instruction */
		inter.delay_slot = true;

		lightrec_int_raw_op(&inter);
		pc += 4;

		if (!opcode_writes_register(c, reg)) {
			reg_cache[reg] = state->temp_reg;
			if (state->ops.load_delay)
				state->ops.load_delay(state, reg, state->temp_reg, LIGHTREC_LOAD_COMMIT);
		} else if (state->ops.load_delay) {
			state->ops.load_delay(state, reg, 0, LIGHTREC_LOAD_CANCEL);
		}
	}

out:
	state->current_cycle += inter.cycles;

	return pc;
}

/* lightrec_emulate_block() while there are free ranges
 * (lightrec_set_free_ranges) */
u32 lightrec_emulate_block_free(struct lightrec_state *state,
				struct block *block, u32 pc)
{
	u32 offset = (kunseg(pc) - kunseg(block->pc)) >> 2;

	if (!state->in_free && block_has_flag(block, BLOCK_FREE)
	    && offset < block->nb_ops)
		return lightrec_emulate_free_block(state, block, offset);

	return lightrec_emulate_block(state, block, pc);
}
