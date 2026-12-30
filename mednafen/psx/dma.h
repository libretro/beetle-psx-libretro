#ifndef __MDFN_PSX_DMA_H
#define __MDFN_PSX_DMA_H

#include <stdint.h>
#include <boolean.h>

#include "../state.h"

/* A pointer the bus and the devices call a device's entry through: kept
 * to this library, so a call through it is one instruction as the call of
 * the function was */
#ifndef PSX_ENTRY
#if defined(__GNUC__) && !defined(_WIN32) && !defined(__CYGWIN__)
#define PSX_ENTRY __attribute__((visibility("hidden")))
#else
#define PSX_ENTRY
#endif
#endif

/* (DMA_Update, DMA_Write, DMA_Read and DMA_WakeVirtual are reached through
 * pointers: see DMA_SetFreeCapable) */
extern PSX_ENTRY int32_t (*DMA_Update)(const int32_t timestamp);
extern PSX_ENTRY void (*DMA_Write)(const int32_t timestamp, uint32_t A, uint32_t V);

/* The event handler's path for the virtual DMA event: DMA's own
 * bookkeeping for the span (exact over any span while idle), none of
 * the per-device work. */
int32_t DMA_StallWake(const int32_t event_time);
int32_t DMA_VirtualAdvance(const int32_t event_time);

/* Bring the GPU's state to the last point DMA's cadence ran and make
 * DMA's event real (PSX_WakeVirtual's second half). */
extern PSX_ENTRY void (*DMA_WakeVirtual)(void);

/* The same if the event idles with the GPU (and does not wait on it). */
void DMA_WakeIdle(void);
void DMA_IdleUpdatesGPU(void);

/* A write that gives the DMA controller or the MDEC something to do:
 * resets the idle hysteresis. */
void DMA_NoteActivity(void);
bool DMA_MayWriteRAM(void);
extern PSX_ENTRY uint32_t (*DMA_Read)(const int32_t timestamp, uint32_t A);

void DMA_ResetTS(void);
/* Whether DMA's virtual event at event_time is one of an even row of them,
 * EventCycles apart; and the row run up to the one at last */
int32_t DMA_VirtualRow(const int32_t event_time);
void DMA_VirtualRun(const int32_t last);

/* The game's GPU channel has a transfer started or a block in flight */
/* The SPU's channel is started */
bool DMA_SPUStarted(void);
bool DMA_GPUBusy(void);
void DMA_WakeGPUStall(void);
/* Free code can run (a disc that has patches: cpu.h) or cannot: the
 * entries the processor reaches the registers by are the ones that look
 * for it, or the console's own */
void DMA_SetFreeCapable(bool capable);

void DMA_Power(void);

int DMA_StateAction(StateMem *sm, int load, int data_only);

#endif
