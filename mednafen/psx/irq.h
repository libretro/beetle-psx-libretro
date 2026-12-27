#ifndef __MDFN_PSX_IRQ_H
#define __MDFN_PSX_IRQ_H

#include <stdint.h>
#include <boolean.h>

enum
{
 IRQ_VBLANK     = 0,
 IRQ_GPU        = 1,
 IRQ_CD         = 2,
 IRQ_DMA        = 3,
 IRQ_TIMER_0    = 4,
 IRQ_TIMER_1    = 5,
 IRQ_TIMER_2    = 6,
 IRQ_SIO        = 7,
 IRQ_SIO1       = 8,
 IRQ_SPU        = 9,
 IRQ_PIO        = 10
};

void IRQ_Power(void);
void IRQ_Assert(int which, bool asserted);
/* A device's line as it last set it */
bool     IRQ_Asserted(int which);
bool     IRQ_Pending(void);

void IRQ_Write(uint32_t A, uint32_t V);
uint32_t IRQ_Read(uint32_t A);

int IRQ_StateAction(void *data, int load, int data_only);

#endif
