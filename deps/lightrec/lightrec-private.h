/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Copyright (C) 2016-2021 Paul Cercueil <paul@crapouillou.net>
 */

#ifndef __LIGHTREC_PRIVATE_H__
#define __LIGHTREC_PRIVATE_H__

#include "lightning-wrapper.h"
#include "lightrec-config.h"
#include "disassembler.h"
#include "lightrec.h"
#include "optimizer.h"
#include "regcache.h"

#if ENABLE_THREADED_COMPILER
#include <stdatomic.h>
#endif

#ifdef _MSC_BUILD
#include <immintrin.h>
#endif

#include <inttypes.h>
#include <stdint.h>

#define X32_FMT "0x%08"PRIx32
#define PC_FMT "PC "X32_FMT

/* ARRAY_SIZE */
#include <retro_miscellaneous.h>
#include <retro_atomic.h>

#define GENMASK(h, l) \
	(((uintptr_t)-1 << (l)) & ((uintptr_t)-1 >> (__WORDSIZE - 1 - (h))))

#ifdef __GNUC__
#	define likely(x)       __builtin_expect(!!(x),1)
#	define unlikely(x)     __builtin_expect(!!(x),0)
#else
#	define likely(x)       (x)
#	define unlikely(x)     (x)
#endif

#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#	define LE32TOH(x)	__builtin_bswap32(x)
#	define HTOLE32(x)	__builtin_bswap32(x)
#	define LE16TOH(x)	__builtin_bswap16(x)
#	define HTOLE16(x)	__builtin_bswap16(x)
#else
#	define LE32TOH(x)	(x)
#	define HTOLE32(x)	(x)
#	define LE16TOH(x)	(x)
#	define HTOLE16(x)	(x)
#endif

#if HAS_DEFAULT_ELM
#define SET_DEFAULT_ELM(table, value) [0 ... ARRAY_SIZE(table) - 1] = value
#else
#define SET_DEFAULT_ELM(table, value) [0] = NULL
#endif

#if __has_attribute(__fallthrough__)
#	define fallthrough	__attribute__((__fallthrough__))
#else
#	define fallthrough	do {} while (0)  /* fallthrough */
#endif

#define container_of(ptr, type, member) \
	((type *)((void *)(ptr) - offsetof(type, member)))

#ifdef _MSC_BUILD
#	define popcount32(x)	__popcnt(x)
#	define clz32(x)		_lzcnt_u32(x)
#	define ctz32(x)		_tzcnt_u32(x)
#else
#	define popcount32(x)	__builtin_popcount(x)
#	define clz32(x)		__builtin_clz(x)
#	define ctz32(x)		__builtin_ctz(x)
#endif

/* Flags for (struct block *)->flags */
#define BLOCK_NEVER_COMPILE	BIT(0)
#define BLOCK_SHOULD_RECOMPILE	BIT(1)
#define BLOCK_FULLY_TAGGED	BIT(2)
#define BLOCK_IS_DEAD		BIT(3)
#define BLOCK_IS_MEMSET		BIT(4)
#define BLOCK_NO_OPCODE_LIST	BIT(5)
#define BLOCK_PRELOAD_PC	BIT(6)
/* In a range lightrec_set_free_ranges() gave: interpreted, at no cost */
#define BLOCK_FREE		BIT(7)

/* lightrec_state.in_free around a compiled free block's C calls */
#define LIGHTREC_IN_FREE_COMPILED	2

#define RAM_WINDOW_SIZE	0x800000
#define BIOS_SIZE	0x80000

/* The emulator's patch memory (PSX_MAP_PATCH): its code has LUT slots of
 * its own, after the BIOS's */
#define PATCH_MEM_BASE	0x00800000
#define PATCH_MEM_SIZE	LIGHTREC_PATCH_MEM_SIZE

/* patch memory's LUT slots, after the BIOS's, only in a state made with
 * patch memory mapped */
#define PATCH_LUT_SIZE	(PATCH_MEM_SIZE >> 2)

/* code_lut's entries in one of its parts (lut_used) */
#define LUT_PART_SHIFT	9

#define REG_LO 32
#define REG_HI 33
#define REG_TEMP (offsetof(struct lightrec_state, temp_reg) / sizeof(u32))

/* Definition of jit_state_t (avoids inclusion of <lightning.h>) */
struct jit_node;
struct jit_state;
typedef struct jit_state jit_state_t;

struct blockcache;
struct recompiler;
struct regcache;
struct opcode;
struct reaper;

struct u16x2 {
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	u16 h, l;
#else
	u16 l, h;
#endif
};

struct block {
	jit_state_t *_jit;
	struct opcode *opcode_list;
	void (*function)(void);
	const u32 *code;
	struct block *next;
	u32 pc;
	u32 hash;
	u32 precompile_date;
	unsigned int code_size;
	u16 nb_ops;
#if ENABLE_THREADED_COMPILER
	_Atomic u8 flags;
#else
	u8 flags;
#endif
	u8 reap_queued;	/* emulation thread only */
	/* (emulation thread only) How many times in a row the code there was
	 * written over soon after it was new, and the runs this one is
	 * interpreted for, where that is many, before it is compiled */
	u8 rewrites;
	u8 defer;
	u8 rec_slot;	/* emulation thread only: where in the recompiler's
			 * queue it, or one that has its code, was last */
};

struct lightrec_branch {
	struct jit_node *branch;
	u32 target;
};

struct lightrec_branch_target {
	struct jit_node *label;
	u32 offset;
};

enum c_wrappers {
	C_WRAPPER_RW,
	C_WRAPPER_RW_GENERIC,
	C_WRAPPER_MFC,
	C_WRAPPER_MTC,
	C_WRAPPER_CP,
	C_WRAPPER_CP2_GTE,
	C_WRAPPER_PGXP_CPU,
	C_WRAPPER_PGXP_ADDU_IDENTITY,
	C_WRAPPER_CP2_SXY,
	C_WRAPPER_PGXP_ADD,
	C_WRAPPER_PGXP_SUB,
	C_WRAPPER_PGXP_OR,
	C_WRAPPER_PGXP_ADDI,
	C_WRAPPER_PGXP_ANDI,
	C_WRAPPER_PGXP_SLL,
	C_WRAPPER_PGXP_SRL,
	C_WRAPPER_PGXP_SRA,
	C_WRAPPER_PGXP_MOV,
	C_WRAPPER_PGXP_AND,
	C_WRAPPER_PGXP_SLT,
	C_WRAPPER_PGXP_SLTU,
	C_WRAPPER_PGXP_LUI,
	C_WRAPPER_MEM_LB,
	C_WRAPPER_MEM_LBU,
	C_WRAPPER_MEM_LH,
	C_WRAPPER_MEM_LHU,
	C_WRAPPER_MEM_LW,
	C_WRAPPER_MEM_SB,
	C_WRAPPER_MEM_SH,
	C_WRAPPER_MEM_SW,
	C_WRAPPER_MEM_LWC2,
	C_WRAPPER_MEM_SWC2,
	C_WRAPPER_MEM_LWL,
	C_WRAPPER_MEM_LWR,
	C_WRAPPER_MEM_SWL,
	C_WRAPPER_MEM_SWR,
	C_WRAPPER_HW_LB,
	C_WRAPPER_HW_LBU,
	C_WRAPPER_HW_LH,
	C_WRAPPER_HW_LHU,
	C_WRAPPER_HW_LW,
	C_WRAPPER_HW_SB,
	C_WRAPPER_HW_SH,
	C_WRAPPER_HW_SW,
	C_WRAPPER_PGXP_MFC2,
	C_WRAPPER_PGXP_MTC2,
	C_WRAPPER_STORE_WATCHED,
	C_WRAPPER_WAIT_LOOP,
	C_WRAPPERS_COUNT,
};

/* The loads a loop that only waits can have, and what there is of one in
 * the word given to C_WRAPPER_WAIT_LOOP: the cycles of a turn, how many
 * loads, and its branch's address */
#define LIGHTREC_WAIT_LOADS 3
#define LIGHTREC_WAIT_CYCLES(x)	((x) & 0xff)
#define LIGHTREC_WAIT_NB(x)	(((x) >> 8) & 0x3)
#define LIGHTREC_WAIT_LOOP(cycles, nb, pc) \
	((cycles) | (nb) << 8 | ((pc) >> 2 & 0x1fffff) << 10 \
	 | ((pc) >> 28 & 1) << 31)

#define LIGHTREC_MAX_TARGETS 512

/* A finished compilation, written by the compiler into one of its
 * state's own buffers and lent to the emulation thread, which installs
 * it and gives it back. A NULL block is a request to flush the code
 * buffer. */
struct lightrec_compiled_target {
	u32 offset;
	void *address;
};

struct lightrec_compiled {
	struct lightrec_compiled *next;
	struct block *block;
	jit_state_t *oldjit;
	void *old_fn;
	void *new_fn;
	unsigned int old_code_size;
	unsigned int new_code_size;
	_Bool fully_tagged;
	u16 nb_tagged;		/* opcodes tagged as it compiled */
	/* Lent to the emulation thread (threaded only) */
	retro_atomic_int_t lent;
	unsigned int nb_targets;
	struct lightrec_compiled_target targets[LIGHTREC_MAX_TARGETS];
};

struct lightrec_cstate {
	struct lightrec_state *state;

	struct lightrec_branch local_branches[LIGHTREC_MAX_TARGETS];
	struct lightrec_branch_target targets[LIGHTREC_MAX_TARGETS];
	u16 movi_temp[32];
	/* The registers whose LUI waits in movi_temp for the opcode that
	 * makes the constant whole */
	u32 movi_pending;
	unsigned int nb_local_branches;
	unsigned int nb_targets;
	unsigned int cycles;

	struct regcache *reg_cache;

	/* Code arena this compiler state allocates from (threaded only). */
	unsigned int arena;

	_Bool no_load_delay;

	/* The block being compiled is a free range's: it counts no cycles,
	 * and is in free code for its C calls */
	_Bool free_block;

	/* The end being emitted is an exit's, which has no cycles left */
	_Bool exits;

	/* Results: a worker has one in flight while it fills the other */
	struct lightrec_compiled results[2];
};


#define CODE_PAGE_SHIFT	12

/* Code written over this often, within this many cycles of when it was new
 * (an eighth of a second), runs this often before it is compiled */
#define REWRITES_MANY	4
#define REWRITE_SOON	(1u << 22)
#define REWRITE_DEFER	48

/* Dispatcher argument bit alongside the delayed load's GPR index. */
#define LIGHTREC_LOAD_FROM_FREE BIT(5)

enum lightrec_load_target {
	LIGHTREC_LOAD_GPR,
	LIGHTREC_LOAD_TEMP,
	LIGHTREC_LOAD_UNUSED,
};

struct lightrec_state {
	struct lightrec_registers regs;
	u32 temp_reg;
	u32 curr_pc;
	u32 next_pc;
	uintptr_t wrapper_regs[NUM_TEMPS];
	u8 load_target;
	u32 current_cycle;
	u32 target_cycle;
	/* Where the run was to end, or since an access moved that nearer:
	 * target_cycle is also what ends a run before then */
	u32 run_target;
	u32 exit_flags;
	/* target_cycle minus the cycle count at the last point where the
	 * running code compared its cycle budget against the target: a
	 * block entry, a local loop back-edge, or an iteration of the C
	 * dispatcher loop. The frontend asks for it when a device needs
	 * to know which of its skipped events the old cadence would have
	 * run before an I/O access in the current block. */
	u32 check_cycle_delta;

	/* The last end of a turn of a loop that only waits (rec_wait_loop()):
	 * which loop, where it starts, its loads' addresses, and the cycle
	 * counts it was at and was to stop at. Before the first since compiled
	 * code was entered wait_loop is 0, and wait_cycle and wait_pc are
	 * where that was. */
	u32 wait_loop;
	u32 wait_target_pc;
	u32 wait_pc;
	u32 wait_addr[LIGHTREC_WAIT_LOADS];
	/* What the loads found, where wait_known says so: while they find it
	 * again the loop goes on */
	u32 wait_value[LIGHTREC_WAIT_LOADS];
	_Bool wait_known;
	u32 wait_until;
	u32 wait_cycle;
	u32 wait_target;
	/* Code that an access's tag has outdated ran: the block it is of, to
	 * be compiled again before code is next entered. A loop inside of a
	 * block is gone back to at an entry point of its own, and would never
	 * ask for it. */
	u32 stale_pc;
	_Bool stale;
	u32 old_cycle_counter;
	u32 cycles_per_op;
	u32 cycles_per_op_mem;
	u32 last_map_idx;
	void *c_wrapper;
	struct block *dispatcher, *c_wrapper_block;
#if LIGHTREC_HAS_LIVE_PGXP_ALU
	struct block *pgxp_live_wrapper;
#endif
	void *c_wrappers[C_WRAPPERS_COUNT];
	struct blockcache *block_cache;
	struct recompiler *rec;
	struct lightrec_cstate *cstate;
	struct reaper *reaper;
	void *tlsf;
	void (*eob_wrapper_func)(void);
	void (*interpreter_func)(void);
	void (*ds_check_func)(void);
	void (*memset_func)(void);
	void (*get_next_block)(void);
	struct lightrec_ops ops;
	unsigned int nb_precompile;
	unsigned int nb_compile;
	unsigned int nb_maps;
	const struct lightrec_mem_map *maps;
	uintptr_t offset_ram, offset_bios, offset_scratch, offset_io;
	u32 opt_flags;
	_Bool with_32bit_lut;
	_Bool mirrors_mapped;
	u32 ram_size;

	/* Number of cached blocks overlapping each RAM page. Maintained by
	 * the block cache; used to cheaply detect stores into pages that
	 * contain cached code, so that blocks whose interior is overwritten
	 * can be re-validated. */
	u16 *nb_blocks_in_page;

	/* Store opcode that triggered a LIGHTREC_EXIT_CODE_INV exit. */
	u32 code_inv_op;

	/* One bit per RAM word; set if the word lies inside a cached block
	 * that has been installed in the code LUT and not re-validated
	 * since. A compiled store opcode whose target word has its bit set
	 * exits the block with LIGHTREC_EXIT_CODE_INV so that the blocks
	 * overlapping the written address can be re-validated. Bits are set
	 * over a block's range when it is installed, and cleared in 4 KiB
	 * windows by the re-validation walk. */
	u32 *code_walk_map;

	/* Only in a state made while patch memory (PSX_MAP_PATCH) is mapped,
	 * NULL otherwise, and then nothing of patch memory is in the state:
	 * a byte per word of it (one load for the emitted store check),
	 * nonzero where a block registered in the code LUT covers the word.
	 * A store or a write by the emulator that hits one clears patch
	 * memory's LUT slots and this map; data stores there cost nothing
	 * more. */
	u8 *patch_code_map;

	/* lightrec_watch_ram(): while a page is watched its part of
	 * code_walk_map is all ones, and what belongs there is in
	 * code_walk_kept, as large as it. NULL without patch memory */
	u32 *code_walk_kept;
	u32 watched_pages[RAM_WINDOW_SIZE >> (CODE_PAGE_SHIFT + 5)];
	_Bool ram_watched;
	void (*first_store)(u32 addr);
	/* code_lut's entries: lightrec_lut_entries(), + PATCH_LUT_SIZE with patch
	 * memory */
	u32 code_lut_size;

	/* How a new block is entered in the cache, and how a block is
	 * interpreted: the functions that know the free ranges while there
	 * are any (lightrec_set_free_ranges) */
	void (*register_block)(struct blockcache *cache, struct block *block);
	u32 (*emulate_block)(struct lightrec_state *state,
			     struct block *block, u32 pc);

	/* Free ranges, and while a block of one is run, the cycle count it
	 * is run at */
	u32 free_lo[4];
	u32 free_len[4];
	unsigned int nb_free;
	/* In free code: 1 for an interpreted block (its time is
	 * free_cycle), LIGHTREC_IN_FREE_COMPILED around a compiled free
	 * block's C calls (its time is current_cycle: it counts none) */
	u8 in_free;
	u32 free_cycle;

	/* The parts of code_lut that have been written to since it was last
	 * cleared: a savestate's load clears those alone */
	u8 lut_used[(((RAM_WINDOW_SIZE + BIOS_SIZE + PATCH_MEM_SIZE) >> 2)
		     >> LUT_PART_SHIFT) + 1];

	void *code_lut[];
};

/* In a range lightrec_set_free_ranges() gave */
_Bool lightrec_pc_is_free(const struct lightrec_state *state, u32 pc);

#define lightrec_offset(ptr) \
	offsetof(struct lightrec_state, ptr)

u32 lightrec_rw(struct lightrec_state *state, union code op, u32 addr,
		u32 data, u32 *flags, struct block *block, u16 offset);

void lightrec_free_block(struct lightrec_state *state, struct block *block);

void remove_from_code_lut(struct blockcache *cache, struct block *block);

const struct lightrec_mem_map *
lightrec_get_map(struct lightrec_state *state, void **host, u32 kaddr);

static inline u32 kunseg(u32 addr)
{
	if (unlikely(addr >= 0xa0000000))
		return addr - 0xa0000000;
	else
		return addr &~ 0x80000000;
}

static inline u32 lightrec_lut_entries(u32 ram_size)
{
	return (ram_size + BIOS_SIZE) >> 2;
}

/* Whether a pc has an entry in the code LUT: one in RAM, patch memory or the
 * BIOS. The others would share theirs, so that a jump to where the bus has
 * nothing went on in the BIOS wherever that had been compiled. Code there is
 * interpreted, a block at a time (lightrec_precompile_block()). */
#define PC_REGION_BITS	0x5fffffff	/* KUSEG's, KSEG0's or KSEG1's */
#define PC_ODD_BITS	3		/* nor has one between two words */
#define PC_OUTSIDE_RAM	((PC_REGION_BITS & ~(RAM_WINDOW_SIZE - 1)) | PC_ODD_BITS)
#define PC_PATCH_BITS	((PC_REGION_BITS & ~(PATCH_MEM_SIZE - 1)) | PC_ODD_BITS)
#define PC_PATCH	BIT(23)
#define PC_BIOS_BITS	((PC_REGION_BITS & ~(BIOS_SIZE - 1)) | PC_ODD_BITS)
#define PC_BIOS		0x1fc00000

static inline _Bool pc_has_lut(const struct lightrec_state *state, u32 pc)
{
	return !(pc & PC_OUTSIDE_RAM)
		|| (pc & PC_BIOS_BITS) == PC_BIOS
		|| (state->patch_code_map && (pc & PC_PATCH_BITS) == PC_PATCH);
}

static inline u32 lut_offset(const struct lightrec_state *state, u32 pc)
{
	if (pc & BIT(28))
		return ((pc & (BIOS_SIZE - 1)) + state->ram_size) >> 2; // BIOS
	else if ((pc & BIT(23)) && state->patch_code_map)
		return ((pc & (PATCH_MEM_SIZE - 1)) + state->ram_size + BIOS_SIZE) >> 2; // patch memory
	else
		return (pc & (state->ram_size - 1)) >> 2; // RAM
}

static inline _Bool is_patch_mem(u32 kaddr)
{
	return kaddr - PATCH_MEM_BASE < PATCH_MEM_SIZE;
}

static inline _Bool lightrec_page_watched(const struct lightrec_state *state,
					  u32 page)
{
	return state->ram_watched &&
		(state->watched_pages[page >> 5] & BIT(page & 0x1f));
}

/* The word of the cached-code bitmap (one bit a word of RAM) at index i,
 * where it is kept while its page is watched */
static inline u32 * lightrec_walk_word(struct lightrec_state *state, u32 i)
{
	if (unlikely(lightrec_page_watched(state, i >> (CODE_PAGE_SHIFT - 7))))
		return &state->code_walk_kept[i];

	return &state->code_walk_map[i];
}

static inline _Bool is_big_endian(void)
{
	return __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__;
}

static inline _Bool lut_is_32bit(const struct lightrec_state *state)
{
	return __WORDSIZE == 32 ||
		(ENABLE_CODE_BUFFER && state->with_32bit_lut);
}

static inline size_t lut_elm_size(const struct lightrec_state *state)
{
	return lut_is_32bit(state) ? 4 : sizeof(void *);
}

static inline void ** lut_address(struct lightrec_state *state, u32 offset)
{
	if (lut_is_32bit(state))
		return (void **) ((uintptr_t) state->code_lut + offset * 4);
	else
		return &state->code_lut[offset];
}

static inline void * lut_read(struct lightrec_state *state, u32 offset)
{
	void **lut_entry = lut_address(state, offset);

	if (lut_is_32bit(state))
		return (void *)(uintptr_t) *(u32 *) lut_entry;
	else
		return *lut_entry;
}

static inline void lut_write(struct lightrec_state *state, u32 offset, void *ptr)
{
	void **lut_entry = lut_address(state, offset);

	if (ptr)
		state->lut_used[offset >> LUT_PART_SHIFT] = 1;

	if (lut_is_32bit(state))
		*(u32 *) lut_entry = (u32)(uintptr_t) ptr;
	else
		*lut_entry = ptr;
}

static inline u32 get_ds_pc(const struct block *block, u16 offset, s16 imm)
{
	u16 flags = block->opcode_list[offset].flags;

	offset += op_flag_no_ds(flags);

	return block->pc + ((offset + imm) << 2);
}

static inline u32 get_branch_pc(const struct block *block, u16 offset, s16 imm)
{
	u16 flags = block->opcode_list[offset].flags;

	offset -= op_flag_no_ds(flags);

	return block->pc + ((offset + imm) << 2);
}

void lightrec_mtc(struct lightrec_state *state, union code op, u8 reg, u32 data);
u32 lightrec_mfc(struct lightrec_state *state, union code op);
void lightrec_load_to_temp(struct lightrec_state *state, union code op);
u32 lightrec_check_load_delay(struct lightrec_state *state, u32 pc, u8 reg);
void lightrec_rfe(struct lightrec_state *state);
void lightrec_cp(struct lightrec_state *state, union code op);

struct lightrec_cstate * lightrec_create_cstate(struct lightrec_state *state);
void lightrec_free_cstate(struct lightrec_cstate *cstate);

/* The bits that can be written of a register of COP0, and none of one that is
 * read-only. Of Cause (13), which has others that the code can not change, the
 * two of the software interrupts alone are written. */
static inline u32 cp0_write_mask(u8 reg)
{
	switch (reg) {
	case 3:
	case 5:
	case 9:
	case 11:
		return 0xffffffff;
	case 7:
		return 0xff80003f;
	case 12:
		return 0xf27fff3f;
	case 13:
		return 0x300;
	default:
		return 0;
	}
}

/* An opcode as the compiler and the interpreter know it. The console does not
 * look at what an opcode has no use for, where they do: the other fields of
 * MULT, MULTU, DIV and DIVU are the registers that LO and HI are written to
 * here, a BLEZ of a register and itself is one that is always taken, and what
 * is below the register numbers tells a move from a command of the GTE (bit 25 does on the console). And
 * there are 32 branches in REGIMM: bit 16 says which of two, and a link is made
 * where the other four bits are 8. A move from or to one of COP0's registers
 * from 16 on does nothing; RFE is the command whose low five bits are 16, and
 * the others, but for the TLB's that are exceptions, do nothing either. */
static inline union code opcode_from_ram(u32 code)
{
	union code c;

	c.opcode = LE32TOH(code);

	switch (c.i.op) {
	case OP_SPECIAL:
		if ((c.r.op & ~3u) == OP_SPECIAL_MULT) {
			c.r.rd = 0;
			c.r.imm = 0;
		}
		break;
	case OP_REGIMM:
		c.r.rt &= (c.r.rt & 0x1e) == OP_REGIMM_BLTZAL ? 0x11 : 0x1;
		break;
	case OP_BLEZ:
	case OP_BGTZ:
		c.i.rt = 0;
		break;
	case OP_CP0:
		if (c.r.rs & 0x10) {
			switch (c.opcode & 0x1f) {
			case 0x10:
				c.r.rs = OP_CP0_RFE;
				break;
			case 0x01:
			case 0x02:
			case 0x06:
			case 0x08:
				break;
			default:
				c.opcode = 0;
				break;
			}
		} else if (!(c.r.rs & ~4u) && c.r.rd >= 16) {
			c.opcode = 0;
		}
		break;
	case OP_CP2:
		if (!(c.r.rs & ~6u)) {
			c.r.imm = 0;
			c.r.op = 0;
		} else if (!(c.r.rs & 0x10)) {
			c.opcode = 0;
		}
		break;
	default:
		break;
	}

	return c;
}

union code lightrec_read_opcode(struct lightrec_state *state, u32 pc);

/* PGXP CPU-mode tracking.
 *
 * The host's ops.pgxp_cpu hook keeps a per-register precision shadow that
 * must observe every architectural register write the interpreter would
 * report for the non-memory ops.  (Loads and stores are already reported
 * by the memory-map ops, which see the address and the value.)  The tracker
 * is driven from the opcode list *after* the optimizer has run, so the
 * classifier below must recognise lightrec's meta opcodes as well as the
 * MIPS forms they replace; lightrec_pgxp_cpu_track() maps each of them
 * back to the MIPS instruction the PGXP dispatcher expects.
 *
 * Tracked ops are reported *before* the native op executes: the tracker
 * reads the source registers from the GPR file and computes the result
 * itself, so in-place forms (addu $v0, $v0, $v1) still see the pre-op
 * source values. */
static inline bool lightrec_pgxp_cpu_tracked(union code c)
{
	if (!c.opcode)
		return false;

	switch (c.i.op) {
	case OP_SPECIAL:
		switch (c.r.op) {
		case OP_SPECIAL_SLL:  case OP_SPECIAL_SRL:  case OP_SPECIAL_SRA:
		case OP_SPECIAL_SLLV: case OP_SPECIAL_SRLV: case OP_SPECIAL_SRAV:
		case OP_SPECIAL_MFHI: case OP_SPECIAL_MTHI:
		case OP_SPECIAL_MFLO: case OP_SPECIAL_MTLO:
		case OP_SPECIAL_MULT: case OP_SPECIAL_MULTU:
		case OP_SPECIAL_DIV:  case OP_SPECIAL_DIVU:
		case OP_SPECIAL_ADD:  case OP_SPECIAL_ADDU:
		case OP_SPECIAL_SUB:  case OP_SPECIAL_SUBU:
		case OP_SPECIAL_AND:  case OP_SPECIAL_OR:
		case OP_SPECIAL_XOR:  case OP_SPECIAL_NOR:
		case OP_SPECIAL_SLT:  case OP_SPECIAL_SLTU:
			return true;
		default:
			return false;
		}
	case OP_META:
		switch (c.m.op) {
		case OP_META_MOV:  case OP_META_COM:
		case OP_META_EXTC: case OP_META_EXTS:
			return true;
		default:
			return false;
		}
	case OP_META_MULT2: case OP_META_MULTU2:
	case OP_ADDI:  case OP_ADDIU:
	case OP_SLTI:  case OP_SLTIU:
	case OP_ANDI:  case OP_ORI:
	case OP_XORI:  case OP_LUI:
		return true;
	default:
		return false;
	}
}

void lightrec_pgxp_cpu_track(struct lightrec_state *state, union code c);

int lightrec_compile_block(struct lightrec_cstate *cstate, struct block *block);
/* Worker half: emit the code and describe it in c. */
int lightrec_compile_block_code(struct lightrec_cstate *cstate,
				struct block *block,
				struct lightrec_compiled *c);
/* Emulation-thread half: install the result, or drop it if the block
 * died meanwhile. Frees everything the result owns but c itself. */
void lightrec_install_block(struct lightrec_state *state, struct block *block,
			    struct lightrec_compiled *c);
void lightrec_discard_compiled(struct lightrec_state *state,
			       struct block *block,
			       struct lightrec_compiled *c);
void lightrec_free_opcode_list(struct lightrec_state *state,
			       struct opcode *list);

static inline unsigned int
lightrec_cycles_of_opcode(const struct lightrec_state *state,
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

/* The cycles an opcode of the block being compiled counts: none in a free
 * range's block */
static inline unsigned int
lightrec_rec_cycles_of_opcode(const struct lightrec_cstate *cstate,
			      union code code)
{
	return cstate->free_block ? 0
		: lightrec_cycles_of_opcode(cstate->state, code);
}

static inline u8 get_mult_div_lo(union code c)
{
	return (OPT_FLAG_MULT_DIV && c.r.rd) ? c.r.rd : REG_LO;
}

static inline u8 get_mult_div_hi(union code c)
{
	return (OPT_FLAG_MULT_DIV && c.r.imm) ? c.r.imm : REG_HI;
}

static inline s16 s16_max(s16 a, s16 b)
{
	return a > b ? a : b;
}

static inline _Bool block_has_flag(struct block *block, u8 flag)
{
#if ENABLE_THREADED_COMPILER
	return atomic_load_explicit(&block->flags, memory_order_relaxed) & flag;
#else
	return block->flags & flag;
#endif
}

static inline u8 block_set_flags(struct block *block, u8 mask)
{
#if ENABLE_THREADED_COMPILER
	return atomic_fetch_or_explicit(&block->flags, mask,
					memory_order_relaxed);
#else
	u8 flags = block->flags;

	block->flags |= mask;

	return flags;
#endif
}

static inline u8 block_clear_flags(struct block *block, u8 mask)
{
#if ENABLE_THREADED_COMPILER
	return atomic_fetch_and_explicit(&block->flags, ~mask,
					 memory_order_relaxed);
#else
	u8 flags = block->flags;

	block->flags &= ~mask;

	return flags;
#endif
}

static inline _Bool can_sign_extend(s32 value, u8 order)
{
      return ((u32)(value >> (order - 1)) + 1) < 2;
}

static inline _Bool can_zero_extend(u32 value, u8 order)
{
      return (value >> order) == 0;
}

static inline _Bool is_low_mask(u32 imm)
{
	return imm & 1 ? popcount32(imm + 1) <= 1 : 0;
}

static inline _Bool is_high_mask(u32 imm)
{
	return imm ? popcount32(imm + BIT(ctz32(imm))) == 0 : 0;
}

static inline const struct opcode *
get_delay_slot(const struct opcode *list, u16 i)
{
	return op_flag_no_ds(list[i].flags) ? &list[i - 1] : &list[i + 1];
}

static inline _Bool lightrec_store_next_pc(void)
{
	return NUM_REGS + NUM_TEMPS <= 4;
}

#endif /* __LIGHTREC_PRIVATE_H__ */
