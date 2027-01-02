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
*	pgxp_gte.c
*	PGXP - Parallel/Precision Geometry Xform Pipeline
*
*	Created on: 12 Mar 2016
*      Author: iCatButler
***************************************************************************/

#include <string.h>
#include <stdlib.h>
#include <math.h>

#include <libretro.h>
#include <retro_inline.h>

#include "pgxp_gte.h"
#include "pgxp_main.h"
#include "pgxp_value.h"
#include "pgxp_mem.h"
#include "pgxp_state.h"
#include "pgxp_cpu.h"
#include "pgxp_gpu.h"
#include "../mednafen/psx/gte.h"
#include "../patch_manager/patch_manager.h"

/* Same declaration pgxp_gpu.c uses; the frontend owns the callback. */
extern retro_log_printf_t log_cb;


/* GTE registers */
static PGXP_value GTE_data_reg_mem[32];
static PGXP_value GTE_ctrl_reg_mem[32];


PGXP_value* GTE_ctrl_reg = GTE_ctrl_reg_mem;

/* SXY0..2 and RGB0..2 live in three-slot rings, so a push moves an
 * index rather than two PGXP_values. Each head is the slot holding
 * entry 0 of its FIFO. */
static PGXP_value sxy_ring[3];
static PGXP_value rgb_ring[3];
static uint32_t sxy_head;
static uint32_t rgb_head;
static const uint8_t ring_mod3[5] = { 0, 1, 2, 0, 1 };

static INLINE PGXP_value *gte_data(uint32_t reg)
{
	if (reg - 12u < 3u)
		return &sxy_ring[ring_mod3[sxy_head + reg - 12u]];
	if (reg - 20u < 3u)
		return &rgb_ring[ring_mod3[rgb_head + reg - 20u]];
	return &GTE_data_reg_mem[reg];
}

/* The oldest slot becomes entry 2. */
static INLINE PGXP_value *ring_push(PGXP_value *ring, uint32_t *head)
{
	PGXP_value *slot = &ring[*head];
	*head = ring_mod3[*head + 1];
	return slot;
}

PGXP_value *PGXP_GTE_DataReg(uint32_t reg)
{
	return gte_data(reg);
}

void PGXP_GTE_Rings(void **sxy, const uint32_t **sxy_first, void **rgb,
		const uint32_t **rgb_first)
{
	*sxy       = sxy_ring;
	*sxy_first = &sxy_head;
	*rgb       = rgb_ring;
	*rgb_first = &rgb_head;
}

void PGXP_InitGTE()
{
	PGXP_GTE_InvalidateFogRing();
	memset(GTE_data_reg_mem, 0, sizeof(GTE_data_reg_mem));
	memset(sxy_ring, 0, sizeof(sxy_ring));
	memset(rgb_ring, 0, sizeof(rgb_ring));
	sxy_head = 0;
	rgb_head = 0;
	memset(GTE_ctrl_reg_mem, 0, sizeof(GTE_ctrl_reg_mem));

#if PGXP_DIAG
	/* Per-session, so loading a second game in the same process does not
	 * report the first one's geometry. */
	pgxp_z_total       = 0;
	pgxp_z_ceiling     = 0;
	pgxp_z_ceiling_max = 0.0;
#endif
}

/* Instruction register decoding */
#define op(_instr)		(_instr >> 26)			/* The op part of the instruction register */
#define func(_instr)	((_instr) & 0x3F)		/* The funct part of the instruction register */
#define sa(_instr)		((_instr >>  6) & 0x1F) /* The sa part of the instruction register */
#define rd(_instr)		((_instr >> 11) & 0x1F)	/* The rd part of the instruction register */
#define rt(_instr)		((_instr >> 16) & 0x1F)	/* The rt part of the instruction register */
#define rs(_instr)		((_instr >> 21) & 0x1F)	/* The rs part of the instruction register */
#define imm(_instr)		(_instr & 0xFFFF)		/* The immediate part of the instruction register */

#define SX0 (gte_data(12)->x)
#define SY0 (gte_data(12)->y)
#define SX1 (gte_data(13)->x)
#define SY1 (gte_data(13)->y)
#define SX2 (gte_data(14)->x)
#define SY2 (gte_data(14)->y)

#define SXY0 (*gte_data(12))
#define SXY1 (*gte_data(13))
#define SXY2 (*gte_data(14))

/* Drop the three-deep screen-XY FIFO.
 *
 * Called when PGXP transitions from off to on. While gMode is zero
 * TransformXY skips the push entirely, so SXY0..2 still hold whatever
 * was there before PGXP was switched off - or, at startup, zeroes.
 * PGXP_GetVertex matches the stored value against the GP0 command word
 * so a stale entry would almost certainly be rejected on its own, but
 * "almost certainly" is a coincidence rather than a guarantee, and the
 * cost of not relying on it is three stores at a mode change. */
void PGXP_InvalidateVertexFIFO(void)
{
	SXY0.flags = 0;
	SXY1.flags = 0;
	SXY2.flags = 0;
}

/* Normalize only the depth shadow. The native projection and its hot path
 * stay unchanged when a game does not need this compatibility setting. */
static float pgxp_normalize_depth(float depth)
{
	static uint32_t previous_xy, previous_z;
	static double scale;
	static bool valid;
	uint32_t xy = GTE_ReadCR(3);
	uint32_t z = GTE_ReadCR(4) & 0xffffu;

	/* Exact native-row keys also cover reset, restoration and register-bank
	 * changes. A zero row uses raw depth instead of a previous scale. */
	if (!valid || xy != previous_xy || z != previous_z)
	{
		double x = (int16_t)xy;
		double y = (int16_t)(xy >> 16);
		double third = (int16_t)z;
		double length = sqrt(x * x + y * y + third * third);
		scale = length > 0.0 ? 4096.0 / length : 1.0;
		previous_xy = xy;
		previous_z = z;
		valid = true;
	}
	return (float)(depth * scale);
}

static uint32_t vertex_push_count, color_push_count;

uint32_t PGXP_VertexPushCount(void)
{
	return vertex_push_count;
}

static INLINE void vertex_set(PGXP_value *to, uint32_t modes, float x,
		float y, float z, uint32_t v, uint32_t count)
{
	to->x = x;
	to->y = y;
	if (!(modes & PGXP_TEXTURE_CORRECTION))
		to->z = 1.f;
	else if (modes & PGXP_NORMALIZE_DEPTH)
		to->z = pgxp_normalize_depth(z);
	else
		to->z = z;
	to->value = v;
	to->flags = VALID_ALL;
	to->count = count;
}

void PGXP_pushSXYZ2f(float _x, float _y, float _z, uint32_t _v)
{
	PGXP_value *sxy2 = ring_push(sxy_ring, &sxy_head);
	uint32_t modes = PGXP_GetModes();

	vertex_set(sxy2, modes, _x, _y, _z, _v, vertex_push_count++);

	/* Look up the same normalized depth that the projection produced. */
	if (PGXP_PrecisePicture())
		sxy2->z = PGXP_PictureVertex(_v, sxy2->x, sxy2->y, sxy2->z);

	if (modes & PGXP_NORMALIZE_STORED_DEPTH)
	{
		PGXP_value *depth = gte_data(19);
		uint32_t sz = GTE_ReadDR(19);

		/* SZ3 and SXY2 are produced by the same projection. A later
		 * guest store can supply the scale of this particular vertex. */
		SetValue(depth, sz);
		depth->flags = VALID_01 | PGXP_DEPTH_SCALAR;
		depth->count = sxy2->count;
		depth->z = sxy2->z;
		depth->gFlags = (uint16_t)sz;
	}

	/* PGXP_GetVertex consults the cache only while this mode is set. */
	if (modes & PGXP_VERTEX_CACHE)
	{
		low_value temp;
		temp.word = _v;
		PGXP_CacheVertex(temp.x, temp.y, sxy2);
	}

#ifdef GTE_LOG
	GTE_LOG("PGXP_PUSH (%f, %f) %u %u|", sxy2->x, sxy2->y, sxy2->flags, sxy2->count);
#endif
}

void PGXP_StoreVertex(uint32_t addr, float _x, float _y, float _z, uint32_t _v)
{
	PGXP_value *to = PGXP_GetMemForWrite(addr);

	if (!to)
		return;
	vertex_set(to, PGXP_GetModes(), _x, _y, _z, _v, vertex_push_count++);
	to->gFlags = 0;
	to->lFlags = 0;
	to->hFlags = 0;
}

void PGXP_PlaceVertex(uint32_t addr, unsigned reg, const float p[3],
		uint32_t v, uint32_t count)
{
	PGXP_value *to = reg ? &CPU_reg[reg] : PGXP_GetMemForWrite(addr);

	if (!to)
		return;
	vertex_set(to, PGXP_GetModes(), p[0], p[1], p[2], v, count);
	to->gFlags = 0;
	to->lFlags = 0;
	to->hFlags = 0;
}

void PGXP_CountVertices(uint32_t n)
{
	vertex_push_count += n;
}

void PGXP_pushSXYZ2s(int64_t _x, int64_t _y, int64_t _z, uint32_t v)
{
	float fx = (float)(_x) / (float)(1 << 16);
	float fy = (float)(_y) / (float)(1 << 16);
	float fz = (float)(_z);

	PGXP_pushSXYZ2f(fx, fy, fz, v);
}

/* Shadow of the GTE ColorFIFO push (gte.c MAC_to_RGB_FIFO).  x/y/z carry
 * the pre-saturation MACn/16 channel values in 8-bit scale; value is the
 * packed architectural RGB|CD word written to DR[22].  The registers 20-22
 * shadows already ride the generic MFC2/SWC2/memory transport, so filling
 * them here is all that is needed for a display-list color word stored via
 * `swc2 $22` to arrive at the GPU-side command buffer with its precise
 * payload attached. */
/* Depth-cue sidecar ring; see pgxp_gte.h. A recycled slot must decline
 * an older count. The count itself must not wrap and alias a live owner. */
#define PGXP_FOG_RING_SIZE 4096u

typedef PGXP_fog pgxp_fog_entry;

static pgxp_fog_entry pgxp_fog_ring[PGXP_FOG_RING_SIZE];
static pgxp_fog_entry pgxp_fog_pending;
static int            pgxp_fog_pending_set = 0;

void PGXP_GTE_SetFogContext(float pre_r, float pre_g, float pre_b,
		float fc_r, float fc_g, float fc_b, float t)
{
	pgxp_fog_pending.pre[0] = pre_r;
	pgxp_fog_pending.pre[1] = pre_g;
	pgxp_fog_pending.pre[2] = pre_b;
	pgxp_fog_pending.fc[0]  = fc_r;
	pgxp_fog_pending.fc[1]  = fc_g;
	pgxp_fog_pending.fc[2]  = fc_b;
	if (t < 0.0f) t = 0.0f;
	if (t > 1.0f) t = 1.0f;
	pgxp_fog_pending.t      = t;
	pgxp_fog_pending_set    = 1;
}

void PGXP_GTE_InvalidateFogRing(void)
{
	/* Ring-only invalidation must not recycle counts: other shadow owners
	 * can survive it. t < 0 refuses every retired ring entry. */
	unsigned i;
	for (i = 0; i < PGXP_FOG_RING_SIZE; i++)
	{
		pgxp_fog_ring[i].t     = -1.0f;
		pgxp_fog_ring[i].count = 0;
	}
	pgxp_fog_pending_set = 0;
}

void PGXP_GTE_ResetColorCount(void)
{
	/* PGXP_Init calls this only after retiring every shadow owner. */
	color_push_count = 0;
}

const PGXP_fog *PGXP_GTE_FogOf(uint32_t count)
{
	const pgxp_fog_entry *e = &pgxp_fog_ring[count % PGXP_FOG_RING_SIZE];
	if (count == UINT32_MAX || e->count != count || e->t < 0.0f)
		return NULL;
	return e;
}

int PGXP_GTE_GetFogByCount(uint32_t count, float out_pre[3],
		float out_fc[3], float *out_t)
{
	const pgxp_fog_entry *e = PGXP_GTE_FogOf(count);
	if (!e)
		return 0;
	out_pre[0] = e->pre[0]; out_pre[1] = e->pre[1]; out_pre[2] = e->pre[2];
	out_fc[0]  = e->fc[0];  out_fc[1]  = e->fc[1];  out_fc[2]  = e->fc[2];
	*out_t     = e->t;
	return 1;
}

void PGXP_pushRGBf(float _r, float _g, float _b, uint32_t _v)
{
	PGXP_value *rgb2;

	if (color_push_count != UINT32_MAX)
	{
		pgxp_fog_entry *slot = &pgxp_fog_ring[color_push_count % PGXP_FOG_RING_SIZE];
		if (pgxp_fog_pending_set)
			*slot = pgxp_fog_pending;
		else
			slot->t = -1.0f;
		slot->count = color_push_count;
	}
	pgxp_fog_pending_set = 0;

	rgb2 = ring_push(rgb_ring, &rgb_head);
	rgb2->x      = _r;
	rgb2->y      = _g;
	rgb2->z      = _b;
	rgb2->value  = _v;
	rgb2->flags  = PGXP_COLOR;
	rgb2->count  = color_push_count;
	if (color_push_count != UINT32_MAX)
		color_push_count++;
	rgb2->gFlags = 0;
	rgb2->lFlags = 0;
	rgb2->hFlags = 0;
}

#define VX(n) (psxRegs.CP2D.p[ n << 1 ].sw.l)
#define VY(n) (psxRegs.CP2D.p[ n << 1 ].sw.h)
#define VZ(n) (psxRegs.CP2D.p[ (n << 1) + 1 ].sw.l)

int PGXP_NCLIP_valid(uint32_t sxy0, uint32_t sxy1, uint32_t sxy2)
{
	Validate(&SXY0, sxy0);
	Validate(&SXY1, sxy1);
	Validate(&SXY2, sxy2);
	if (((SXY0.flags & SXY1.flags & SXY2.flags & VALID_012) == VALID_012))/* && Config.PGXP_GTE && (Config.PGXP_Mode > 0)) */
		return 1;
	return 0;
}

static inline int pgxp_nclip_sign(double x0, double y0,
		double x1, double y1, double x2, double y2)
{
	/* Use the native factored cross product in double so thin triangles
	 * retain their orientation without cancellation in the products. */
	double nclip = x0 * (y1 - y2) + x1 * (y2 - y0) + x2 * (y0 - y1);

	/* Ignore a result too close to zero to provide a stable orientation.
	 * This is equivalent to the old fractional adjustment followed by
	 * truncation, without retaining a magnitude that the caller discards. */
	return nclip > 0.1 ? 1 : nclip < -0.1 ? -1 : 0;
}

int PGXP_NCLIP_sign(void)
{
	return pgxp_nclip_sign(SX0, SY0, SX1, SY1, SX2, SY2);
}

int PGXP_NCLIP_screen_sign(void)
{
	/* Only use distinct projected vertices. Reusing a shadow for two
	 * corners can turn a flat face into a spurious triangle. */
	if (!SXY0.count || !SXY1.count || !SXY2.count ||
	    SXY0.count == SXY1.count || SXY0.count == SXY2.count ||
	    SXY1.count == SXY2.count ||
	    !(SXY0.z > 0.f && SXY1.z > 0.f && SXY2.z > 0.f))
		return 0;

	/* A single wrapped corner can reverse the GPU's winding. */
	return pgxp_nclip_sign(
		PGXP_WrapScreenCoordinate(SX0), PGXP_WrapScreenCoordinate(SY0),
		PGXP_WrapScreenCoordinate(SX1), PGXP_WrapScreenCoordinate(SY1),
		PGXP_WrapScreenCoordinate(SX2), PGXP_WrapScreenCoordinate(SY2));
}

/* A value and other flags, field by field: often only the flags and the count
 * (a plain word's) were written just before, and a wide read over them waits
 * until they are in the cache */
static INLINE void PGXP_CopyValue(PGXP_value *dest, const PGXP_value *value, uint32_t flags)
{
	dest->x      = value->x;
	dest->y      = value->y;
	dest->z      = value->z;
	dest->flags  = flags;
	dest->count  = value->count;
	dest->value  = value->value;
	dest->gFlags = value->gFlags;
	dest->lFlags = value->lFlags;
	dest->hFlags = value->hFlags;
}

/* SXYP pushes the FIFO and reads alias SXY2, so the pushed slot is
 * the only copy. Returns the written slot, NULL for LZCR. */
static PGXP_value *PGXP_MTC2_int(const PGXP_value *value, uint32_t reg)
{
	PGXP_value *dest;
	if (reg == 31)
		return NULL;
	dest = reg == 15 ? ring_push(sxy_ring, &sxy_head) : gte_data(reg);
	PGXP_CopyValue(dest, value, value->flags & ~PGXP_DEPTH_TAGS);
	return dest;
}

/* ============================================================
 * Data transfer tracking
 * ============================================================ */

static PGXP_value *PGXP_ReadDataRegister(uint32_t reg)
{
	/* SXYP pushes the FIFO on writes, but reads always alias SXY2. */
	return gte_data(reg == 15 ? 14 : reg);
}

void PGXP_GTE_MFC2(uint32_t instr, uint32_t rtVal, uint32_t rdVal)
{
	/* CPU[Rt] = GTE_D[Rd] */
	uint32_t reg = rt(instr);
	PGXP_value *source, *dest;
	uint32_t flags;

	if (!reg)
		return;

	source = PGXP_ReadDataRegister(rd(instr));
	dest = &CPU_reg[reg];
	Validate(source, rdVal);
	flags = source->flags;
	if ((flags & PGXP_COLOR) && !(PGXP_GetModes() & PGXP_MODE_CPU))
		flags &= ~PGXP_COLOR;
	PGXP_CopyValue(dest, source, flags);
	dest->value = rtVal;
}

void PGXP_GTE_ReadDelayed(uint32_t instr, uint32_t value)
{
	PGXP_value *source = (rs(instr) == 2) ? &GTE_ctrl_reg[rd(instr)] :
		PGXP_ReadDataRegister(rd(instr));
	PGXP_value *dest = PGXP_CPU_PendingLoad(instr);
	Validate(source, value);
	*dest = *source;
	dest->value = value;
	PGXP_CPU_ValidateColor(dest);
}

void PGXP_GTE_MTC2(uint32_t instr, uint32_t rdVal, uint32_t rtVal)
{
	PGXP_value *source = &CPU_reg[rt(instr)];
	PGXP_value *dest;
	Validate(source, rtVal);
	dest = PGXP_MTC2_int(source, rd(instr));
	(dest ? dest : gte_data(rd(instr)))->value = rdVal;
}

void PGXP_GTE_CFC2(uint32_t instr, uint32_t rtVal, uint32_t rdVal)
{
	/* CPU[Rt] = GTE_C[Rd] */
	if (rt(instr) == 0)
		return;

	Validate(&GTE_ctrl_reg[rd(instr)], rdVal);
	CPU_reg[rt(instr)] = GTE_ctrl_reg[rd(instr)];
	CPU_reg[rt(instr)].value = rtVal;
	PGXP_CPU_ValidateColor(&CPU_reg[rt(instr)]);
}

void PGXP_GTE_CTC2(uint32_t instr, uint32_t rdVal, uint32_t rtVal)
{
	/* GTE_C[Rd] = CPU[Rt] */
	Validate(&CPU_reg[rt(instr)], rtVal);
	GTE_ctrl_reg[rd(instr)] = CPU_reg[rt(instr)];
	GTE_ctrl_reg[rd(instr)].value = rdVal;
}

/* ============================================================
 * Memory Access
 * ============================================================ */
/* The game averages the signed halves independently. The tracked
 * ADD/SRA pair carries the first operand's depth and vertex ID. */
static void pgxp_picture_midpoint(uint32_t action, uint32_t addr)
{
	const PGXP_value *a = &CPU_reg[1 + ((action >> 2) & 3)];
	const PGXP_value *b = &CPU_reg[1 + (action & 3)];
	if ((a->flags & b->flags & VALID_012) == VALID_012 &&
	    PGXP_PictureFresh(a->count) && PGXP_PictureFresh(b->count))
	{
		int x = (int16_t)a->value + (int16_t)b->value;
		int y = (int16_t)(a->value >> 16) + (int16_t)(b->value >> 16);
		PGXP_value v = *a;
		v.x = (a->x + b->x) * 0.5f;
		v.y = (a->y + b->y) * 0.5f;
		v.value = (uint16_t)(x >> 1) | ((uint32_t)(y >> 1) << 16);
		WriteMem(&v, addr);
	}
	else
		PGXP_InvalidateMem(addr);
}

/* Keep the projection's own screen word, even when the game shifts
 * it to make room for clip flags. MTC2 and the GPU independently
 * check the unpacked word before using it. */
void PGXP_PictureMove(uint32_t action, uint32_t reg, uint32_t addr, uint32_t value)
{
	PGXP_value *v;
	if (action & PATCH_MANAGER_SXY_CAPTURE)
	{
		CPU_reg[action & 31] = SXY2;
		return;
	}
	if (addr & 3)
		return;
	if (action & PATCH_MANAGER_SXY_MIDPOINT)
	{
		pgxp_picture_midpoint(action, addr - 4);
		return;
	}
	if (action >= PATCH_MANAGER_SXY_FIRST && action < PATCH_MANAGER_SXY_FIRST + 3)
	{
		PGXP_PictureStore(12 + action - PATCH_MANAGER_SXY_FIRST, value, addr);
		return;
	}
	if (action == PATCH_MANAGER_SXY_SCREEN)
	{
		PGXP_value p = PGXP_value_zero;
		/* A screen intersection has no projected depth. Keep its exact
		 * word so picture lookup cannot choose another object's depth. */
		p.value = value;
		p.count = PGXP_VertexPushCount();
		p.x = (int16_t)value;
		p.y = (int16_t)(value >> 16);
		WriteMem(&p, addr);
		return;
	}
	if (action == PATCH_MANAGER_SXY_SET_X || action == PATCH_MANAGER_SXY_SHIFT_Y)
	{
		PGXP_value p;
		v = ReadMem(addr);
		if (!v || (v->flags & VALID_012) != VALID_012 || !PGXP_PictureFresh(v->count) ||
		    (action == PATCH_MANAGER_SXY_SHIFT_Y &&
		     value - v->value != 0x10000u && v->value - value != 0x10000u))
		{
			PGXP_InvalidateMem(addr);
			return;
		}
		p = *v;
		if (action == PATCH_MANAGER_SXY_SET_X)
		{
			p.x = (int16_t)value;
			p.value = (v->value & 0xffff0000u) | (uint16_t)value;
		}
		else
		{
			p.y += value - v->value == 0x10000u ? 1.f : -1.f;
			p.value = value;
		}
		WriteMem(&p, addr);
		return;
	}
	if (action == PATCH_MANAGER_SXY_LOAD)
	{
		v = ReadMem(addr);
		if (v && PGXP_PictureFresh(v->count))
			CPU_reg[reg] = *v;
		else
			CPU_reg[reg].flags = 0;
		return;
	}

	v = action == PATCH_MANAGER_SXY_STORE ? &CPU_reg[reg] : &SXY2;
	if ((v->flags & VALID_012) != VALID_012 || !PGXP_PictureFresh(v->count))
		PGXP_InvalidateMem(addr);
	else if (action == PATCH_MANAGER_SXY_OFFSET)
	{
		/* Billboard corners are integer offsets from one projection.
		 * Shift them together, keeping the centre's depth. */
		PGXP_value corner = *v;
		corner.x += (int16_t)value - (int16_t)v->value;
		corner.y += (int16_t)(value >> 16) - (int16_t)(v->value >> 16);
		corner.value = value;
		WriteMem(&corner, addr);
	}
	else if (v->value == value || (action == PATCH_MANAGER_SXY_PROJECT &&
	         (v->value << 5) == (value & ~31u)))
		WriteMem(v, addr);
	else
		PGXP_InvalidateMem(addr);
}

/* A marked emitter needs the exact projected corner for winding.
 * The picture's screen-word fallback has no such identity. */
void PGXP_PictureSXY(uint32_t reg, uint32_t value, uint32_t source)
{
	PGXP_value v = PGXP_value_zero;
	float x, y, z;
	if (reg < 12 || reg > 15)
		return;
	if (PGXP_PrecisePicture() && source)
	{
		const PGXP_value *m = &CPU_reg[source];
		if ((m->flags & VALID_012) == VALID_012 && m->value == value &&
		    PGXP_PictureFresh(m->count))
		{
			PGXP_MTC2_int(m, reg);
			return;
		}
	}
	v.value = value;
	if (PGXP_PictureLatest(value, &x, &y, &z))
	{
		v.x = x;
		v.y = y;
		v.z = (PGXP_GetModes() & PGXP_TEXTURE_CORRECTION) ? z : 1.f;
	}
	else
		v.flags = 0;
	PGXP_MTC2_int(&v, reg);
}

/* PGXP_MODE_PATCH: a screen position stored from the GTE (SWC2 of
 * SXY0..SXY2) takes its precise vertex to memory with it, as PGXP's
 * memory mode has it, and the GPU finds it there when the word is sent
 * as a polygon's corner. Nothing else is followed: a word that reaches
 * its polygon another way is looked up in the picture's table */
void PGXP_PictureStore(uint32_t reg, uint32_t value, uint32_t addr)
{
	if (reg < 12 || reg > 14)
		return;
	Validate(gte_data(reg), value);
	WriteMem(gte_data(reg), addr);
}

/* ... and loaded again from where one was stored (LWC2 to SXY0..SXYP),
 * the register has its vertex back. From anywhere else, it is the one
 * the picture last projected with the word */
void PGXP_PictureLoad(uint32_t reg, uint32_t value, uint32_t addr)
{
	const PGXP_value *m;
	if (reg < 12 || reg > 15)
		return;
	m = ValidateAndBorrowMem(addr, value);
	if ((m->flags & VALID_01) == VALID_01 && m->value == value
			&& PGXP_PictureFresh(m->count))
		PGXP_MTC2_int(m, reg);
	else
		PGXP_PictureSXY(reg, value, 0);
}

void	PGXP_GTE_LWC2(uint32_t instr, uint32_t rtVal, uint32_t addr)
{
	/* GTE_D[Rt] = Mem[addr], the entry lent */
	PGXP_MTC2_int(ValidateAndBorrowMem(addr, rtVal), rt(instr));
}

void	PGXP_GTE_SWC2(uint32_t instr, uint32_t rtVal, uint32_t addr)
{
	/*  Mem[addr] = GTE_D[Rt] */
	PGXP_value *value = PGXP_ReadDataRegister(rt(instr));
	Validate(value, rtVal);
	WriteMem(value, addr);
}

/* --- Transform-range instrumentation; see pgxp_gte.h ----------------
 * Compiled out unless built with -DPGXP_DIAG=1. */
#if PGXP_DIAG

uint64_t pgxp_z_total;
uint64_t pgxp_z_ceiling;
double   pgxp_z_ceiling_max;

void PGXP_GetTransformStats(uint64_t stats[3])
{
	stats[0] = pgxp_z_total;
	stats[1] = pgxp_z_ceiling;
	stats[2] = (uint64_t)pgxp_z_ceiling_max;
}

void PGXP_DiagDump(void)
{
	static int   diag_state = -1;
	uint32_t     vc[7];
	double       sat_pct;

	if (diag_state < 0)
		diag_state = getenv("BEETLE_PGXP_DIAG") ? 1 : 0;
	if (!diag_state || !log_cb)
		return;

	sat_pct = pgxp_z_total
		? (100.0 * (double)pgxp_z_ceiling / (double)pgxp_z_total)
		: 0.0;

	/* The two numbers the ceiling decision turns on: how much geometry
	 * saturates, and how far past 0xFFFF it actually reaches.  A max
	 * barely above 65535 means lifting the ceiling buys nothing; a max
	 * an order of magnitude past it means the clamp is folding real
	 * depth range onto one plane. */
	log_cb(RETRO_LOG_INFO,
		"[pgxp_diag] transforms %llu | Z at ceiling %llu (%.4f%%) | max pre-clamp Z %.0f\n",
		(unsigned long long)pgxp_z_total,
		(unsigned long long)pgxp_z_ceiling,
		sat_pct,
		pgxp_z_ceiling_max);

	PGXP_GetVertexCacheStats(vc);
	if (vc[0] || vc[3])
		log_cb(RETRO_LOG_INFO,
			"[pgxp_diag] vcache w=%u amb=%u retired=%u | r=%u hit=%u stale=%u ambref=%u\n",
			vc[0], vc[1], vc[2], vc[3], vc[4], vc[5], vc[6]);
}

#endif /* PGXP_DIAG */

size_t PGXP_GTEStateSize(void)
{
	return sizeof(GTE_data_reg_mem) +
		sizeof(GTE_ctrl_reg_mem) +
		sizeof(sxy_ring) + sizeof(rgb_ring) +
		sizeof(sxy_head) + sizeof(rgb_head) +
		sizeof(pgxp_fog_ring) +
		sizeof(pgxp_fog_pending) +
		sizeof(pgxp_fog_pending_set) +
		sizeof(vertex_push_count) +
		sizeof(color_push_count);
}

void PGXP_GTEState(uint8_t *data, bool load)
{
	pgxp_state_copy(&data, &GTE_data_reg_mem, sizeof(GTE_data_reg_mem), load);
	pgxp_state_copy(&data, &GTE_ctrl_reg_mem, sizeof(GTE_ctrl_reg_mem), load);
	pgxp_state_copy(&data, &sxy_ring, sizeof(sxy_ring), load);
	pgxp_state_copy(&data, &rgb_ring, sizeof(rgb_ring), load);
	pgxp_state_copy(&data, &sxy_head, sizeof(sxy_head), load);
	pgxp_state_copy(&data, &rgb_head, sizeof(rgb_head), load);
	pgxp_state_copy(&data, &pgxp_fog_ring, sizeof(pgxp_fog_ring), load);
	pgxp_state_copy(&data, &pgxp_fog_pending, sizeof(pgxp_fog_pending), load);
	pgxp_state_copy(&data, &pgxp_fog_pending_set, sizeof(pgxp_fog_pending_set), load);
	pgxp_state_copy(&data, &vertex_push_count, sizeof(vertex_push_count), load);
	pgxp_state_copy(&data, &color_push_count, sizeof(color_push_count), load);
}
