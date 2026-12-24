#ifndef __MDFN_PSX_GTE_H
#define __MDFN_PSX_GTE_H

#include "../state.h"

void GTE_SwitchRegisters(bool use_regs, uint32_t *regs);

void GTE_Init(void);
void GTE_Power(void);
int GTE_StateAction(StateMem *sm, int load, int data_only);

int32_t GTE_Instruction(uint32_t instr);
int32_t GTE_ExecuteOp(unsigned code, uint32_t instr);

void GTE_WriteCR(unsigned int which, uint32_t value);
void GTE_WriteDR(unsigned int which, uint32_t value);

uint32_t GTE_ReadCR(unsigned int which);
uint32_t GTE_ReadDR(unsigned int which);

/* The scale (Q16) of the screen's X a projection made now would take for a
 * wider picture, 0 for none */
int32_t GTE_ScreenAspect(void);

/* Every register (data, control, then the flags: 65 words) copied out as
 * it is, and put back so, with nothing a write of one would also do */
void GTE_Keep(uint32_t *to);
void GTE_PutBack(const uint32_t *from);

#endif
