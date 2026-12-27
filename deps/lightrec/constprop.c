// SPDX-License-Identifier: LGPL-2.1-or-later
/*
 * Copyright (C) 2022 Paul Cercueil <paul@crapouillou.net>
 */

#include "constprop.h"
#include "disassembler.h"
#include "lightrec-private.h"
#include "optimizer.h"

#include <stdbool.h>
#include <string.h>

static u32 get_min_value(const struct constprop_data *d)
{
	/* Min value: all sign bits to 1, all unknown bits but MSB to 0 */
	return (d->value & d->known) | d->sign | (~d->known & BIT(31));
}

static u32 get_max_value(const struct constprop_data *d)
{
	/* Max value: all sign bits to 0, all unknown bits to 1 */
	return ((d->value & d->known) | ~d->known) & ~d->sign;
}

/* The greatest value, signed: get_max_value() has an unknown bit 31 as 1 */
static s32 get_max_signed(const struct constprop_data *d)
{
	return (s32)(get_max_value(d) & (d->known | ~BIT(31)));
}

/* The upper bits that are all like bit 31 */
static u32 lightrec_get_sign_mask(const struct constprop_data *d)
{
	u32 imm;

	if (d->sign)
		return d->sign;

	imm = (d->value & BIT(31)) ? d->value : ~d->value;
	imm = ~(imm & d->known);
	if (imm)
		imm = 32 - clz32(imm);

	return imm < 32 ? GENMASK(31, imm) : 0;
}

/* The same knowledge with nothing twice: unknown bits are 0, and where one
 * bit of the sign is known all are, and none is called sign. */
static struct constprop_data
lightrec_constprop_normalize(const struct constprop_data *v)
{
	struct constprop_data d = *v;

	d.value &= d.known;

	if (d.sign & d.known) {
		if (d.value & d.sign)
			d.value |= d.sign;
		d.known |= d.sign;
		d.sign = 0;
	}

	return d;
}

/* rd = rs + d, or rs - d */
static void lightrec_propagate_sum(u32 rs, u32 rd, bool subtract,
				   const struct constprop_data *d,
				   struct constprop_data *v)
{
	struct constprop_data a = lightrec_constprop_normalize(&v[rs]);
	struct constprop_data b = lightrec_constprop_normalize(d);
	struct constprop_data result;
	u32 sum, low, high, unknown, sign;
	s64 min, max;

	sign = lightrec_get_sign_mask(&a) & lightrec_get_sign_mask(&b);

	/* The sums with every unknown bit 0 and with every one 1 differ where
	 * a carry can come from an unknown bit. The other bits are known,
	 * unless they are not in rs or d. */
	if (subtract) {
		sum = a.value - b.value;
		low = sum - ~b.known;
		high = sum + ~a.known;
		min = (s64)(s32)get_min_value(&a) - get_max_signed(&b);
		max = (s64)get_max_signed(&a) - (s32)get_min_value(&b);
	} else {
		sum = a.value + b.value;
		low = sum;
		high = sum + ~a.known + ~b.known;
		min = (s64)(s32)get_min_value(&a) + (s32)get_min_value(&b);
		max = (s64)get_max_signed(&a) + get_max_signed(&b);
	}
	unknown = (low ^ high) | ~a.known | ~b.known;
	result.value = sum & ~unknown;
	result.known = ~unknown;

	/* The upper bits that the smallest and the greatest sum have in
	 * common, every sum between them has. */
	if ((min >> 32) == (max >> 32)) {
		low = (u32)min;
		unknown = low ^ (u32)max;
		unknown = unknown ? 0xffffffff >> clz32(unknown) : 0;
		result.value |= low & ~unknown;
		result.known |= ~unknown;
	}

	/* A sum has one bit of sign less */
	result.sign = sign << 1 ? sign & (sign << 1) : 0;

	v[rd] = lightrec_constprop_normalize(&result);
}

static void lightrec_propagate_slt(u32 rs, u32 rd, bool is_signed,
				   const struct constprop_data *d,
				   struct constprop_data *v)
{
	unsigned int bit;

	if (is_signed && (v[rs].known & d->known
			  & (v[rs].value ^ d->value) & BIT(31))) {
		/* If doing a signed comparison and the two bits 31 are known
		 * to be opposite, we can deduce the value. */
		v[rd].value = v[rs].value >> 31;
		v[rd].known = 0xffffffff;
		v[rd].sign = 0;
		return;
	}

	for (bit = 32; bit > 0; bit--) {
		if (!(v[rs].known & d->known & BIT(bit - 1))) {
			/* One bit is unknown and we cannot figure out which
			 * value is smaller. We still know that the upper 31
			 * bits are zero. */
			v[rd].value = 0;
			v[rd].known = 0xfffffffe;
			v[rd].sign = 0;
			break;
		}

		/* The two bits are equal - continue to the next bit. */
		if (~(v[rs].value ^ d->value) & BIT(bit - 1))
			continue;

		/* The two bits aren't equal; we can therefore deduce which
		 * value is smaller. */
		v[rd].value = !(v[rs].value & BIT(bit - 1));
		v[rd].known = 0xffffffff;
		v[rd].sign = 0;
		break;
	}

	if (bit == 0) {
		/* rs == rt and all bits are known */
		v[rd].value = 0;
		v[rd].known = 0xffffffff;
		v[rd].sign = 0;
	}
}

void lightrec_consts_propagate(const struct block *block,
			       unsigned int idx,
			       struct constprop_data *v)
{
	const struct opcode *list = block->opcode_list;
	union code c;
	u32 imm, flags, link;

	if (idx == 0)
		return;

	/* Register $zero is always, well, zero */
	v[0].value = 0;
	v[0].sign = 0;
	v[0].known = 0xffffffff;

	if (op_flag_sync(list[idx].flags)) {
		memset(&v[1], 0, sizeof(*v) * 31);
		return;
	}

	flags = list[idx - 1].flags;

	if (idx > 1 && !op_flag_sync(flags)) {
		if (op_flag_no_ds(flags))
			c = list[idx - 1].c;
		else
			c = list[idx - 2].c;

		switch (c.i.op) {
		case OP_BNE:
			/* After a BNE $zero + delay slot, we know that the
			 * branch wasn't taken, and therefore the other register
			 * is zero. */
			if (c.i.rs == 0) {
				v[c.i.rt].value = 0;
				v[c.i.rt].sign = 0;
				v[c.i.rt].known = 0xffffffff;
			} else if (c.i.rt == 0) {
				v[c.i.rs].value = 0;
				v[c.i.rs].sign = 0;
				v[c.i.rs].known = 0xffffffff;
			}
			break;
		case OP_BLEZ:
			v[c.i.rs].value &= ~BIT(31);
			v[c.i.rs].known |= BIT(31);
			fallthrough;
		case OP_BEQ:
			/* TODO: handle non-zero? */
			break;
		case OP_REGIMM:
			/* The link has replaced the $ra that was tested */
			if (c.i.rs == 31 && opcode_writes_register(c, 31))
				break;

			switch (c.r.rt) {
			case OP_REGIMM_BLTZ:
			case OP_REGIMM_BLTZAL:
				v[c.i.rs].value &= ~BIT(31);
				v[c.i.rs].known |= BIT(31);
				break;
			case OP_REGIMM_BGEZ:
			case OP_REGIMM_BGEZAL:
				v[c.i.rs].value |= BIT(31);
				v[c.i.rs].known |= BIT(31);
				/* TODO: handle non-zero? */
				break;
			}
			break;
		default:
			break;
		}
	}

	if (op_flag_load_discard(flags))
		return;

	c = list[idx - 1].c;

	/* What a branch in the previous opcode links to: the address after its
	 * delay slot, which comes first in the list when they were swapped. */
	link = block->pc + ((idx + 1 - !!op_flag_no_ds(flags)) << 2);

	switch (c.i.op) {
	case OP_SPECIAL:
		switch (c.r.op) {
		case OP_SPECIAL_SLL:
			v[c.r.rd].value = v[c.r.rt].value << c.r.imm;
			v[c.r.rd].known = (v[c.r.rt].known << c.r.imm)
				| (BIT(c.r.imm) - 1);
			v[c.r.rd].sign = v[c.r.rt].sign << c.r.imm;
			break;

		case OP_SPECIAL_SRL:
			v[c.r.rd].value = v[c.r.rt].value >> c.r.imm;
			v[c.r.rd].known = (v[c.r.rt].known >> c.r.imm)
				| ~(0xffffffff >> c.r.imm);
			v[c.r.rd].sign = c.r.imm ? 0 : v[c.r.rt].sign;
			break;

		case OP_SPECIAL_SRA:
			v[c.r.rd].value = (s32)v[c.r.rt].value >> c.r.imm;
			v[c.r.rd].sign = (s32)(v[c.r.rt].sign
					       | (~v[c.r.rt].known & 0x80000000)) >> c.r.imm;
			v[c.r.rd].known = (s32)v[c.r.rt].known >> c.r.imm;
			break;

		case OP_SPECIAL_SLLV:
			if ((v[c.r.rs].known & 0x1f) == 0x1f) {
				imm = v[c.r.rs].value & 0x1f;
				v[c.r.rd].value = v[c.r.rt].value << imm;
				v[c.r.rd].known = (v[c.r.rt].known << imm)
					| (BIT(imm) - 1);
				v[c.r.rd].sign = v[c.r.rt].sign << imm;
			} else {
				v[c.r.rd].known = 0;
				v[c.r.rd].sign = 0;
			}
			break;

		case OP_SPECIAL_SRLV:
			if ((v[c.r.rs].known & 0x1f) == 0x1f) {
				imm = v[c.r.rs].value & 0x1f;
				v[c.r.rd].value = v[c.r.rt].value >> imm;
				v[c.r.rd].known = (v[c.r.rt].known >> imm)
					| ~(0xffffffff >> imm);
				v[c.r.rd].sign = imm ? 0 : v[c.r.rt].sign;
			} else {
				v[c.r.rd].known = 0;
				v[c.r.rd].sign = 0;
			}
			break;

		case OP_SPECIAL_SRAV:
			if ((v[c.r.rs].known & 0x1f) == 0x1f) {
				imm = v[c.r.rs].value & 0x1f;
				v[c.r.rd].value = (s32)v[c.r.rt].value >> imm;
				v[c.r.rd].sign = (s32)(v[c.r.rt].sign
						       | (~v[c.r.rt].known & 0x80000000)) >> imm;
				v[c.r.rd].known = (s32)v[c.r.rt].known >> imm;
			} else {
				v[c.r.rd].known = 0;
				v[c.r.rd].sign = 0;
			}
			break;

		case OP_SPECIAL_ADD:
		case OP_SPECIAL_ADDU:
			if (is_known_zero(v, c.r.rs))
				v[c.r.rd] = v[c.r.rt];
			else if (is_known_zero(v, c.r.rt))
				v[c.r.rd] = v[c.r.rs];
			else
				lightrec_propagate_sum(c.r.rs, c.r.rd, false,
						       &v[c.r.rt], v);
			break;

		case OP_SPECIAL_SUB:
		case OP_SPECIAL_SUBU:
			if (c.r.rs == c.r.rt) {
				v[c.r.rd].value = 0;
				v[c.r.rd].known = 0xffffffff;
				v[c.r.rd].sign = 0;
			} else {
				lightrec_propagate_sum(c.r.rs, c.r.rd, true,
						       &v[c.r.rt], v);
			}
			break;

		case OP_SPECIAL_AND:
			v[c.r.rd].known = (v[c.r.rt].known & v[c.r.rs].known)
				| (~v[c.r.rt].value & v[c.r.rt].known)
				| (~v[c.r.rs].value & v[c.r.rs].known);
			v[c.r.rd].value = v[c.r.rt].value & v[c.r.rs].value & v[c.r.rd].known;
			v[c.r.rd].sign = v[c.r.rt].sign & v[c.r.rs].sign;
			break;

		case OP_SPECIAL_OR:
			v[c.r.rd].known = (v[c.r.rt].known & v[c.r.rs].known)
				| (v[c.r.rt].value & v[c.r.rt].known)
				| (v[c.r.rs].value & v[c.r.rs].known);
			v[c.r.rd].value = (v[c.r.rt].value | v[c.r.rs].value) & v[c.r.rd].known;
			v[c.r.rd].sign = v[c.r.rt].sign & v[c.r.rs].sign;
			break;

		case OP_SPECIAL_XOR:
			v[c.r.rd].value = v[c.r.rt].value ^ v[c.r.rs].value;
			v[c.r.rd].known = v[c.r.rt].known & v[c.r.rs].known;
			v[c.r.rd].sign = v[c.r.rt].sign & v[c.r.rs].sign;
			break;

		case OP_SPECIAL_NOR:
			v[c.r.rd].known = (v[c.r.rt].known & v[c.r.rs].known)
				| (v[c.r.rt].value & v[c.r.rt].known)
				| (v[c.r.rs].value & v[c.r.rs].known);
			v[c.r.rd].value = ~(v[c.r.rt].value | v[c.r.rs].value) & v[c.r.rd].known;
			v[c.r.rd].sign = v[c.r.rt].sign & v[c.r.rs].sign;
			break;

		case OP_SPECIAL_SLT:
		case OP_SPECIAL_SLTU:
			lightrec_propagate_slt(c.r.rs, c.r.rd,
					       c.r.op ==  OP_SPECIAL_SLT,
					       &v[c.r.rt], v);
			break;

		case OP_SPECIAL_MULT:
		case OP_SPECIAL_MULTU:
		case OP_SPECIAL_DIV:
		case OP_SPECIAL_DIVU:
			if (OPT_FLAG_MULT_DIV && c.r.rd) {
				v[c.r.rd].known = 0;
				v[c.r.rd].sign = 0;
			}
			if (OPT_FLAG_MULT_DIV && c.r.imm) {
				v[c.r.imm].known = 0;
				v[c.r.imm].sign = 0;
			}
			break;

		case OP_SPECIAL_MFLO:
		case OP_SPECIAL_MFHI:
			v[c.r.rd].known = 0;
			v[c.r.rd].sign = 0;
			break;

		case OP_SPECIAL_JALR:
			v[c.r.rd].known = 0xffffffff;
			v[c.r.rd].sign = 0;
			v[c.r.rd].value = link;
			break;

		default:
			break;
		}
		break;

	case OP_META_MULT2:
	case OP_META_MULTU2:
		if (OPT_FLAG_MULT_DIV && c.r.rd) {
			if (c.r.op < 32) {
				v[c.r.rd].value = v[c.r.rs].value << c.r.op;
				v[c.r.rd].known = (v[c.r.rs].known << c.r.op)
					| (BIT(c.r.op) - 1);
				v[c.r.rd].sign = v[c.r.rs].sign << c.r.op;
			} else {
				v[c.r.rd].value = 0;
				v[c.r.rd].known = 0xffffffff;
				v[c.r.rd].sign = 0;
			}
		}

		if (OPT_FLAG_MULT_DIV && c.r.imm) {
			if (c.r.op >= 32) {
				v[c.r.imm].value = v[c.r.rs].value << (c.r.op - 32);
				v[c.r.imm].known = (v[c.r.rs].known << (c.r.op - 32))
					| (BIT(c.r.op - 32) - 1);
				v[c.r.imm].sign = v[c.r.rs].sign << (c.r.op - 32);
			} else if (c.i.op == OP_META_MULT2) {
				v[c.r.imm].value = (s32)v[c.r.rs].value >> (32 - c.r.op);
				v[c.r.imm].known = (s32)v[c.r.rs].known >> (32 - c.r.op);
				v[c.r.imm].sign = (s32)v[c.r.rs].sign >> (32 - c.r.op);
			} else {
				v[c.r.imm].value = v[c.r.rs].value >> (32 - c.r.op);
				v[c.r.imm].known = v[c.r.rs].known >> (32 - c.r.op);
				v[c.r.imm].sign = v[c.r.rs].sign >> (32 - c.r.op);
			}
		}
		break;

	case OP_REGIMM:
		/* $ra is written whether the branch is taken or not */
		if (c.r.rt == OP_REGIMM_BLTZAL || c.r.rt == OP_REGIMM_BGEZAL) {
			v[31].known = 0xffffffff;
			v[31].sign = 0;
			v[31].value = link;
		}
		break;

	case OP_ADDI:
	case OP_ADDIU:
		if (c.i.imm) {
			struct constprop_data d = {
				.value = (s32)(s16)c.i.imm,
				.known = 0xffffffff,
				.sign = 0,
			};

			lightrec_propagate_sum(c.i.rs, c.i.rt, false, &d, v);
		} else {
			/* immediate is zero - that's just a register copy. */
			v[c.i.rt] = v[c.i.rs];
		}
		break;

	case OP_SLTI:
	case OP_SLTIU:
		{
			struct constprop_data d = {
				.value = (s32)(s16)c.i.imm,
				.known = 0xffffffff,
				.sign = 0,
			};

			lightrec_propagate_slt(c.i.rs, c.i.rt,
					       c.i.op == OP_SLTI, &d, v);
		}
		break;

	case OP_ANDI:
		v[c.i.rt].value = v[c.i.rs].value & c.i.imm;
		v[c.i.rt].known = v[c.i.rs].known | ~c.i.imm;
		v[c.i.rt].sign = 0;
		break;

	case OP_ORI:
		v[c.i.rt].value = v[c.i.rs].value | c.i.imm;
		v[c.i.rt].known = v[c.i.rs].known | c.i.imm;
		v[c.i.rt].sign = (v[c.i.rs].sign & 0xffff) ? 0xffff0000 : v[c.i.rs].sign;
		break;

	case OP_XORI:
		v[c.i.rt].value = v[c.i.rs].value ^ c.i.imm;
		v[c.i.rt].known = v[c.i.rs].known;
		v[c.i.rt].sign = (v[c.i.rs].sign & 0xffff) ? 0xffff0000 : v[c.i.rs].sign;
		break;

	case OP_LUI:
		v[c.i.rt].value = c.i.imm << 16;
		v[c.i.rt].known = 0xffffffff;
		v[c.i.rt].sign = 0;
		break;

	case OP_CP0:
		switch (c.r.rs) {
		case OP_CP0_MFC0:
		case OP_CP0_CFC0:
			v[c.r.rt].known = 0;
			v[c.r.rt].sign = 0;
			break;
		default:
			break;
		}
		break;

	case OP_CP2:
		if (c.r.op == OP_CP2_BASIC) {
			switch (c.r.rs) {
			case OP_CP2_BASIC_MFC2:
				switch (c.r.rd) {
				case 1:
				case 3:
				case 5:
				case 8:
				case 9:
				case 10:
				case 11:
					/* Signed 16-bit */
					v[c.r.rt].known = 0;
					v[c.r.rt].sign = 0xffff8000;
					break;
				case 7:
				case 16:
				case 17:
				case 18:
				case 19:
					/* Unsigned 16-bit */
					v[c.r.rt].value = 0;
					v[c.r.rt].known = 0xffff0000;
					v[c.r.rt].sign = 0;
					break;
				default:
					/* 32-bit */
					v[c.r.rt].known = 0;
					v[c.r.rt].sign = 0;
					break;
				}
				break;
			case OP_CP2_BASIC_CFC2:
				switch (c.r.rd) {
				case 4:
				case 12:
				case 20:
				case 26:
				case 27:
				case 29:
				case 30:
					/* Signed 16-bit */
					v[c.r.rt].known = 0;
					v[c.r.rt].sign = 0xffff8000;
					break;
				default:
					/* 32-bit */
					v[c.r.rt].known = 0;
					v[c.r.rt].sign = 0;
					break;
				}
				break;
			}
		}
		break;
	case OP_LB:
		v[c.i.rt].known = 0;
		v[c.i.rt].sign = 0xffffff80;
		break;
	case OP_LH:
		v[c.i.rt].known = 0;
		v[c.i.rt].sign = 0xffff8000;
		break;
	case OP_LBU:
		v[c.i.rt].value = 0;
		v[c.i.rt].known = 0xffffff00;
		v[c.i.rt].sign = 0;
		break;
	case OP_LHU:
		v[c.i.rt].value = 0;
		v[c.i.rt].known = 0xffff0000;
		v[c.i.rt].sign = 0;
		break;
	case OP_LWL:
	case OP_LWR:
		/* LWL/LWR don't write the full register if the address is
		 * unaligned, so we only need to know the low 2 bits. The
		 * top bits come from elsewhere than the rest: they say
		 * nothing about the sign. */
		if ((v[c.i.rs].known & 0x3) == 0x3) {
			imm = ((v[c.i.rs].value + c.i.imm) & 0x3) * 8;

			if (c.i.op == OP_LWL)
				imm = BIT(24 - imm) - 1;
			else
				imm = imm ? GENMASK(31, 32 - imm) : 0;

			v[c.i.rt].sign = 0;
			v[c.i.rt].known &= imm;
			break;
		}
		fallthrough;
	case OP_LW:
	case OP_META_LWU:
		v[c.i.rt].known = 0;
		v[c.i.rt].sign = 0;
		break;
	case OP_META:
		switch (c.m.op) {
		case OP_META_MOV:
			v[c.m.rd] = v[c.m.rs];
			break;

		case OP_META_EXTC:
			v[c.m.rd].value = (s32)(s8)v[c.m.rs].value;
			if (v[c.m.rs].known & BIT(7)) {
				v[c.m.rd].known = v[c.m.rs].known | 0xffffff00;
				v[c.m.rd].sign = 0;
			} else {
				v[c.m.rd].known = v[c.m.rs].known & 0x7f;
				v[c.m.rd].sign = 0xffffff80;
			}
			break;

		case OP_META_EXTS:
			v[c.m.rd].value = (s32)(s16)v[c.m.rs].value;
			if (v[c.m.rs].known & BIT(15)) {
				v[c.m.rd].known = v[c.m.rs].known | 0xffff0000;
				v[c.m.rd].sign = 0;
			} else {
				v[c.m.rd].known = v[c.m.rs].known & 0x7fff;
				v[c.m.rd].sign = 0xffff8000;
			}
			break;

		case OP_META_COM:
			v[c.m.rd].known = v[c.m.rs].known;
			v[c.m.rd].value = ~v[c.m.rs].value;
			v[c.m.rd].sign = v[c.m.rs].sign;
			break;
		default:
			break;
		}
		break;
	case OP_JAL:
		v[31].known = 0xffffffff;
		v[31].sign = 0;
		v[31].value = link;
		break;

	default:
		break;
	}

	/* Reset register 0 which may have been used as a target */
	v[0].value = 0;
	v[0].sign = 0;
	v[0].known = 0xffffffff;
}

enum psx_map
lightrec_get_constprop_map(const struct lightrec_state *state,
			   const struct constprop_data *v, u8 reg, s16 imm)
{
	const struct lightrec_mem_map *map;
	unsigned int i;
	u32 min, max;

	min = get_min_value(&v[reg]) + imm;
	max = get_max_value(&v[reg]) + imm;

	/* Handle the case where max + imm overflows */
	if ((min & 0xe0000000) != (max & 0xe0000000))
		return PSX_MAP_UNKNOWN;

	pr_debug("Min: "X32_FMT" max: "X32_FMT" Known: "X32_FMT" Sign: "X32_FMT"\n",
		 min, max, v[reg].known, v[reg].sign);

	min = kunseg(min);
	max = kunseg(max);

	for (i = 0; i < state->nb_maps; i++) {
		map = &state->maps[i];

		if (min >= map->pc && min < map->pc + map->length
		    && max >= map->pc && max < map->pc + map->length)
			return (enum psx_map) i;
	}

	return PSX_MAP_UNKNOWN;
}
