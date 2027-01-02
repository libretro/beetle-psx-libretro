#include <stdlib.h>

#include "pgxp_main.h"
#include "pgxp_state.h"
#include "pgxp_cpu.h"
#include "pgxp_gpu.h"
#include "pgxp_mem.h"
#include "pgxp_gte.h"

/* Hot-path: gMode is read on every CPU instruction with a PGXP
 * branch (see the 50+ PGXP_GetModes() call sites in mednafen/psx/
 * cpu.c).  Make it externally visible so PGXP_GetModes can live
 * in the header as a static inline - skipping the cross-TU call
 * setup at every site - while keeping all writes routed through
 * apply_modes() here so the vertex-cache free still happens. */
uint32_t gMode = 0;

void PGXP_Init(void)
{
	PGXP_InitMem();
	PGXP_InitCPU();
	PGXP_InitGTE();
	PGXP_InitGPU();
	PGXP_GTE_ResetColorCount();
}

void PGXP_Shutdown(void)
{
	gMode = 0;
	PGXP_StateEnable(false);
	PGXP_FreeVertexCache();
	PGXP_FreePictures();
}

/* Apply a mode transition. The vertex cache is allocated when its bit
 * is set and freed when it is cleared, so nothing is allocated during
 * play. */
static void apply_modes(uint32_t new_modes)
{
	uint32_t old_modes = gMode;
	uint32_t tracking_modes = PGXP_MODE_MEMORY | PGXP_MODE_CPU | PGXP_MODE_GTE |
		PGXP_TEXTURE_CORRECTION | PGXP_DEPTH_BUFFER | PGXP_DEPTH_NORMALIZATION |
		PGXP_PRECISE_PROJECTION;

	/* Disabled tracking cannot describe intervening native writes. Texture
	 * correction and normalization also change the meaning of shadow W. */
	if ((old_modes ^ new_modes) & tracking_modes)
		PGXP_Init();
	gMode = new_modes;
	if (old_modes && !new_modes)
		PGXP_StateStopTracking();
	if (!(old_modes & PGXP_VERTEX_CACHE) && (new_modes & PGXP_VERTEX_CACHE))
		PGXP_AllocVertexCache();
	if ((old_modes & PGXP_VERTEX_CACHE) && !(new_modes & PGXP_VERTEX_CACHE))
		PGXP_FreeVertexCache();
	if (!(old_modes & PGXP_MODE_PATCH) && (new_modes & PGXP_MODE_PATCH))
		PGXP_AllocPictures();
	else if (PGXP_PrecisePicture() && !(old_modes & PGXP_PRECISE_PROJECTION))
		PGXP_InitGPU(); /* Existing picture tables belonged to another projection. */
	if ((old_modes & PGXP_MODE_PATCH) && !(new_modes & PGXP_MODE_PATCH))
		PGXP_FreePictures();
	/* Off to on: TransformXY skips the vertex push entirely while gMode is
	 * zero, so the screen-XY FIFO holds entries from before PGXP was last
	 * disabled. Retire them rather than let a stale one match by chance. */
	if (!old_modes && new_modes)
		PGXP_InvalidateVertexFIFO();
}

void PGXP_SetModes(uint32_t modes)
{
	apply_modes(modes);
}

void PGXP_EnableModes(uint32_t modes)
{
	apply_modes(gMode | modes);
}

void PGXP_DisableModes(uint32_t modes)
{
	apply_modes(gMode & ~modes);
}

/* Managed savestates: a fixed set of slots, made when they are enabled
 * (at load or on a mode change) so that saving and loading allocate
 * nothing. A slot is named by its index and a generation, as renderer
 * snapshots are. */
#define PGXP_STATE_SLOTS 16

struct pgxp_saved_state
{
	uint32_t generation; /* 0: free */
	uint32_t modes;
};

static struct pgxp_saved_state pgxp_slots[PGXP_STATE_SLOTS];
static uint8_t *pgxp_slot_data;
static size_t pgxp_slot_bytes;
static uint32_t pgxp_generation;

static void pgxp_state_transfer(unsigned slot, bool load)
{
	uint8_t *data = pgxp_slot_data + pgxp_slot_bytes * slot;
	PGXP_CPUState(data, load);
	data += PGXP_CPUStateSize();
	PGXP_GTEState(data, load);
	data += PGXP_GTEStateSize();
	PGXP_GPUState(data, load);
}

static size_t pgxp_state_size(void)
{
	return PGXP_CPUStateSize() + PGXP_GTEStateSize() + PGXP_GPUStateSize();
}

void PGXP_StateEnable(bool on)
{
	unsigned i;
	/* A switch from manual PGXP to indexed pictures can grow a slot.
	 * Keep existing tokens and their contents until the owner frees them. */
	if (on && pgxp_slot_data && pgxp_slot_bytes < pgxp_state_size())
	{
		size_t bytes = pgxp_state_size();
		uint8_t *data = (uint8_t *)realloc(pgxp_slot_data, bytes * PGXP_STATE_SLOTS);
		if (!data)
			return;
		for (i = PGXP_STATE_SLOTS - 1; i; i--)
			if (pgxp_slots[i].generation)
				memmove(data + i * bytes, data + i * pgxp_slot_bytes, pgxp_slot_bytes);
		pgxp_slot_data = data;
		pgxp_slot_bytes = bytes;
	}
	if (on == (pgxp_slot_data != NULL))
		return;
	for (i = 0; i < PGXP_STATE_SLOTS; i++)
		pgxp_slots[i].generation = 0;
	PGXP_MemoryStateRelease();
	PGXP_VertexStateRelease();
	free(pgxp_slot_data);
	pgxp_slot_data = NULL;
	if (!on)
		return;
	pgxp_slot_bytes = pgxp_state_size();
	pgxp_slot_data = (uint8_t *)malloc(pgxp_slot_bytes * PGXP_STATE_SLOTS);
	if (!pgxp_slot_data || !PGXP_MemoryStateReserve(PGXP_STATE_SLOTS) ||
	    !PGXP_VertexStateReserve(PGXP_STATE_SLOTS))
	{
		/* Without slots every managed save goes without PGXP. */
		PGXP_MemoryStateRelease();
		PGXP_VertexStateRelease();
		free(pgxp_slot_data);
		pgxp_slot_data = NULL;
	}
}

bool PGXP_StateSave(uint32_t *slot, uint32_t *gen)
{
	unsigned i;
	if (!pgxp_slot_data || pgxp_slot_bytes < pgxp_state_size())
		return false;
	for (i = 0; i < PGXP_STATE_SLOTS; i++)
		if (!pgxp_slots[i].generation)
			break;
	if (i == PGXP_STATE_SLOTS || !PGXP_MemoryStateSave(i))
		return false;
	PGXP_VertexStateSave(i);
	pgxp_state_transfer(i, false);
	if (++pgxp_generation == 0)
		pgxp_generation++;
	pgxp_slots[i].generation = pgxp_generation;
	pgxp_slots[i].modes      = gMode;
	*slot = i;
	*gen  = pgxp_generation;
	return true;
}

/* Whether the state can be put back: still held, and taken in the modes
 * PGXP is in now, so the same shadows and vertex cache exist. */
bool PGXP_StatePrepare(uint32_t slot, uint32_t gen)
{
	return pgxp_slot_data && slot < PGXP_STATE_SLOTS && gen &&
			pgxp_slots[slot].generation == gen &&
			pgxp_slots[slot].modes == gMode;
}

void PGXP_StateLoad(uint32_t slot, uint32_t gen)
{
	if (!PGXP_StatePrepare(slot, gen))
		return;
	PGXP_MemoryStateLoad(slot);
	PGXP_VertexStateLoad(slot);
	pgxp_state_transfer(slot, true);
}

void PGXP_StateRelease(uint32_t slot, uint32_t gen)
{
	if (!pgxp_slot_data || slot >= PGXP_STATE_SLOTS || !gen ||
	    pgxp_slots[slot].generation != gen)
		return;
	PGXP_MemoryStateFree(slot);
	pgxp_slots[slot].generation = 0;
}

void PGXP_StateStopTracking(void)
{
	PGXP_MemoryStopTracking();
}
