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
*	pgxp_value.h
*	PGXP - Parallel/Precision Geometry Xform Pipeline
*
*	Created on: 07 Jun 2016
*      Author: iCatButler
***************************************************************************/

#ifndef _PGXP_VALUE_H_
#define _PGXP_VALUE_H_

#include <math.h>
#include <string.h>
#ifdef __SSE2__
#include <emmintrin.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif


#include "pgxp_types.h"

	typedef union {
#if defined(MSB_FIRST)
		struct { uint8_t h3, h2, h, l; } b;
		struct { int8_t h3, h2, h, l; } sb;
		struct { uint16_t h, l; } w;
		struct { int16_t h, l; } sw;
#else
		struct { uint8_t l, h, h2, h3; } b;
		struct { uint16_t l, h; } w;
		struct { int8_t l, h, h2, h3; } sb;
		struct { int16_t l, h; } sw;
#endif
		uint32_t d;
		int32_t sd;
	} psx_value;

	typedef enum
	{
		UNINITIALISED = 0,
		INVALID_PSX_VALUE = 1,
		INVALID_ADDRESS = 2,
		INVALID_BITWISE_OP = 3,
		DIVIDE_BY_ZERO = 4,
		INVALID_8BIT_LOAD = 5,
		INVALID_8BIT_STORE = 6
	} PGXP_error_states;

	typedef enum
	{
		VALID_HALF = (1 << 0)
	} PGXP_half_flags;

	//typedef enum
	//{
#define NONE	 0
#define ALL		 0xFFFFFFFF
#define VALID	 1
#define VALID_0  (VALID << 0)
#define VALID_1  (VALID << 8)
#define VALID_2  (VALID << 16)
#define VALID_3  (VALID << 24)
#define VALID_01  (VALID_0 | VALID_1)
#define VALID_012  (VALID_0 | VALID_1 | VALID_2)
#define VALID_ALL  (VALID_0 | VALID_1 | VALID_2 | VALID_3)
/* RGB channels are not packed coordinate halves or a geometry depth. */
#define PGXP_COLOR (1u << 25)
/* A projected SZ3 scalar, and that same scalar after the guest's SRL 4.
 * count and z identify its SXY partner. gFlags holds the native depth. */
#define PGXP_DEPTH_SCALAR (1u << 26)
#define PGXP_DEPTH_SCALED (1u << 27)
#define PGXP_DEPTH_TAGS (PGXP_DEPTH_SCALAR | PGXP_DEPTH_SCALED)
/* A lossless short SLL of a packed screen position. The width travels
 * with both halves through full-word copies until an inverse SRA. */
#define PGXP_XY_SHIFT_BITS 28
#define PGXP_XY_SHIFT_MASK (15u << PGXP_XY_SHIFT_BITS)
/* A halfword store can supply one coordinate of a projection. Until
 * its partner arrives, z and count belong to that half only. */
#define PGXP_HALF_X (1u << 17)
#define PGXP_HALF_Y (1u << 18)
#define PGXP_HALF_DEPTH (PGXP_HALF_X | PGXP_HALF_Y)
/* A clipped UV word belongs to the projection with the same count.
 * Neither half is a screen coordinate. */
#define PGXP_UV (1u << 19)
/* An endpoint projected for a two-point line, carried by its SXY store. */
#define PGXP_LINE (1u << 20)
#define PGXP_VALUE_TAGS (PGXP_LINE | PGXP_UV | PGXP_COLOR | PGXP_DEPTH_TAGS | PGXP_XY_SHIFT_MASK | PGXP_HALF_DEPTH)
#define INV_VALID_ALL  (ALL ^ (VALID_ALL | PGXP_VALUE_TAGS))
//} PGXP_value_flags;

        static const PGXP_value PGXP_value_invalid_address = { 0.f, 0.f, 0.f, {0}, 0, 0, INVALID_ADDRESS, 0, 0 };
        static const PGXP_value PGXP_value_zero = { 0.f, 0.f, 0.f, {VALID_01}, 0, 0, 0, 0, 0 };

	/* The renderer interprets screen coordinates as signed 11-bit
	 * values. Extend that wrapping to 16.16 so the fractional position
	 * survives when a guest loads or computes a wrapped SXY word. */
	static inline float PGXP_WrapScreenCoordinate(float coordinate)
	{
		/* (times a power of two and cut to a whole number no bit of a
		 * float is lost) */
		const float whole = coordinate * 65536.f;
		double fixed;
		uint32_t bits;

		if (whole >= -2147483648.f && whole < 2147483648.f)
		{
			bits = (uint32_t)(int32_t)whole & 0x07ffffffu;
			return ((int32_t)(bits ^ 0x04000000u) - 0x04000000) / 65536.f;
		}
		fixed = (double)coordinate * 65536.0;

		if (!isfinite(fixed))
			return NAN;
		fixed = fmod(fixed, 134217728.0);
		bits = (uint32_t)(int32_t)fixed & 0x07ffffffu;
		return ((int32_t)(bits ^ 0x04000000u) - 0x04000000) / 65536.f;
	}

#ifdef __SSE2__
	/* That of two at once, in the lower half */
	static inline __m128 PGXP_WrapScreenPair(float x, float y)
	{
		const __m128i none  = _mm_set1_epi32((int)0x80000000u);
		const __m128i whole = _mm_cvttps_epi32(_mm_mul_ps(
				_mm_unpacklo_ps(_mm_set_ss(x), _mm_set_ss(y)),
				_mm_set1_ps(65536.f)));
		/* (what does not fit in 32 bits is as none) */
		if (_mm_movemask_epi8(_mm_cmpeq_epi32(whole, none)) & 0xff)
			return _mm_unpacklo_ps(
					_mm_set_ss(PGXP_WrapScreenCoordinate(x)),
					_mm_set_ss(PGXP_WrapScreenCoordinate(y)));
		/* cut to 27 bits with their sign */
		return _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(
					_mm_slli_epi32(whole, 5), 5)),
				_mm_set1_ps(1.f / 65536.f));
	}
#endif

	void	SetValue(PGXP_value *pV, uint32_t psxV);
	void	MakeValid(PGXP_value *pV, uint32_t psxV);

	static inline void MakeValidIfNeeded(PGXP_value *pV, uint32_t psxV)
	{
		psx_value psx;
		psx.d = psxV;
		/* A geometry calculation must not reinterpret or destroy a live RGB
		 * source. Its coordinate validity stays clear, forcing native fallback. */
		if (pV->flags & PGXP_COLOR)
			return;
		if (VALID_01 != (pV->flags & VALID_01))
		{
			pV->x = psx.sw.l;
			pV->y = psx.sw.h;
			pV->z = 0.f;
			pV->flags |= VALID_01;
			pV->value = psx.d;
		}
	}

	/* Hot-path validators - inline at every call site (43+
	 * Validate() and MaskValidate() invocations in pgxp_cpu.c
	 * alone, one or two per PGXP-tagged CPU instruction).
	 * Bodies are tiny (~3 RISC ops); the cross-TU call setup was
	 * larger than the work being done. */
	static inline void Validate(PGXP_value *pV, uint32_t psxV)
	{
		/* assume pV is not NULL */
		if (pV->value != psxV)
			pV->flags &= INV_VALID_ALL;
	}

	static inline void MaskValidate(PGXP_value *pV, uint32_t psxV, uint32_t mask, uint32_t validMask)
	{
		/* assume pV is not NULL */
		if ((pV->value & mask) != (psxV & mask))
			pV->flags &= ALL ^ (validMask | PGXP_VALUE_TAGS);
	}

	/* A PGXP_value while an instruction works on it. The next instruction
	 * reads what this one stores a field at a time, and a wide load of what
	 * was just stored in parts waits for all of them: values are loaded and
	 * stored by field, and in between are in the host's registers, where
	 * compilers do not keep a type with a union in it. flags has the bytes
	 * of compFlags, tail is gFlags, lFlags and hFlags. */
	typedef struct
	{
		float    x, y, z;
		uint32_t flags, count, value, tail;
	} PGXP_fields;

#define PGXP_FLAGS_0  0x000000ffu
#define PGXP_FLAGS_1  0x0000ff00u
#define PGXP_FLAGS_01 0x0000ffffu
#define PGXP_FLAGS_2  0x00ff0000u
#ifdef MSB_FIRST
#define PGXP_TAIL_G 16
#define PGXP_TAIL_L 8
#define PGXP_TAIL_H 0
#else
#define PGXP_TAIL_G 0
#define PGXP_TAIL_L 16
#define PGXP_TAIL_H 24
#endif
#define PGXP_TAIL_LOW  (0xffu << PGXP_TAIL_L)
#define PGXP_TAIL_HIGH (0xffu << PGXP_TAIL_H)
#define PGXP_TAIL_DEPTH (0xffffu << PGXP_TAIL_G)
#define PGXP_HALF_LOW  ((uint32_t)VALID_HALF << PGXP_TAIL_L)
#define PGXP_HALF_HIGH ((uint32_t)VALID_HALF << PGXP_TAIL_H)

	static inline PGXP_fields PGXP_Get(const PGXP_value *pV)
	{
		PGXP_fields f;
		f.x     = pV->x;
		f.y     = pV->y;
		f.z     = pV->z;
		f.flags = pV->flags;
		f.count = pV->count;
		f.value = pV->value;
		memcpy(&f.tail, &pV->gFlags, sizeof(f.tail));
		return f;
	}

	static inline void PGXP_Put(PGXP_value *pV, PGXP_fields f)
	{
		pV->x     = f.x;
		pV->y     = f.y;
		pV->z     = f.z;
		pV->flags = f.flags;
		pV->count = f.count;
		pV->value = f.value;
		memcpy(&pV->gFlags, &f.tail, sizeof(f.tail));
	}

	/* *dest = *source, of another native value */
	static inline void PGXP_PutAs(PGXP_value *dest, const PGXP_value *source,
			uint32_t psxV)
	{
		PGXP_fields f = PGXP_Get(source);
		f.value = psxV;
		PGXP_Put(dest, f);
	}

	uint32_t		ValueToTolerance(PGXP_value *pV, uint32_t psxV, float tolerance);

	/* Wrap signed 16.16 values without aliasing or overflowing a conversion.
	 * Keep these small arithmetic helpers visible to their hot callers. */
	static inline double f16Sign(double in)
	{
		uint32_t u;
		int32_t s;
		if (!(fabs(in) < 140737488355328.0))
		{
			if (!isfinite(in))
				return 0.0;
			in = fmod(in, 65536.0);
		}
		u = (uint32_t)(int64_t)(in * 65536.0);
		memcpy(&s, &u, sizeof(s));
		return (double)s / 65536.0;
	}

	static inline double f16Unsign(double in)
	{
		return in >= 0.0 ? in : in + 65536.0;
	}

	double fu16Trunc(double in);
	static inline double f16Overflow(double in)
	{
		return floor(in / 65536.0);
	}

	typedef union
	{
		struct
		{
			int16_t x;
			int16_t y;
		};
		struct
		{
			uint16_t ux;
			uint16_t uy;
		};
		uint32_t word;
	} low_value;

#ifdef __cplusplus
}
#endif


#endif//_PGX_VALUE_H_
