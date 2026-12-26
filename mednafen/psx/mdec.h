#ifndef __MDFN_PSX_MDEC_H
#define __MDFN_PSX_MDEC_H

#include <stdint.h>
#include <boolean.h>

#include "../mednafen-types.h"
#include "../state.h"

void MDEC_DMAWrite(uint32_t V);

uint32_t MDEC_DMARead(uint32_t *offs);

void MDEC_Write(const int32_t timestamp, uint32_t A, uint32_t V);
/* A read of data still being decoded waits for it: *timestamp goes on */
uint32_t MDEC_Read(int32_t *timestamp, uint32_t A);

void MDEC_Power(void);

bool MDEC_DMACanWrite(void);

/* True while MDEC_Run() would return at once without consuming time:
 * the decoder is waiting for input words or for room in its output
 * FIFO, and only a write or a read can change that. */
bool MDEC_IsBlocked(void);
bool MDEC_DMACanRead(void);
void MDEC_Run(int32_t clocks);

int MDEC_StateAction(StateMem *sm, int load, int data_only);

#endif
