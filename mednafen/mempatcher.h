#ifndef __MDFN_MEMPATCHER_H
#define __MDFN_MEMPATCHER_H

#include <stdint.h>
#include <boolean.h>

#include "mempatcher-driver.h"

#ifdef __cplusplus
extern "C" {
#endif

void MDFNMP_Init(void);
void MDFNMP_Kill(void);

void MDFNMP_ApplyPeriodicCheats(void);

#ifdef __cplusplus
}
#endif

#endif
