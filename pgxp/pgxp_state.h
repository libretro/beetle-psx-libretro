#ifndef PGXP_STATE_H
#define PGXP_STATE_H

#include <stdint.h>
#include <string.h>
#include <boolean.h>
#include <retro_inline.h>

/* Managed savestates. PGXP_StateEnable makes or frees the slots, at load
 * or on a mode change; saving and loading allocate nothing. */
void PGXP_StateEnable(bool on);
bool PGXP_StateSave(uint32_t *slot, uint32_t *gen);
bool PGXP_StatePrepare(uint32_t slot, uint32_t gen);
void PGXP_StateLoad(uint32_t slot, uint32_t gen);
void PGXP_StateRelease(uint32_t slot, uint32_t gen);
void PGXP_StateStopTracking(void);

bool PGXP_MemoryStateReserve(unsigned slots);
void PGXP_MemoryStateRelease(void);
bool PGXP_MemoryStateSave(unsigned slot);
void PGXP_MemoryStateLoad(unsigned slot);
void PGXP_MemoryStateFree(unsigned slot);
void PGXP_MemoryStopTracking(void);

bool PGXP_VertexStateReserve(unsigned slots);
void PGXP_VertexStateRelease(void);
void PGXP_VertexStateSave(unsigned slot);
void PGXP_VertexStateLoad(unsigned slot);

size_t PGXP_CPUStateSize(void);
size_t PGXP_GTEStateSize(void);
size_t PGXP_GPUStateSize(void);
void PGXP_CPUState(uint8_t *data, bool load);
void PGXP_GTEState(uint8_t *data, bool load);
void PGXP_GPUState(uint8_t *data, bool load);

static INLINE void pgxp_state_copy(uint8_t **cursor, void *value,
      size_t size, bool load)
{
   if (load)
      memcpy(value, *cursor, size);
   else
      memcpy(*cursor, value, size);
   *cursor += size;
}

#endif
