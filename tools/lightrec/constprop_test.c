/* constprop_test: what lightrec's compiler takes to be known of a register
 * is so.
 *
 * Random opcodes, one after the other, are given to
 * lightrec_consts_propagate() and run on numbers as the console runs them.
 * After each, every bit it calls known must have the value it says, and the
 * bits it calls copies of the sign must be that. Loads give any number that
 * their kind can; the numbers and immediates are mostly ones near the edges.
 *
 * usage: constprop_test [first seed] [seeds]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "constprop.h"
#include "disassembler.h"
#include "lightrec-private.h"
#include "optimizer.h"

#define LENGTH 24
#define REGS   6              /* few, so that they meet: $0 to $5 */

/* (optimizer.c's, for the branches, of which there are none here) */
bool opcode_writes_register(union code op, u8 reg_nb)
{
	(void)op;
	(void)reg_nb;
	return false;
}

static u32 state;

static u32 rnd(void)
{
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return state;
}

static u32 number(void)
{
	u32 value = rnd();

	switch (rnd() % 8) {
	case 0: return 0;
	case 1: return 0xffffffff;
	case 2: return BIT(value & 31);
	case 3: return BIT(value & 31) - 1;
	case 4: return ~(BIT(value & 31) - 1);
	case 5: return value & 0xff;
	case 6: return (u32)(s32)(s16)value;
	default: return value;
	}
}

static u8 reg(void)
{
	return (u8)(rnd() % REGS);
}

/* An opcode, and what it does to the numbers */
static union code step(u32 *r)
{
	static const u8 shifts[] = { OP_SPECIAL_SLL, OP_SPECIAL_SRL,
		OP_SPECIAL_SRA, OP_SPECIAL_SLLV, OP_SPECIAL_SRLV,
		OP_SPECIAL_SRAV };
	static const u8 alu[] = { OP_SPECIAL_ADDU, OP_SPECIAL_ADDU,
		OP_SPECIAL_SUBU, OP_SPECIAL_SUBU, OP_SPECIAL_AND,
		OP_SPECIAL_OR, OP_SPECIAL_XOR, OP_SPECIAL_NOR,
		OP_SPECIAL_SLT, OP_SPECIAL_SLTU };
	static const u8 imms[] = { OP_ADDIU, OP_ADDIU, OP_SLTI, OP_SLTIU,
		OP_ANDI, OP_ORI, OP_XORI, OP_LUI };
	static const u8 loads[] = { OP_LB, OP_LBU, OP_LH, OP_LHU, OP_LW,
		OP_LWL, OP_LWR };
	static const u8 metas[] = { OP_META_MOV, OP_META_EXTC, OP_META_EXTS,
		OP_META_COM };
	union code c;
	u32 a, b, out = 0, mem;
	u8 rd = reg(), shift;

	c.opcode = 0;

	switch (rnd() % 5) {
	case 0:
		c.r.op = shifts[rnd() % sizeof(shifts)];
		c.r.rs = reg();
		c.r.rt = reg();
		c.r.rd = rd;
		if (c.r.op < OP_SPECIAL_SLLV)
			c.r.imm = rnd() & 31;
		a = r[c.r.rt];
		b = c.r.op < OP_SPECIAL_SLLV ? c.r.imm : r[c.r.rs] & 31;
		switch (c.r.op) {
		case OP_SPECIAL_SLL: case OP_SPECIAL_SLLV:
			out = a << b;
			break;
		case OP_SPECIAL_SRL: case OP_SPECIAL_SRLV:
			out = a >> b;
			break;
		default:
			out = (u32)((s32)a >> b);
			break;
		}
		break;
	case 1:
		c.r.op = alu[rnd() % sizeof(alu)];
		c.r.rs = reg();
		c.r.rt = reg();
		c.r.rd = rd;
		a = r[c.r.rs];
		b = r[c.r.rt];
		switch (c.r.op) {
		case OP_SPECIAL_ADDU: out = a + b; break;
		case OP_SPECIAL_SUBU: out = a - b; break;
		case OP_SPECIAL_AND:  out = a & b; break;
		case OP_SPECIAL_OR:   out = a | b; break;
		case OP_SPECIAL_XOR:  out = a ^ b; break;
		case OP_SPECIAL_NOR:  out = ~(a | b); break;
		case OP_SPECIAL_SLT:  out = (s32)a < (s32)b; break;
		default:              out = a < b; break;
		}
		break;
	case 2:
		c.i.op = imms[rnd() % sizeof(imms)];
		c.i.rs = c.i.op == OP_LUI ? 0 : reg();
		c.i.rt = rd;
		c.i.imm = (u16)number();
		a = r[c.i.rs];
		b = (u32)(s32)(s16)c.i.imm;
		switch (c.i.op) {
		case OP_ADDIU: out = a + b; break;
		case OP_SLTI:  out = (s32)a < (s32)b; break;
		case OP_SLTIU: out = a < b; break;
		case OP_ANDI:  out = a & c.i.imm; break;
		case OP_ORI:   out = a | c.i.imm; break;
		case OP_XORI:  out = a ^ c.i.imm; break;
		default:       out = (u32)c.i.imm << 16; break;
		}
		break;
	case 3:
		c.i.op = loads[rnd() % sizeof(loads)];
		c.i.rs = reg();
		c.i.rt = rd;
		c.i.imm = (u16)rnd();
		mem = number();
		shift = (u8)(((r[c.i.rs] + c.i.imm) & 3) * 8);
		switch (c.i.op) {
		case OP_LB:  out = (u32)(s32)(s8)mem; break;
		case OP_LBU: out = mem & 0xff; break;
		case OP_LH:  out = (u32)(s32)(s16)mem; break;
		case OP_LHU: out = mem & 0xffff; break;
		case OP_LW:  out = mem; break;
		case OP_LWL:
			out = (r[rd] & (0x00ffffffu >> shift))
				| mem << (24 - shift);
			break;
		default:
			out = (r[rd] & ~(0xffffffffu >> shift)) | mem >> shift;
			break;
		}
		break;
	default:
		c.m.op = metas[rnd() % sizeof(metas)];
		c.i.op = OP_META;
		c.m.rs = reg();
		c.m.rd = rd;
		a = r[c.m.rs];
		switch (c.m.op) {
		case OP_META_MOV:  out = a; break;
		case OP_META_EXTC: out = (u32)(s32)(s8)a; break;
		case OP_META_EXTS: out = (u32)(s32)(s16)a; break;
		default:           out = ~a; break;
		}
		break;
	}

	if (rd)
		r[rd] = out;
	return c;
}

int main(int argc, char **argv)
{
	u32 first = argc > 1 ? (u32)strtoul(argv[1], NULL, 0) : 1;
	u32 seeds = argc > 2 ? (u32)strtoul(argv[2], NULL, 0) : 2000000;
	struct opcode list[LENGTH + 1];
	struct constprop_data v[32], before[32];
	unsigned int i, k, wrong = 0;
	struct block block;
	u32 seed, r[32], was[32], bits;

	memset(&block, 0, sizeof(block));
	block.pc = 0x80010000;
	block.opcode_list = list;
	block.nb_ops = LENGTH + 1;

	for (seed = first; seed != first + seeds && wrong < 10; seed++) {
		state = seed * 2654435761u | 1;
		memset(list, 0, sizeof(list));
		memset(v, 0, sizeof(v));
		v[0].known = 0xffffffff;
		for (i = 0; i < 32; i++)
			r[i] = i ? number() : 0;

		for (i = 1; i <= LENGTH; i++) {
			memcpy(before, v, sizeof(v));
			memcpy(was, r, sizeof(r));
			list[i - 1].c = step(r);
			lightrec_consts_propagate(&block, i, v);

			for (k = 0; k < REGS; k++) {
				bits = (s32)r[k] < 0 ? ~r[k] : r[k];
				if (!((v[k].value ^ r[k]) & v[k].known)
				    && !(bits & v[k].sign))
					continue;
				printf("[constprop] seed %u, opcode %u (%08x): "
				       "$%u is %08x, not value %08x known %08x "
				       "sign %08x\n", seed, i, list[i - 1].opcode,
				       k, r[k], v[k].value, v[k].known,
				       v[k].sign);
				for (k = 0; k < REGS; k++)
					printf("  $%u was %08x: value %08x "
					       "known %08x sign %08x\n", k,
					       was[k], before[k].value,
					       before[k].known, before[k].sign);
				wrong++;
				i = LENGTH;
				break;
			}
		}
	}

	printf("[constprop] %u seeds: %s\n", seed - first,
	       wrong ? "FAIL" : "OK");
	return wrong != 0;
}
