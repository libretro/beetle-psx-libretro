/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Copyright (C) 2016-2021 Paul Cercueil <paul@crapouillou.net>
 */

#ifndef __LIGHTREC_H__
#define __LIGHTREC_H__

#ifdef __cplusplus
#define _Bool bool
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#   ifdef lightrec_EXPORTS
#	define __api __declspec(dllexport)
#   elif !defined(LIGHTREC_STATIC)
#	define __api __declspec(dllimport)
#   else
#	define __api
#   endif
#elif __GNUC__ >= 4
#   define __api __attribute__((visibility ("default")))
#else
#   define __api
#endif

#ifndef __cnst
#   ifdef __GNUC__
#	define __cnst __attribute__((const))
#   else
#	define __cnst
#   endif
#endif
#ifndef __pure
#   ifdef __GNUC__
#	define __pure __attribute__((pure))
#   else
#	define __pure
#   endif
#endif

typedef uint64_t u64;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t  u8;

typedef int64_t s64;
typedef int32_t s32;
typedef int16_t s16;
typedef int8_t  s8;

struct lightrec_state;
struct lightrec_mem_map;

/* Exit flags */
#define LIGHTREC_EXIT_NORMAL	(0)
#define LIGHTREC_EXIT_CHECK_INTERRUPT	(1 << 0)
#define LIGHTREC_EXIT_BREAK	(1 << 1)
#define LIGHTREC_EXIT_SYSCALL	(1 << 2)
#define LIGHTREC_EXIT_SEGFAULT	(1 << 3)
#define LIGHTREC_EXIT_NOMEM	(1 << 4)
#define LIGHTREC_EXIT_UNKNOWN_OP	(1 << 5)
#define LIGHTREC_EXIT_CODE_INV	(1 << 6)

/* Unsafe optimizations flags */
#define LIGHTREC_OPT_INV_DMA_ONLY	(1 << 0)
#define LIGHTREC_OPT_SP_GP_HIT_RAM	(1 << 1)

/* The length the map PSX_MAP_PATCH has, while it has one */
#define LIGHTREC_PATCH_MEM_SIZE	0x200000

enum psx_map {
	PSX_MAP_KERNEL_USER_RAM,
	PSX_MAP_BIOS,
	PSX_MAP_SCRATCH_PAD,
	PSX_MAP_PARALLEL_PORT,
	PSX_MAP_HW_REGISTERS,
	PSX_MAP_CACHE_CONTROL,
	PSX_MAP_MIRROR1,
	PSX_MAP_MIRROR2,
	PSX_MAP_MIRROR3,
	PSX_MAP_CODE_BUFFER,
	PSX_MAP_PPORT_MIRROR,
	/* Memory the emulator maps past the RAM mirrors for code and data of
	 * its own (0x00800000, LIGHTREC_PATCH_MEM_SIZE): no length while
	 * unmapped */
	PSX_MAP_PATCH,

	PSX_MAP_UNKNOWN,
};

struct lightrec_mem_map_ops {
	void (*sb)(struct lightrec_state *, u32 opcode,
		   void *host, u32 addr, u32 data);
	void (*sh)(struct lightrec_state *, u32 opcode,
		   void *host, u32 addr, u32 data);
	void (*sw)(struct lightrec_state *, u32 opcode,
		   void *host, u32 addr, u32 data);
	u8 (*lb)(struct lightrec_state *, u32 opcode, void *host, u32 addr);
	u16 (*lh)(struct lightrec_state *, u32 opcode, void *host, u32 addr);
	u32 (*lw)(struct lightrec_state *, u32 opcode, void *host, u32 addr);
	u32 (*lwu)(struct lightrec_state *, u32 opcode, void *host, u32 addr);
};

struct lightrec_mem_map {
	u32 pc;
	u32 length;
	void *address;
	const struct lightrec_mem_map_ops *ops;
	const struct lightrec_mem_map *mirror_of;
};

enum lightrec_load_action {
	LIGHTREC_LOAD_SAVE,
	LIGHTREC_LOAD_DEFER,
	LIGHTREC_LOAD_COMMIT,
	LIGHTREC_LOAD_CANCEL,
	LIGHTREC_LOAD_DISCARD,
};

#if defined(__ANDROID__) && defined(__aarch64__)
#define LIGHTREC_HAS_LIVE_PGXP_ALU 1
#else
#define LIGHTREC_HAS_LIVE_PGXP_ALU 0
#endif

/* Direct PGXP shadow handlers for common JIT arithmetic. */
struct lightrec_pgxp_alu_ops {
	void (*add)(u32 instr, u32 result, u32 rs, u32 rt);
	void (*sub)(u32 instr, u32 result, u32 rs, u32 rt);
	void (*bit_or)(u32 instr, u32 result, u32 rs, u32 rt);
	void (*bit_and)(u32 instr, u32 result, u32 rs, u32 rt);
	void (*slt)(u32 instr, u32 result, u32 rs, u32 rt);
	void (*lui)(u32 instr, u32 result);
	void (*addi)(u32 instr, u32 result, u32 rs);
	void (*andi)(u32 instr, u32 result, u32 rs);
	void (*sll)(u32 instr, u32 result, u32 rt);
	void (*srl)(u32 instr, u32 result, u32 rt);
	void (*sra)(u32 instr, u32 result, u32 rt);
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	void (*sllv)(u32 instr, u32 result, u32 operand, u32 other);
	void (*srlv)(u32 instr, u32 result, u32 operand, u32 other);
	void (*srav)(u32 instr, u32 result, u32 operand, u32 other);
	void (*bit_xor)(u32 instr, u32 result, u32 operand, u32 other);
	void (*bit_nor)(u32 instr, u32 result, u32 operand, u32 other);
	void (*ori)(u32 instr, u32 result, u32 operand);
	void (*xori)(u32 instr, u32 result, u32 operand);
#endif
};

/* Where PGXP keeps what it follows, for the loads and stores that have
 * nothing for it (LB, LBU, LH, LHU, LW, SB, SH and SW in RAM, the
 * scratchpad and patch memory) to be inline. A word with no value has its
 * bit clear in words, RAM's from bit 0 on, and a register
 * that has none has no bit set in its flags; what is loaded has none then.
 * For a halfword load it is a whole number with no lower half: half_flags,
 * the number, and what its upper half is, 0.0 or -1.0.
 *
 * A move between a register and the GTE's, and one from a register to
 * another, takes all there is along but the flags to drop.
 *
 * SWC2 in RAM and the scratchpad leaves the register's value there: an entry
 * of a register's size per word, in an order of its own in each, with the bit
 * of words set, and entry_changed, a byte per 1 << changed_shift of those
 * bits, 1 as for any change of one. The registers of the GTE's FIFOs are at
 * sxy and rgb, three each, the first being the one that the word at sxy_first
 * and rgb_first says. */
struct lightrec_pgxp_plain {
	const u32 *words;
	u32 scratch, patch;	/* the first bits of these */
	void *regs;		/* guest register 0's */
	u32 stride;		/* bytes from one's to the next's */
	u32 flags, count, value, upper;	/* offsets there, 32 bits each */
	u32 low_flags;		/* of flags: those of the lower half */
	u32 half_flags;
	void *gte_data, *gte_ctrl;	/* the GTE's registers, as regs: of the
					 * data registers not 12..15, 20..22,
					 * nor those that are not storage */
	u32 mfc2_drop, mtc2_drop;
	void *ram_entries, *scratch_entries;
	u8 *entry_changed;
	u32 changed_shift;
	void *sxy, *rgb;
	const u32 *sxy_first, *rgb_first;
};

#define LIGHTREC_WAIT_NO_VALUE 0x10000

struct lightrec_ops {
	void (*cop2_notify)(struct lightrec_state *state, u32 op, u32 data);
	/* cop2_notify is wanted only for moves of the data registers 12..15
	 * (SXY0..SXYP): the other registers' moves stay inline */
	_Bool cop2_notify_sxy;
	/* Optional: an LWC2 has loaded data from addr. With either of these
	 * two set, the moves they are told of (SWC2 of the data registers
	 * 12..14, LWC2 to 12..15) take the generic path */
	void (*cop2_load)(struct lightrec_state *state, u32 op, u32 addr,
			  u32 data);
	/* Optional: an SWC2 stores data at addr */
	void (*cop2_store)(struct lightrec_state *state, u32 op, u32 addr,
			   u32 data);
	/* Optional observation of selected LW/SW/SH and MFC2 transfers.
	 * At compile time return a six-bit action (zero skips it). At run
	 * time the observer receives the action and register, plus address
	 * and store value for memory transfers. The instruction still runs. */
	u32 (*sxy_select)(u32 pc, u32 op);
	void (*sxy_move)(u32 action, u32 reg, u32 addr, u32 value);
	void (*cop2_op)(struct lightrec_state *state, u32 op);
	void (*enable_ram)(struct lightrec_state *state, _Bool enable);
	_Bool (*hw_direct)(u32 kaddr, _Bool is_write, u8 size);
	/* Optional: a loop that does nothing but wait loads from kaddr. What
	 * it finds there is the same up to a cycle count: no more than *until,
	 * lowered to it. Returns the cycles the load takes besides the
	 * opcode's own, 0 only for memory, which nothing writes before the
	 * code stops, or -1 for a load that has to be made each time. The
	 * last of those cycles is after the load. *value is given the word at
	 * kaddr as a load finds it now; where only a load can say, the return
	 * value has LIGHTREC_WAIT_NO_VALUE set. With it a loop goes to its
	 * last turn before that cycle count at once, and leaves everything as
	 * if it had been run. */
	s32 (*wait_load)(struct lightrec_state *state, u32 kaddr, u32 *until,
			 u32 *value);
	void (*code_inv)(void *addr, u32 len);
	/* The code buffer's address is where its code runs. Where that cannot
	 * be written to, this is how much further on it is written, and
	 * code_inv makes what was written there run: a worker calls it with
	 * the code it compiled. Needs a lightning with JIT_CODE_WRITE. */
	intptr_t code_write_offset;
	/* When non-NULL, the recompiler and the interpreter call this for
	 * each non-memory CPU op *before* it executes, so a host (e.g.
	 * beetle-psx PGXP CPU mode) can keep its per-register precision
	 * metadata up to date under either backend.  instr is always a
	 * plain MIPS encoding: lightrec's meta opcodes are mapped back to
	 * the instruction they replaced.  rs/rt are the pre-op source
	 * values; rd (or hi/lo for MULT/DIV/MTHI/MTLO) is the result the
	 * op will produce, computed by lightrec from those sources.  addr
	 * is unused (0) since loads and stores are reported through the
	 * memory-map ops.  Set this only while PGXP CPU tracking is enabled;
	 * leaving it NULL keeps the fast path. */
	void (*pgxp_cpu)(struct lightrec_state *state, u32 instr,
			 u32 rd, u32 rs, u32 rt, u32 hi, u32 lo, u32 addr);
	/* Optional exact-copy hook for `addu rd, rs, $zero`. The native result
	 * equals the source for this architectural identity, so only the
	 * destination value needs to cross the callback boundary. */
	void (*pgxp_addu_identity)(struct lightrec_state *state, u32 instr,
				    u32 value);
	/* Optional metadata observer for deferred or cancelled loads. Ordinary
	 * loads use only the existing memory/coprocessor callbacks. */
	void (*load_delay)(struct lightrec_state *state, u32 reg, u32 value,
			   enum lightrec_load_action action);
	/* Original effective address and source store value or merged load value.
	 * Word callbacks see aligned addresses and cannot reconstruct these. */
	void (*unaligned_access)(struct lightrec_state *state, u32 opcode,
				u32 addr, u32 value);
	/* Optional preselected handlers for the lifetime of this instance.
	 * Requires pgxp_cpu as the generic fallback. */
	const struct lightrec_pgxp_alu_ops *pgxp_alu;
	/* Optional JIT counterparts of cop2_notify for ordinary data
	 * transfers. Both values passed to a handler are the native word. */
	void (*pgxp_mfc2)(u32 instr, u32 result, u32 source);
	void (*pgxp_mtc2)(u32 instr, u32 result, u32 source);
	/* Optional, where RAM's callbacks do no more than this of an access
	 * that has nothing for PGXP: all the others are called for */
	const struct lightrec_pgxp_plain *pgxp_plain;
};

struct lightrec_registers {
	u32 gpr[34];
	u32 cp0[32];
	u32 cp2d[32];
	u32 cp2c[32];
};

__api struct lightrec_state *lightrec_init(char *argv0,
					   const struct lightrec_mem_map *map,
					   size_t nb,
					   const struct lightrec_ops *ops);

__api void lightrec_destroy(struct lightrec_state *state);

__api u32 lightrec_execute(struct lightrec_state *state,
			   u32 pc, u32 target_cycle);
__api u32 lightrec_run_interpreter(struct lightrec_state *state,
				   u32 pc, u32 target_cycle);

__api void lightrec_invalidate(struct lightrec_state *state, u32 addr, u32 len);
__api void lightrec_invalidate_all(struct lightrec_state *state);
/* Registers and memory are another moment's: the loop that waited may not */
__api void lightrec_forget_wait(struct lightrec_state *state);

/* True if the written address lies inside a cached block installed in
 * the code LUT. Custom mem_map_ops store handlers must perform the same
 * check the default handlers do before skipping invalidation in
 * DMA-only invalidation mode. */
__api _Bool lightrec_store_hits_code(struct lightrec_state *state, u32 addr);

/* Tells the emulator of the first store to each 4 KiB page of RAM, before
 * it is made: first_store(addr), addr in the page (physical), which has to
 * call lightrec_unwatch_ram() on it. Only in a state made with patch
 * memory; false where it cannot be. Every way a store is made asks: the
 * emitted ones by the bit they test for cached code, set for all of a page
 * that is watched. */
__api _Bool lightrec_watch_ram(struct lightrec_state *state,
			       void (*first_store)(u32 addr));
/* The page addr is in is not watched any more; all of them */
__api void lightrec_unwatch_ram(struct lightrec_state *state, u32 addr);
__api void lightrec_unwatch_ram_all(struct lightrec_state *state);
/* For mem_map_ops store handlers, before the store */
__api void lightrec_store_watched(struct lightrec_state *state, u32 addr);

__api void lightrec_set_exit_flags(struct lightrec_state *state, u32 flags);
__api u32 lightrec_exit_flags(struct lightrec_state *state);

__api void lightrec_set_unsafe_opt_flags(struct lightrec_state *state, u32 flags);

__api __cnst struct lightrec_registers *
lightrec_get_registers(struct lightrec_state *state);

__api u32 lightrec_current_cycle_count(const struct lightrec_state *state);

/* The count itself, for callbacks. It does not move while the state lives. */
__api const u32 * lightrec_cycle_count(const struct lightrec_state *state);

/* The end of a callback's access: the count is set to cycles, and the block is
 * left at its end if stop is set. */
__api void lightrec_access_done(struct lightrec_state *state, u32 cycles,
				_Bool stop);
/* The run ends at cycles, where that is before what it was started for: a
 * callback's access may have put an event there. */
__api void lightrec_lower_target(struct lightrec_state *state, u32 cycles);
/* Cycle count at the last point where the running code checked its
 * cycle budget against the target (block entry or loop back-edge). */
__api u32 lightrec_last_check_cycle_count(const struct lightrec_state *state);
__api void lightrec_reset_cycle_count(struct lightrec_state *state, u32 cycles);
__api void lightrec_set_target_cycle_count(struct lightrec_state *state,
					   u32 cycles);
__api void lightrec_set_cycles_per_opcode(struct lightrec_state *state, u32 cycles);
__api void lightrec_set_mem_cycle_penalty(struct lightrec_state *state, u32 cycles);
/* Drops every compiled block, in place: nothing is allocated. */
__api void lightrec_free_all_code(struct lightrec_state *state);

/* Code the emulated machine's time does not pass in: blocks starting in
 * these ranges (at most four, n 0 for none) are interpreted and take no
 * cycles; the count stays where it was when such a block began, and goes
 * on from there after it (lightrec_reset_cycle_count() while one runs
 * moves that point). */
__api void lightrec_set_free_ranges(struct lightrec_state *state,
				    const u32 *lo, const u32 *len, unsigned int n);
/* A free range's block is being run; *cycle, the count it is run at */
/* Where the state says it is running a free block: 0 while it does not. It
 * stays there, for a look at every access. */
__api const u8 * lightrec_free_flag(const struct lightrec_state *state);

__api _Bool lightrec_in_free_block(const struct lightrec_state *state,
				   u32 *cycle);
/* lightrec_reset_cycle_count() from where a free range's block may be
 * running: the point its count goes on from moves too */
__api void lightrec_reset_free_cycle_count(struct lightrec_state *state,
					   u32 cycles);

#ifdef __cplusplus
};
#endif

#endif /* __LIGHTREC_H__ */
