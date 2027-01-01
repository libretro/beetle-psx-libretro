#include <string.h>
#include <math.h>
#include <float.h>

#include "pgxp_cpu.h"
#include "pgxp_value.h"
#include "pgxp_mem.h"
#include "pgxp_state.h"
#include "pgxp_plain.h"


#include "limits.h"


/* CPU registers */
PGXP_value CPU_reg_mem[34];
/*PGXP_value CPU_Hi, CPU_Lo; */
PGXP_value CP0_reg_mem[32];

PGXP_value* CPU_reg = CPU_reg_mem;
PGXP_value* CP0_reg = CP0_reg_mem;

/* (the interpreter's plain loads and stores: pgxp_plain.h) */
PGXP_value pgxp_pending_load;
uint32_t pgxp_pending_load_reg;
/* Lightrec may execute the first instruction of a branch target before
 * publishing a load. Keep its saved and deferred shadows with that owner. */
static PGXP_value saved_load[32], deferred_load[32];
static uint32_t deferred_load_mask;

/* Instruction register decoding */
#define op(_instr)		(_instr >> 26)			/* The op part of the instruction register */
#define func(_instr)	((_instr) & 0x3F)		/* The funct part of the instruction register */
#define sa(_instr)		((_instr >>  6) & 0x1F) /* The sa part of the instruction register */
#define rd(_instr)		((_instr >> 11) & 0x1F)	/* The rd part of the instruction register */
#define rt(_instr)		((_instr >> 16) & 0x1F)	/* The rt part of the instruction register */
#define rs(_instr)		((_instr >> 21) & 0x1F)	/* The rs part of the instruction register */
#define imm(_instr)		(_instr & 0xFFFF)		/* The immediate part of the instruction register */

void PGXP_InitCPU()
{
	memset(CPU_reg_mem, 0, sizeof(CPU_reg_mem));
	memset(CP0_reg_mem, 0, sizeof(CP0_reg_mem));
	CPU_reg[0] = PGXP_value_zero;
	pgxp_pending_load_reg = 0;
	deferred_load_mask = 0;
}

void PGXP_CPU_SaveLoad(uint32_t reg)
{
	if (reg != 0 && reg < 32)
		saved_load[reg] = CPU_reg[reg];
}

void PGXP_CPU_DeferLoad(uint32_t reg, int discard)
{
	if (reg != 0 && reg < 32)
	{
		if (!discard)
		{
			deferred_load[reg] = CPU_reg[reg];
			deferred_load_mask |= 1u << reg;
		}
		CPU_reg[reg] = saved_load[reg];
	}
}

void PGXP_CPU_FinishLoad(uint32_t reg, uint32_t value, int commit)
{
	if (reg != 0 && reg < 32)
	{
		if (commit)
		{
			if (deferred_load_mask & (1u << reg))
			{
				Validate(&deferred_load[reg], value);
				CPU_reg[reg] = deferred_load[reg];
			}
			else
				SetValue(&CPU_reg[reg], value);
		}
		deferred_load_mask &= ~(1u << reg);
	}
}

PGXP_value *PGXP_CPU_PendingLoad(uint32_t instr)
{
	pgxp_pending_load_reg = rt(instr);
	return &pgxp_pending_load;
}

static void LoadPartialWord(PGXP_value *dest, uint32_t value,
		uint32_t addr, int whole_word)
{
	if (whole_word)
		ValidateAndCopyMem(dest, addr, value);
	else
	{
		/* Merged register bytes do not validate the memory owner. Without
		 * a whole-word identity, retain only the native coordinate value. */
		PGXP_fields whole = {0};
		whole.x     = (float)(int16_t)value;
		whole.y     = (float)(int16_t)(value >> 16);
		whole.flags = VALID_01;
		whole.value = value;
		PGXP_Put(dest, whole);
		return;
	}
	PGXP_CPU_ValidateColor(dest);
}

void PGXP_CPU_LoadDelayed(uint32_t instr, uint32_t value, uint32_t addr)
{
	PGXP_value *dest = PGXP_CPU_PendingLoad(instr);
	switch (op(instr))
	{
	case 0x20: case 0x24:
		SetValue(dest, value);
		dest->flags = 0;
		break;
	case 0x21: case 0x25:
		ValidateAndCopyMem16(dest, addr, value, op(instr) == 0x21);
		break;
	case 0x22: case 0x26:
		LoadPartialWord(dest, value, addr,
			(addr & 3) == (op(instr) == 0x22 ? 3 : 0));
		break;
	default:
		ValidateAndCopyMem(dest, addr, value);
		break;
	}
	PGXP_CPU_ValidateColor(dest);
}

void PGXP_CPU_CommitLoad(uint32_t reg, uint32_t value, uint32_t written)
{
	const uint32_t flags   = pgxp_pending_load.flags;
	const uint32_t pending = pgxp_pending_load_reg;

	pgxp_pending_load_reg = 0;
	/* The caller supplies the register actually written by this instruction;
	 * a faulting arithmetic instruction has no destination. */
	if (reg == 0 || reg >= 32 || reg == written)
		return;
	if (pending != reg)
		SetValue(&CPU_reg[reg], value);
	else if (!(flags & ~(uint32_t)VALID_1) && !(PGXP_GetModes() & PGXP_MODE_CPU)
			&& (!flags || pgxp_pending_load.value == value))
	{
		/* What pgxp_plain.h's loads give: the other fields say nothing */
		PGXP_value *dest = &CPU_reg[reg];
		dest->flags = flags;
		dest->count = pgxp_pending_load.count;
		if (flags)
		{
			dest->y     = pgxp_pending_load.y;
			dest->value = value;
		}
	}
	else
	{
		Validate(&pgxp_pending_load, value);
		CPU_reg[reg] = pgxp_pending_load;
	}
}

/* invalidate register (invalid 8 bit read) */
void InvalidLoad(uint32_t addr, uint32_t code, uint32_t value)
{
	uint32_t reg = ((code >> 16) & 0x1F); /* The rt part of the instruction register */
	const PGXP_value* pD;
	PGXP_fields p = {0};

	if (reg == 0)
		return;
	if (!(PGXP_GetModes() & PGXP_MODE_CPU))
	{
		/* (nothing but the flags is looked at: pgxp_mem.c) */
		CPU_reg[reg].flags = 0;
		CPU_reg[reg].count = 0;
		return;
	}

	p.x = p.y = -1337; /* default values */

					   /*p.valid = 0;
					    *p.count = value; */
	pD = ReadMem(addr);

	if (pD)
		p = PGXP_Get(pD);
	else
		p.count = value;

	p.flags = 0;

	/* invalidate register */
	PGXP_Put(&CPU_reg[reg], p);
}

/* invalidate memory address (invalid 8 bit write) */
void InvalidStore(uint32_t addr, uint32_t code, uint32_t value)
{
	uint32_t reg = ((code >> 16) & 0x1F); /* The rt part of the instruction register */
	PGXP_value* dest;
	if (PGXP_MemIsPlain(addr))
		return;
	dest = PGXP_GetMemForWrite(addr);
	if (dest)
	{
		/* Retire in place. The remaining bytes are unchanged, including
		 * the native halves needed by a later partial merge. */
		dest->flags = 0;
		dest->count = (reg * 1000) + value;
	}
}

#if FLT_RADIX == 2 && FLT_MANT_DIG == 24 && \
      defined(__FLT_EVAL_METHOD__) && __FLT_EVAL_METHOD__ == 0
/* At magnitude 2^39, float spacing reaches 65536, so every
 * finite value outside this range wraps to zero. Nonfinite values
 * also produce zero in f16Sign. Inside it, the power-of-two scale
 * is exact and the conversion fits in int64_t. */
static inline float AddWrapLow(float value)
{
	uint32_t u;
	int32_t s;

	if (!(fabsf(value) < 549755813888.0f))
		return 0.0f;

	u = (uint32_t)(int64_t)(value * 65536.0f);
	memcpy(&s, &u, sizeof(s));
	return (float)s * (1.0f / 65536.0f);
}
#else
/* Keep the original call-site evaluation for excess-precision targets. */
#define AddWrapLow(value) f16Sign(value)
#endif

/* ============================================================
 * Arithmetic with immediate value
 * ============================================================ */

/* A tagged short SLL result can gain bits in its vacated low field
 * (clip flags). Apply the native change when it stays in that field,
 * wrapping in double before rounding the packed low half. */
static int PGXP_CPU_ShiftFieldAdd(PGXP_value *dest, const PGXP_value *source,
      uint32_t base, uint32_t result)
{
	uint32_t scale = 1u << (source->flags >> PGXP_XY_SHIFT_BITS);
	uint32_t delta = result - base;
	double low;
	float y = source->y;

	if (delta >= scale || (base & (scale - 1)) + delta >= scale)
		return 0;
	low = f16Unsign(source->x) + delta;
	PGXP_PutAs(dest, source, result);
	dest->x = f16Sign(low);
	dest->y = f16Sign(y + f16Overflow(low));
	return 1;
}

void PGXP_CPU_ADDI(uint32_t instr, uint32_t rtVal, uint32_t rsVal)
{
	/* Rt = Rs + Imm (signed) */
	psx_value tempImm;
	PGXP_value *source;
	PGXP_value *dest;
	PGXP_fields ret;
	float of;

	if (rt(instr) == 0)
		return;

	source = &CPU_reg[rs(instr)];
	dest = &CPU_reg[rt(instr)];
	Validate(source, rsVal);
	if (imm(instr) == 0)
	{
		PGXP_PutAs(dest, source, rtVal);
		return;
	}
	tempImm.d = imm(instr);
	tempImm.sd = (int32_t)(int16_t)tempImm.w.l;	/* sign extend low 16 -> 32 */

	if ((source->flags & PGXP_XY_SHIFT_MASK) &&
	    PGXP_CPU_ShiftFieldAdd(dest, source, rsVal, rtVal))
		return;

	ret = PGXP_Get(source);
	ret.value = rtVal;
	ret.x = f16Unsign(ret.x);
	ret.x += tempImm.w.l;

	/* carry on over/underflow */
	of = (ret.x >= (float)USHRT_MAX + 1.f) ? 1.f : (ret.x < 0) ? -1.f : 0.f;
	ret.x = AddWrapLow(ret.x);
	ret.y += tempImm.sw.h + of;

	/* truncate on overflow/underflow */
	ret.y += (ret.y >= (float)SHRT_MAX + 1.f) ? -(USHRT_MAX + 1) : (ret.y < SHRT_MIN) ? USHRT_MAX + 1 : 0.f;

	ret.flags &= ~PGXP_VALUE_TAGS;
	PGXP_Put(dest, ret);
}

void PGXP_CPU_ADDIU(uint32_t instr, uint32_t rtVal, uint32_t rsVal)
{
	/* Rt = Rs + Imm (signed) (unsafe?) */
	PGXP_CPU_ADDI(instr, rtVal, rsVal);
}

void PGXP_CPU_ANDI(uint32_t instr, uint32_t rtVal, uint32_t rsVal)
{
	/* Rt = Rs & Imm */
	psx_value vRt;
	PGXP_fields ret;

	if (rt(instr) == 0)
		return;

	Validate(&CPU_reg[rs(instr)], rsVal);
	ret = PGXP_Get(&CPU_reg[rs(instr)]);

	vRt.d = rtVal;

	ret.y = 0.f;	/* remove upper 16-bits */

	switch (imm(instr))
	{
	case 0:
		/* if 0 then x == 0 */
		ret.x = 0.f;
		break;
	case 0xFFFF:
		/* if saturated then x == x */
		break;
	default:
		/* otherwise x is low precision value */
		ret.x = vRt.sw.l;
		ret.flags |= VALID_0;
	}

	ret.flags |= VALID_1;

	ret.flags &= ~PGXP_VALUE_TAGS;
	ret.value = rtVal;
	PGXP_Put(&CPU_reg[rt(instr)], ret);
}

void PGXP_CPU_ORI(uint32_t instr, uint32_t rtVal, uint32_t rsVal)
{
	/* Rt = Rs | Imm */
	psx_value vRt;
	PGXP_fields ret;

	if (rt(instr) == 0)
		return;

	Validate(&CPU_reg[rs(instr)], rsVal);

	/* Clip flags ORed into a tagged position's vacated field. */
	if (imm(instr) != 0 && (CPU_reg[rs(instr)].flags & PGXP_XY_SHIFT_MASK) &&
	    PGXP_CPU_ShiftFieldAdd(&CPU_reg[rt(instr)], &CPU_reg[rs(instr)],
			rsVal, rtVal))
		return;
	ret = PGXP_Get(&CPU_reg[rs(instr)]);

	vRt.d = rtVal;

	switch (imm(instr))
	{
	case 0:
		/* if 0 then x == x */
		break;
	default:
		/* otherwise x is low precision value */
		ret.x = vRt.sw.l;
		ret.flags |= VALID_0;
	}

	ret.value = rtVal;
	/* The guest ORs clip flags into the shifted depth. The paired store
	 * checks the native payload before using it. */
	if (imm(instr) != 0)
		ret.flags &= ~(PGXP_COLOR | PGXP_XY_SHIFT_MASK);
	PGXP_Put(&CPU_reg[rt(instr)], ret);
}

void PGXP_CPU_XORI(uint32_t instr, uint32_t rtVal, uint32_t rsVal)
{
	/* Rt = Rs ^ Imm */
	psx_value vRt;
	PGXP_fields ret;

	if (rt(instr) == 0)
		return;

	Validate(&CPU_reg[rs(instr)], rsVal);
	ret = PGXP_Get(&CPU_reg[rs(instr)]);

	vRt.d = rtVal;

	switch (imm(instr))
	{
	case 0:
		/* if 0 then x == x */
		break;
	default:
		/* otherwise x is low precision value */
		ret.x = vRt.sw.l;
		ret.flags |= VALID_0;
	}

	ret.value = rtVal;
	if (imm(instr) != 0)
		ret.flags &= ~PGXP_VALUE_TAGS;
	PGXP_Put(&CPU_reg[rt(instr)], ret);
}

/* Comparisons have architectural Boolean results, not interpolated
 * coordinates. Unrelated input fractions cannot change that result or
 * provide a depth for it. */
static void PGXP_CPU_SetBoolean(uint32_t reg, uint32_t value)
{
	if (reg != 0)
	{
		PGXP_fields ret = {0};
		ret.x = (float)value;
		ret.flags = VALID_01;
		ret.value = value;
		PGXP_Put(&CPU_reg[reg], ret);
	}
}

void PGXP_CPU_SLTI(uint32_t instr, uint32_t rtVal, uint32_t rsVal)
{
	PGXP_CPU_SetBoolean(rt(instr), rtVal);
}

void PGXP_CPU_SLTIU(uint32_t instr, uint32_t rtVal, uint32_t rsVal)
{
	PGXP_CPU_SetBoolean(rt(instr), rtVal);
}

/* ============================================================
 * Load Upper
 * ============================================================ */
void PGXP_CPU_LUI(uint32_t instr, uint32_t rtVal)
{
	/*Rt = Imm << 16 */
	PGXP_fields ret = {0};
	if (rt(instr) == 0)
		return;

	ret.y = (float)(int16_t)imm(instr);
	ret.flags = VALID_01;
	ret.tail = PGXP_HALF_HIGH;
	ret.value = rtVal;
	PGXP_Put(&CPU_reg[rt(instr)], ret);
}

/* ============================================================
 * Register Arithmetic
 * ============================================================ */

void PGXP_CPU_ADD(uint32_t instr, uint32_t rdVal, uint32_t rsVal, uint32_t rtVal)
{
	/* Rd = Rs + Rt (signed) */
	unsigned left_reg = rs(instr);
	unsigned right_reg = rt(instr);
	PGXP_value *left;
	PGXP_value *right;
	PGXP_value *dest;
	PGXP_fields ret, other;
	int left_valid;
	int right_valid;
	float of;

	if (rd(instr) == 0)
		return;

	left = &CPU_reg[left_reg];
	right = &CPU_reg[right_reg];
	dest = &CPU_reg[rd(instr)];
	Validate(left, rsVal);
	Validate(right, rtVal);

	/* Addition with the architectural zero register is an exact identity.
	 * Preserve the complete other operand shadow instead of blending. */
	if (!right_reg)
	{
		PGXP_PutAs(dest, left, rdVal);
		return;
	}
	if (!left_reg)
	{
		PGXP_PutAs(dest, right, rdVal);
		return;
	}

	left_valid = (left->flags & VALID_01) == VALID_01;
	right_valid = (right->flags & VALID_01) == VALID_01;
	if (left_valid != right_valid)
	{
		/* Only the invalid operand can change. Aliased sources
		 * always have the same validity after both validations. */
		if (left_valid)
			MakeValidIfNeeded(right, rtVal);
		else
			MakeValidIfNeeded(left, rsVal);
	}

	ret = PGXP_Get(left);
	other = PGXP_Get(right);

	ret.x = f16Unsign(ret.x);
	ret.x += f16Unsign(other.x);

	/* carry on over/underflow */
	of = (ret.x >= (float)USHRT_MAX + 1.f) ? 1.f : (ret.x < 0) ? -1.f : 0.f;
	ret.x = AddWrapLow(ret.x);
	ret.y += other.y + of;

	/* truncate on overflow/underflow */
	ret.y += (ret.y >= (float)SHRT_MAX + 1.f) ? -(USHRT_MAX + 1) : (ret.y < SHRT_MIN) ? USHRT_MAX + 1 : 0.f;

	/* TODO: decide which "z/w" component to use */

	ret.flags &= other.flags | ~PGXP_FLAGS_01;
	ret.tail |= other.tail;

	ret.value = rdVal;

	ret.flags &= ~PGXP_VALUE_TAGS;
	PGXP_Put(dest, ret);
}

void PGXP_CPU_ADDU(uint32_t instr, uint32_t rdVal, uint32_t rsVal, uint32_t rtVal)
{
	/* Rd = Rs + Rt (signed) (unsafe?) */
	PGXP_CPU_ADD(instr, rdVal, rsVal, rtVal);
}

void PGXP_CPU_ADDU_Identity(uint32_t instr, uint32_t rdVal, uint32_t rsVal)
{
	unsigned dest = rd(instr);
	unsigned source = rs(instr);

	/* This transport is intentionally limited to the architectural
	 * `addu rd, rs, $zero` form established by device instrumentation. */
	if (rt(instr) != 0 || dest == 0 || dest == source)
		return;
	if (source == 0)
	{
		CPU_reg[dest] = PGXP_value_zero;
		SetValue(&CPU_reg[dest], rdVal);
		return;
	}

	Validate(&CPU_reg[source], rsVal);
	PGXP_PutAs(&CPU_reg[dest], &CPU_reg[source], rdVal);
}

void PGXP_CPU_SUB(uint32_t instr, uint32_t rdVal, uint32_t rsVal, uint32_t rtVal)
{
	/* Rd = Rs - Rt (signed) */
	PGXP_fields ret, other;
	float of;

	if (rd(instr) == 0)
		return;

	Validate(&CPU_reg[rs(instr)], rsVal);
	Validate(&CPU_reg[rt(instr)], rtVal);

	if (rt(instr) == 0)
	{
		PGXP_PutAs(&CPU_reg[rd(instr)], &CPU_reg[rs(instr)], rdVal);
		return;
	}

	/* iCB: Only require one valid input */
	if (((CPU_reg[rt(instr)].flags & VALID_01) != VALID_01) != ((CPU_reg[rs(instr)].flags & VALID_01) != VALID_01))
	{
		MakeValid(&CPU_reg[rs(instr)], rsVal);
		MakeValid(&CPU_reg[rt(instr)], rtVal);
	}

	ret = PGXP_Get(&CPU_reg[rs(instr)]);
	other = PGXP_Get(&CPU_reg[rt(instr)]);

	ret.x = f16Unsign(ret.x);
	ret.x -= f16Unsign(other.x);

	/* carry on over/underflow */
	of = (ret.x >= (float)USHRT_MAX + 1.f) ? 1.f : (ret.x < 0) ? -1.f : 0.f;
	ret.x = AddWrapLow(ret.x);
	ret.y -= other.y - of;

	/* truncate on overflow/underflow */
	ret.y += (ret.y >= (float)SHRT_MAX + 1.f) ? -(USHRT_MAX + 1) : (ret.y < SHRT_MIN) ? USHRT_MAX + 1 : 0.f;

	ret.flags &= other.flags | ~PGXP_FLAGS_01;
	ret.tail |= other.tail;

	ret.value = rdVal;

	ret.flags &= ~PGXP_VALUE_TAGS;
	PGXP_Put(&CPU_reg[rd(instr)], ret);
}

void PGXP_CPU_SUBU(uint32_t instr, uint32_t rdVal, uint32_t rsVal, uint32_t rtVal)
{
	/* Rd = Rs - Rt (signed) (unsafe?) */
	PGXP_CPU_SUB(instr, rdVal, rsVal, rtVal);
}

static void PGXP_CPU_Bitwise(uint32_t instr, uint32_t rdVal, uint32_t rsVal, uint32_t rtVal)
{
	psx_value vald, vals, valt;
	PGXP_fields ret, left, right;

	if (rd(instr) == 0)
		return;

	Validate(&CPU_reg[rs(instr)], rsVal);
	Validate(&CPU_reg[rt(instr)], rtVal);

	/* Command-byte masks can transport RGB without changing its payload.
	 * Use the input mask, not a coincidentally unchanged saturated result.
	 * Two distinct RGB sources do not establish an integer identity. */
	if ((CPU_reg[rs(instr)].flags | CPU_reg[rt(instr)].flags) & PGXP_COLOR)
	{
		const PGXP_value *color = NULL;
		unsigned function = instr & 0x3f;
		if (rs(instr) == rt(instr) && (function == 0x24 || function == 0x25))
			color = &CPU_reg[rs(instr)];
		else if (function != 0x27)
		{
			uint32_t neutral = function == 0x24 ? 0x00ffffff : 0;
			if ((CPU_reg[rs(instr)].flags & PGXP_COLOR) &&
				!(CPU_reg[rt(instr)].flags & PGXP_COLOR) && (rtVal & 0x00ffffff) == neutral)
				color = &CPU_reg[rs(instr)];
			else if ((CPU_reg[rt(instr)].flags & PGXP_COLOR) &&
				!(CPU_reg[rs(instr)].flags & PGXP_COLOR) && (rsVal & 0x00ffffff) == neutral)
				color = &CPU_reg[rt(instr)];
		}
		if (color)
		{
			PGXP_PutAs(&CPU_reg[rd(instr)], color, rdVal);
			return;
		}
	}

	/* iCB: Only require one valid input */
	if (((CPU_reg[rt(instr)].flags & VALID_01) != VALID_01) != ((CPU_reg[rs(instr)].flags & VALID_01) != VALID_01))
	{
		MakeValid(&CPU_reg[rs(instr)], rsVal);
		MakeValid(&CPU_reg[rt(instr)], rtVal);
	}

	left   = PGXP_Get(&CPU_reg[rs(instr)]);
	right  = PGXP_Get(&CPU_reg[rt(instr)]);
	vald.d = rdVal;
	vals.d = rsVal;
	valt.d = rtVal;

	/* Each half that is an operand's is that operand's, precise or not */
	if (vald.w.l == 0)
	{
		ret.x     = 0.f;
		ret.flags = VALID_0;
		ret.tail  = PGXP_HALF_LOW;
	}
	else if (vald.w.l == vals.w.l || vald.w.l == valt.w.l)
	{
		const PGXP_fields *half = vald.w.l == vals.w.l ? &left : &right;
		ret.x     = half->x;
		ret.flags = half->flags & PGXP_FLAGS_0;
		ret.tail  = half->tail & PGXP_TAIL_LOW;
	}
	else
	{
		ret.x     = (float)vald.sw.l;
		ret.flags = VALID_0;
		ret.tail  = 0;
	}

	if (vald.w.h == 0)
	{
		ret.y      = 0.f;
		ret.flags |= VALID_1;
		ret.tail  |= PGXP_HALF_HIGH;
	}
	else if (vald.w.h == vals.w.h || vald.w.h == valt.w.h)
	{
		const PGXP_fields *half = vald.w.h == vals.w.h ? &left : &right;
		ret.y      = half->y;
		ret.flags |= half->flags & VALID_1;
		ret.tail  |= half->tail & PGXP_TAIL_HIGH;
	}
	else
	{
		ret.y      = (float)vald.sw.h;
		ret.flags |= VALID_1;
	}

	/* Get a valid W */
	ret.z = 0.f;
	if (left.flags & VALID_2)
	{
		ret.z      = left.z;
		ret.flags |= left.flags & PGXP_FLAGS_2;
	}
	else if (right.flags & VALID_2)
	{
		ret.z      = right.z;
		ret.flags |= right.flags & PGXP_FLAGS_2;
	}

	ret.count = 0;
	ret.value = rdVal;
	PGXP_Put(&CPU_reg[rd(instr)], ret);
}

void PGXP_CPU_AND(uint32_t instr, uint32_t rdVal, uint32_t rsVal, uint32_t rtVal)
{
	PGXP_CPU_Bitwise((instr & ~0x3fu) | 0x24, rdVal, rsVal, rtVal);
}

void PGXP_CPU_OR(uint32_t instr, uint32_t rdVal, uint32_t rsVal, uint32_t rtVal)
{
	/* Rd = Rs | Rt */
	if (rs(instr) == 0 || rt(instr) == 0)
	{
		PGXP_CPU_ADD(instr, rdVal, rsVal, rtVal);
		return;
	}
	PGXP_CPU_Bitwise((instr & ~0x3fu) | 0x25, rdVal, rsVal, rtVal);
}

void PGXP_CPU_XOR(uint32_t instr, uint32_t rdVal, uint32_t rsVal, uint32_t rtVal)
{
	/* Rd = Rs ^ Rt */
	if (rs(instr) == 0 || rt(instr) == 0)
	{
		PGXP_CPU_ADD(instr, rdVal, rsVal, rtVal);
		return;
	}
	PGXP_CPU_Bitwise((instr & ~0x3fu) | 0x26, rdVal, rsVal, rtVal);
}

void PGXP_CPU_NOR(uint32_t instr, uint32_t rdVal, uint32_t rsVal, uint32_t rtVal)
{
	/* Rd = Rs NOR Rt */
	PGXP_CPU_Bitwise((instr & ~0x3fu) | 0x27, rdVal, rsVal, rtVal);
}

void PGXP_CPU_SLT(uint32_t instr, uint32_t rdVal, uint32_t rsVal, uint32_t rtVal)
{
	PGXP_CPU_SetBoolean(rd(instr), rdVal);
}

void PGXP_CPU_SLTU(uint32_t instr, uint32_t rdVal, uint32_t rsVal, uint32_t rtVal)
{
	PGXP_CPU_SetBoolean(rd(instr), rdVal);
}

/* ============================================================
 * Register mult/div
 * ============================================================ */

void PGXP_CPU_MULT(uint32_t instr, uint32_t hiVal, uint32_t loVal, uint32_t rsVal, uint32_t rtVal)
{
	/* Hi/Lo = Rs * Rt (signed) */
	double xx, xy, yx, yy;
	double lx = 0, ly = 0, hx = 0, hy = 0;
	PGXP_fields ret;

	Validate(&CPU_reg[rs(instr)], rsVal);
	Validate(&CPU_reg[rt(instr)], rtVal);

	/* iCB: Only require one valid input */
	if (((CPU_reg[rt(instr)].flags & VALID_01) != VALID_01) != ((CPU_reg[rs(instr)].flags & VALID_01) != VALID_01))
	{
		MakeValid(&CPU_reg[rs(instr)], rsVal);
		MakeValid(&CPU_reg[rt(instr)], rtVal);
	}

	ret = PGXP_Get(&CPU_reg[rs(instr)]);
	ret.flags &= ~PGXP_VALUE_TAGS & (CPU_reg[rt(instr)].flags | ~PGXP_FLAGS_01);

	/* Multiply out components */
	xx = f16Unsign(CPU_reg[rs(instr)].x) * f16Unsign(CPU_reg[rt(instr)].x);
	xy = f16Unsign(CPU_reg[rs(instr)].x) * (CPU_reg[rt(instr)].y);
	yx = (CPU_reg[rs(instr)].y) * f16Unsign(CPU_reg[rt(instr)].x);
	yy = (CPU_reg[rs(instr)].y) * (CPU_reg[rt(instr)].y);

	/* Split values into outputs */
	lx = xx;

	ly = f16Overflow(xx);
	ly += xy + yx;

	hx = f16Overflow(ly);
	hx += yy;

	hy = f16Overflow(hx);

	ret.x = f16Sign(lx);
	ret.y = f16Sign(ly);
	ret.value = loVal;
	PGXP_Put(&CPU_Lo, ret);
	ret.x = f16Sign(hx);
	ret.y = f16Sign(hy);
	ret.value = hiVal;
	PGXP_Put(&CPU_Hi, ret);
}

void PGXP_CPU_MULTU(uint32_t instr, uint32_t hiVal, uint32_t loVal, uint32_t rsVal, uint32_t rtVal)
{
	/* Hi/Lo = Rs * Rt (unsigned) */
	double xx, xy, yx, yy;
	double lx = 0, ly = 0, hx = 0, hy = 0;
	PGXP_fields ret;

	Validate(&CPU_reg[rs(instr)], rsVal);
	Validate(&CPU_reg[rt(instr)], rtVal);

	/* iCB: Only require one valid input */
	if (((CPU_reg[rt(instr)].flags & VALID_01) != VALID_01) != ((CPU_reg[rs(instr)].flags & VALID_01) != VALID_01))
	{
		MakeValid(&CPU_reg[rs(instr)], rsVal);
		MakeValid(&CPU_reg[rt(instr)], rtVal);
	}

	ret = PGXP_Get(&CPU_reg[rs(instr)]);
	ret.flags &= ~PGXP_VALUE_TAGS & (CPU_reg[rt(instr)].flags | ~PGXP_FLAGS_01);

	/* Multiply out components */
	xx = f16Unsign(CPU_reg[rs(instr)].x) * f16Unsign(CPU_reg[rt(instr)].x);
	xy = f16Unsign(CPU_reg[rs(instr)].x) * f16Unsign(CPU_reg[rt(instr)].y);
	yx = f16Unsign(CPU_reg[rs(instr)].y) * f16Unsign(CPU_reg[rt(instr)].x);
	yy = f16Unsign(CPU_reg[rs(instr)].y) * f16Unsign(CPU_reg[rt(instr)].y);

	/* Split values into outputs */
	lx = xx;

	ly = f16Overflow(xx);
	ly += xy + yx;

	hx = f16Overflow(ly);
	hx += yy;

	hy = f16Overflow(hx);

	ret.x = f16Sign(lx);
	ret.y = f16Sign(ly);
	ret.value = loVal;
	PGXP_Put(&CPU_Lo, ret);
	ret.x = f16Sign(hx);
	ret.y = f16Sign(hy);
	ret.value = hiVal;
	PGXP_Put(&CPU_Hi, ret);
}

/* DIV interprets its inputs as scalar words. After a short right shift,
 * the low half already contains the bits that crossed from the high half.
 * Its fractional shadow can refine the native scalar, but the independent
 * high-half fraction must not be counted at the 65536-unit place. */
static double PGXP_DivOperand(const PGXP_value *value, uint32_t word,
      double native)
{
   double delta;

   if (!(value->flags & VALID_0))
      return native;

   delta = value->x - (double)(int16_t)word;
   /* Unwrap the signed low shadow around the native word's low half.
    * This preserves fractional carries and borrows at a half boundary. */
   if (delta > 32768.0)
      delta -= 65536.0;
   else if (delta < -32768.0)
      delta += 65536.0;

   return native + delta;
}

void PGXP_CPU_DIV(uint32_t instr, uint32_t hiVal, uint32_t loVal, uint32_t rsVal, uint32_t rtVal)
{
	/* Lo = Rs / Rt (signed)
	 * Hi = Rs % Rt (signed) */
	double vs, vt, lo, hi;
	PGXP_fields ret;

	Validate(&CPU_reg[rs(instr)], rsVal);
	Validate(&CPU_reg[rt(instr)], rtVal);

	/* iCB: Only require one valid input */
	if (((CPU_reg[rt(instr)].flags & VALID_01) != VALID_01) != ((CPU_reg[rs(instr)].flags & VALID_01) != VALID_01))
	{
		MakeValid(&CPU_reg[rs(instr)], rsVal);
		MakeValid(&CPU_reg[rt(instr)], rtVal);
	}

	ret = PGXP_Get(&CPU_reg[rs(instr)]);
	ret.flags &= ~PGXP_VALUE_TAGS & (CPU_reg[rt(instr)].flags | ~PGXP_FLAGS_01);

	vs = PGXP_DivOperand(&CPU_reg[rs(instr)], rsVal, (int32_t)rsVal);
	vt = PGXP_DivOperand(&CPU_reg[rt(instr)], rtVal, (int32_t)rtVal);
	if (rtVal == 0 || vt == 0.0 || !isfinite(vs) || !isfinite(vt))
	{
		PGXP_Put(&CPU_Lo, ret);
		PGXP_Put(&CPU_Hi, ret);
		SetValue(&CPU_Lo, loVal);
		SetValue(&CPU_Hi, hiVal);
		return;
	}

	lo = vs / vt;
	ret.y = f16Sign(f16Overflow(lo));
	ret.x = f16Sign(lo);
	ret.value = loVal;
	PGXP_Put(&CPU_Lo, ret);

	hi = fmod(vs, vt);
	ret.y = f16Sign(f16Overflow(hi));
	ret.x = f16Sign(hi);
	ret.value = hiVal;
	PGXP_Put(&CPU_Hi, ret);
}

void PGXP_CPU_DIVU(uint32_t instr, uint32_t hiVal, uint32_t loVal, uint32_t rsVal, uint32_t rtVal)
{
	/* Lo = Rs / Rt (unsigned)
	 * Hi = Rs % Rt (unsigned) */
	double vs, vt, lo, hi;
	PGXP_fields ret;

	Validate(&CPU_reg[rs(instr)], rsVal);
	Validate(&CPU_reg[rt(instr)], rtVal);

	/* iCB: Only require one valid input */
	if (((CPU_reg[rt(instr)].flags & VALID_01) != VALID_01) != ((CPU_reg[rs(instr)].flags & VALID_01) != VALID_01))
	{
		MakeValid(&CPU_reg[rs(instr)], rsVal);
		MakeValid(&CPU_reg[rt(instr)], rtVal);
	}

	ret = PGXP_Get(&CPU_reg[rs(instr)]);
	ret.flags &= ~PGXP_VALUE_TAGS & (CPU_reg[rt(instr)].flags | ~PGXP_FLAGS_01);

	vs = PGXP_DivOperand(&CPU_reg[rs(instr)], rsVal, rsVal);
	vt = PGXP_DivOperand(&CPU_reg[rt(instr)], rtVal, rtVal);
	if (rtVal == 0 || vt == 0.0 || !isfinite(vs) || !isfinite(vt))
	{
		PGXP_Put(&CPU_Lo, ret);
		PGXP_Put(&CPU_Hi, ret);
		SetValue(&CPU_Lo, loVal);
		SetValue(&CPU_Hi, hiVal);
		return;
	}

	lo = vs / vt;
	ret.y = f16Sign(f16Overflow(lo));
	ret.x = f16Sign(lo);
	ret.value = loVal;
	PGXP_Put(&CPU_Lo, ret);

	hi = fmod(vs, vt);
	ret.y = f16Sign(f16Overflow(hi));
	ret.x = f16Sign(hi);
	ret.value = hiVal;
	PGXP_Put(&CPU_Hi, ret);
}

/* ============================================================
 * Shift operations (sa)
 * ============================================================ */
static void PGXP_CPU_ShiftLeft(uint32_t instr, uint32_t rdVal,
      uint32_t rtVal, uint32_t sh)
{
	PGXP_fields ret;
	double x, y;

	if (rd(instr) == 0)
		return;

	Validate(&CPU_reg[rt(instr)], rtVal);
	ret = PGXP_Get(&CPU_reg[rt(instr)]);
	if (sh >= 16)
	{
		ret.y = f16Sign(f16Unsign(ret.x) * (1u << (sh - 16)));
		ret.x = 0.f;
		ret.flags = (ret.flags & ~PGXP_FLAGS_01) | ((ret.flags & PGXP_FLAGS_0) << 8) |
			VALID_0;
		ret.tail = (ret.tail & PGXP_TAIL_DEPTH) | PGXP_HALF_LOW |
			(((ret.tail >> PGXP_TAIL_L) & 0xffu) << PGXP_TAIL_H);
	}
	else if (sh != 0)
	{
		unsigned scale = 1u << sh;
		x = f16Unsign(ret.x) * scale;
		y = f16Unsign(ret.y) * scale + f16Overflow(x);

		/* Only tag whole projected positions whose native sign bits
		 * survive the round trip. Bound the residuals so each can
		 * be unwrapped unambiguously in a signed halfword. */
		if ((ret.flags & (VALID_ALL | PGXP_VALUE_TAGS)) == VALID_ALL &&
		    ((rtVal ^ (rtVal << 1)) >> (32 - sh)) == 0 &&
		    fabs((ret.x - (int16_t)rtVal) * (double)scale) < 32768.0 &&
		    fabs((ret.y - (int16_t)(rtVal >> 16)) * (double)scale) < 32768.0)
			ret.flags |= sh << PGXP_XY_SHIFT_BITS;
		else
			ret.flags &= ~PGXP_XY_SHIFT_MASK;
		ret.x = f16Sign(x);
		ret.y = f16Sign(y);
	}
	ret.value = rdVal;
	if (sh >= 16)
		ret.flags &= ~PGXP_VALUE_TAGS;
	else if (sh != 0)
		ret.flags &= ~(PGXP_COLOR | PGXP_DEPTH_TAGS);
	PGXP_Put(&CPU_reg[rd(instr)], ret);
}

void PGXP_CPU_SLL(uint32_t instr, uint32_t rdVal, uint32_t rtVal)
{
	PGXP_CPU_ShiftLeft(instr, rdVal, rtVal, sa(instr));
}

/* Each half carries independent subpixel precision. Only the native high
 * half supplies the bits crossing into the low half during a short shift. */
static void PGXP_CPU_ShiftRight(uint32_t instr, uint32_t rdVal,
      uint32_t rtVal, uint32_t sh, int arithmetic)
{
	PGXP_fields ret;
	double x, y, inverse_scale;
	uint32_t scale;

	if (rd(instr) == 0)
		return;

	Validate(&CPU_reg[rt(instr)], rtVal);
	ret = PGXP_Get(&CPU_reg[rt(instr)]);
	if (sh >= 16)
	{
		/* Exact powers of two avoid a variable floating-point division.
		 * Both branches only shift by 1..16, never the word width. */
		inverse_scale = (1u << (32 - sh)) * (1.0 / 65536.0);
		x = arithmetic ? ret.y : f16Unsign(ret.y);
		x *= inverse_scale;
		ret.x = f16Sign(x);
		/* The old high half is now a scalar. Its sign can differ from
		 * the native sign after a fractional carry or borrow. */
		if (arithmetic && (ret.flags & VALID_1))
			ret.y = x <= -(1.0 / 65536.0) ? -1.f : 0.f;
		else
			ret.y = (arithmetic && (rtVal & 0x80000000u)) ? -1.f : 0.f;
		ret.flags = (ret.flags & ~PGXP_FLAGS_01) | ((ret.flags & PGXP_FLAGS_1) >> 8) |
			VALID_1;
		ret.tail = (ret.tail & PGXP_TAIL_DEPTH) | PGXP_HALF_HIGH |
			(((ret.tail >> PGXP_TAIL_H) & 0xffu) << PGXP_TAIL_L);
	}
	else if (arithmetic && sh && (ret.flags >> PGXP_XY_SHIFT_BITS) == sh)
	{
		double native_x = (int16_t)rdVal;
		double native_y = (int16_t)(rdVal >> 16);
		double spill;

		scale = 1u << sh;
		inverse_scale = (1u << (16 - sh)) * (1.0 / 65536.0);

		/* Subtract the native packed low half first to remove the
		 * clip bits. Undo the spill from X before recovering Y. */
		x = native_x + f16Sign((double)ret.x - (uint16_t)rtVal) * inverse_scale;
		spill = f16Overflow(f16Unsign(x) * scale + (rtVal & (scale - 1)));
		y = native_y + f16Sign((double)ret.y - spill - native_y * scale) *
			inverse_scale;
		ret.x = (float)x;
		ret.y = (float)y;
	}
	else if (sh != 0)
	{
		scale = 1u << sh;
		inverse_scale = (1u << (16 - sh)) * (1.0 / 65536.0);
		x = ((rtVal >> 16) & (scale - 1)) * (double)(1u << (16 - sh));
		if (arithmetic && ((rdVal >> 16) == 0 || (rdVal >> 16) == 0xffffu))
		{
			/* The upper half is sign extension, so the shifted value is a
			 * scalar. Unwrap its low half around the native low half to
			 * preserve fractions that cross zero without a 65536-unit jump. */
			double low = ret.x;
			if ((rtVal & 0xffffu) - low > 32768.0)
				low += 65536.0;
			x += low * inverse_scale;
			ret.y = (rtVal & 0x80000000u) ? -1.f : 0.f;
			if (ret.flags & VALID_0)
			{
				/* Keep the high half consistent with the 16.16 low half. */
				if (x <= -(1.0 / 65536.0))
					ret.y -= 1.f;
				else if (x >= 65536.0)
					ret.y += 1.f;
			}
			ret.flags = (ret.flags & ~PGXP_FLAGS_1) | VALID_1;
			ret.tail = (ret.tail & ~PGXP_TAIL_HIGH) | PGXP_HALF_HIGH;
		}
		else
		{
			x += f16Unsign(ret.x) * inverse_scale;
			y = arithmetic ? ret.y : f16Unsign(ret.y);
			ret.y = f16Sign(y * inverse_scale);
		}
		ret.x = f16Sign(x);
	}
	ret.value = rdVal;
	if (sh != 0)
	{
		int scaled_depth = (ret.flags & PGXP_DEPTH_SCALAR) &&
			!arithmetic && sh == 4 && rtVal == ((ret.tail >> PGXP_TAIL_G) & 0xffffu) &&
			rdVal == (rtVal >> 4);
		ret.flags &= ~PGXP_VALUE_TAGS;
		if (scaled_depth)
		{
			ret.flags |= PGXP_DEPTH_SCALED;
			ret.tail = (ret.tail & ~PGXP_TAIL_DEPTH) |
				((rdVal & 0xffffu) << PGXP_TAIL_G);
		}
	}
	PGXP_Put(&CPU_reg[rd(instr)], ret);
}

void PGXP_CPU_SRL(uint32_t instr, uint32_t rdVal, uint32_t rtVal)
{
	PGXP_CPU_ShiftRight(instr, rdVal, rtVal, sa(instr), 0);
}

void PGXP_CPU_SRA(uint32_t instr, uint32_t rdVal, uint32_t rtVal)
{
	PGXP_CPU_ShiftRight(instr, rdVal, rtVal, sa(instr), 1);
}

/* ============================================================
 * Shift operations variable
 * ============================================================ */
void PGXP_CPU_SLLV(uint32_t instr, uint32_t rdVal, uint32_t rtVal, uint32_t rsVal)
{
	Validate(&CPU_reg[rs(instr)], rsVal);
	PGXP_CPU_ShiftLeft(instr, rdVal, rtVal, rsVal & 0x1f);
}

void PGXP_CPU_SRLV(uint32_t instr, uint32_t rdVal, uint32_t rtVal, uint32_t rsVal)
{
	Validate(&CPU_reg[rs(instr)], rsVal);
	PGXP_CPU_ShiftRight(instr, rdVal, rtVal, rsVal & 0x1f, 0);
}

void PGXP_CPU_SRAV(uint32_t instr, uint32_t rdVal, uint32_t rtVal, uint32_t rsVal)
{
	Validate(&CPU_reg[rs(instr)], rsVal);
	PGXP_CPU_ShiftRight(instr, rdVal, rtVal, rsVal & 0x1f, 1);
}

/* ============================================================
 * Move registers
 * ============================================================ */
void PGXP_CPU_MFHI(uint32_t instr, uint32_t rdVal, uint32_t hiVal)
{
	/* Rd = Hi */
	if (rd(instr) == 0)
		return;

	Validate(&CPU_Hi, hiVal);

	PGXP_Put(&CPU_reg[rd(instr)], PGXP_Get(&CPU_Hi));
}

void PGXP_CPU_MTHI(uint32_t instr, uint32_t hiVal, uint32_t rsVal)
{
	/* Hi = Rs */
	Validate(&CPU_reg[rs(instr)], rsVal);

	PGXP_Put(&CPU_Hi, PGXP_Get(&CPU_reg[rs(instr)]));
}

void PGXP_CPU_MFLO(uint32_t instr, uint32_t rdVal, uint32_t loVal)
{
	/* Rd = Lo */
	if (rd(instr) == 0)
		return;

	Validate(&CPU_Lo, loVal);

	PGXP_Put(&CPU_reg[rd(instr)], PGXP_Get(&CPU_Lo));
}

void PGXP_CPU_MTLO(uint32_t instr, uint32_t loVal, uint32_t rsVal)
{
	/* Lo = Rs */
	Validate(&CPU_reg[rs(instr)], rsVal);

	PGXP_Put(&CPU_Lo, PGXP_Get(&CPU_reg[rs(instr)]));
}

/* ============================================================
 * Memory Access
 * ============================================================ */

/* Load 32-bit word */
void PGXP_CPU_LWL(uint32_t instr, uint32_t rtVal, uint32_t addr)
{
	if (rt(instr) != 0)
		LoadPartialWord(&CPU_reg[rt(instr)], rtVal, addr, (addr & 3) == 3);
}

void PGXP_CPU_LWR(uint32_t instr, uint32_t rtVal, uint32_t addr)
{
	if (rt(instr) != 0)
		LoadPartialWord(&CPU_reg[rt(instr)], rtVal, addr, (addr & 3) == 0);
}

/* Load 16-bit */
void PGXP_CPU_LH(uint32_t instr, uint16_t rtVal, uint32_t addr)
{
	/* Rt = Mem[Rs + Im] (sign extended) */
	psx_value val;
	if (rt(instr) == 0)
		return;

	val.sd = (int32_t)(int16_t)rtVal;
	ValidateAndCopyMem16(&CPU_reg[rt(instr)], addr, val.d, 1);
}

void PGXP_CPU_LHU(uint32_t instr, uint16_t rtVal, uint32_t addr)
{
	/* Rt = Mem[Rs + Im] (zero extended) */
	psx_value val;
	if (rt(instr) == 0)
		return;

	val.d = rtVal;
	val.w.h = 0;
	ValidateAndCopyMem16(&CPU_reg[rt(instr)], addr, val.d, 0);
}

/* Load 8-bit */
void PGXP_CPU_LB(uint32_t instr, uint8_t rtVal, uint32_t addr)
{
	InvalidLoad(addr, instr, 116);
}

void PGXP_CPU_LBU(uint32_t instr, uint8_t rtVal, uint32_t addr)
{
	InvalidLoad(addr, instr, 116);
}

/* Store 32-bit word */
void PGXP_CPU_SWL(uint32_t instr, uint32_t rtVal, uint32_t addr)
{
	if ((addr & 3) == 3)
		PGXP_CPU_SW(instr, rtVal, addr);
	else
		PGXP_InvalidateMem(addr);
}

void PGXP_CPU_SW(uint32_t instr, uint32_t rtVal, uint32_t addr)
{
	PGXP_value *source = &CPU_reg[rt(instr)];

	/* Mem[Rs + Im] = Rt */
	Validate(source, rtVal);
	WriteMem(source, addr);

	/* The Spyro sequels publish projected XY and normalized SZ in the
	 * first two words of a 16-byte scratchpad record. Upper bits of the
	 * depth word are clip flags. Match both shadows to the same transform
	 * before applying the guest's scale to the fractional depth. */
	if ((source->flags & PGXP_DEPTH_SCALED) &&
	    (addr & 0xfffffc0fu) == 0x1f800004u && op(instr) == 0x2bu &&
	    (rtVal & 0xffff0fffu) == source->gFlags)
	{
		PGXP_value *vertex = ReadMem(addr - 4);

		if (vertex && (vertex->flags & (VALID_012 | PGXP_COLOR | PGXP_DEPTH_TAGS)) == VALID_012 &&
		    vertex->count == source->count && vertex->z == source->z)
			PGXP_GetMemForWrite(addr - 4)->z *= 1.0f / 16.0f;
	}
}

void PGXP_CPU_SWR(uint32_t instr, uint32_t rtVal, uint32_t addr)
{
	if ((addr & 3) == 0)
		PGXP_CPU_SW(instr, rtVal, addr);
	else
		PGXP_InvalidateMem(addr);
}

/* Store 16-bit */
void PGXP_CPU_SH(uint32_t instr, uint16_t rtVal, uint32_t addr)
{
	/* validate and copy half value */
	PGXP_value *source = &CPU_reg[rt(instr)];
	MaskValidate(source, rtVal, 0xFFFF, VALID_0);
	/* Of a half that is none the number is not kept (InvalidLoad(),
	 * pgxp_mem.c), and the word's other half is lost by a wrong one */
	if (!source->compFlags[0])
		source->value = (source->value & 0xFFFF0000u) | rtVal;
	WriteMem16(source, addr);
}

/* Store 8-bit */
void PGXP_CPU_SB(uint32_t instr, uint8_t rtVal, uint32_t addr)
{
	InvalidStore(addr, instr, 208);
}

/* ============================================================
 * Data transfer tracking
 * ============================================================ */
void PGXP_CP0_MFC0(uint32_t instr, uint32_t rtVal, uint32_t rdVal)
{
	/* CPU[Rt] = CP0[Rd] */
	if (rt(instr) == 0)
		return;

	Validate(&CP0_reg[rd(instr)], rdVal);
	CPU_reg[rt(instr)] = CP0_reg[rd(instr)];
	CPU_reg[rt(instr)].value = rtVal;
	PGXP_CPU_ValidateColor(&CPU_reg[rt(instr)]);
}

void PGXP_CP0_MTC0(uint32_t instr, uint32_t rdVal, uint32_t rtVal)
{
	/* CP0[Rd] = CPU[Rt] */
	Validate(&CPU_reg[rt(instr)], rtVal);
	CP0_reg[rd(instr)] = CPU_reg[rt(instr)];
	CP0_reg[rd(instr)].value = rdVal;
}

void PGXP_CP0_CFC0(uint32_t instr, uint32_t rtVal, uint32_t rdVal)
{
	/* CPU[Rt] = CP0[Rd] */
	if (rt(instr) == 0)
		return;

	Validate(&CP0_reg[rd(instr)], rdVal);
	CPU_reg[rt(instr)] = CP0_reg[rd(instr)];
	CPU_reg[rt(instr)].value = rtVal;
}

void PGXP_CP0_CTC0(uint32_t instr, uint32_t rdVal, uint32_t rtVal)
{
	/* CP0[Rd] = CPU[Rt] */
	Validate(&CPU_reg[rt(instr)], rtVal);
	CP0_reg[rd(instr)] = CPU_reg[rt(instr)];
	CP0_reg[rd(instr)].value = rdVal;
}

void PGXP_CP0_RFE(uint32_t instr)
{}
size_t PGXP_CPUStateSize(void)
{
	return sizeof(CPU_reg_mem) +
		sizeof(CP0_reg_mem) + sizeof(pgxp_pending_load) + sizeof(pgxp_pending_load_reg) +
		sizeof(saved_load) + sizeof(deferred_load) + sizeof(deferred_load_mask);
}

void PGXP_CPUState(uint8_t *data, bool load)
{
	pgxp_state_copy(&data, &CPU_reg_mem, sizeof(CPU_reg_mem), load);
	pgxp_state_copy(&data, &CP0_reg_mem, sizeof(CP0_reg_mem), load);
	pgxp_state_copy(&data, &pgxp_pending_load, sizeof(pgxp_pending_load), load);
	pgxp_state_copy(&data, &pgxp_pending_load_reg, sizeof(pgxp_pending_load_reg), load);
	pgxp_state_copy(&data, &saved_load, sizeof(saved_load), load);
	pgxp_state_copy(&data, &deferred_load, sizeof(deferred_load), load);
	pgxp_state_copy(&data, &deferred_load_mask, sizeof(deferred_load_mask), load);
}
