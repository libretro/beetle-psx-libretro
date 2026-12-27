#ifndef __MDFN_PSX_MDEC_H
#define __MDFN_PSX_MDEC_H

#include <stdint.h>
#include <boolean.h>

#include "../mednafen-types.h"
#include "../state.h"

void MDEC_DMAWrite(uint32_t V);

uint32_t MDEC_DMARead(uint32_t *offs);

/* n words at once, or as many of them as leave everything as the calls above
 * would one by one: how many, 0 where they have to. The ones read go to
 * RAM at addr on, each where its offset has it, and *first and *last are
 * given the lowest and the highest address written. */
uint32_t MDEC_DMAWriteWords(const uint32_t *src, uint32_t n);
uint32_t MDEC_DMAReadWords(uint32_t *ram, uint32_t mask, uint32_t addr,
      uint32_t n, uint32_t *first, uint32_t *last);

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
