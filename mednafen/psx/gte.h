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

/* What RTPS makes of a vertex with the control registers as they are, for
 * code that has many to place: the registers are read once, a vertex takes
 * no register, and none is written. */
typedef struct gte_view
{
   int64_t  ofx, ofy;
   int32_t  r11, r12, r13, r21, r22, r23, r31, r32, r33;
   int32_t  tx, ty, tz;
   int32_t  aspect_q16;
   uint32_t h;
} gte_view_t;

typedef struct gte_place
{
   uint32_t xy;     /* as SXY2 has it */
   uint32_t z;      /* SZ3 */
   uint32_t flags;  /* of FLAG's, but the depth cue's */
   float    precise[3]; /* while PGXP is on, where that has it: X, Y and the
                         * depth, as PGXP_pushSXYZ2f() is given them */
} gte_place_t;

/* False if there is no such view: PGXP places vertices by more than the
 * console does (PGXP_PRECISE_PROJECTION), or a translation is so large that
 * a sum could overflow. PGXP is told of no vertex placed by a view. */
bool GTE_ViewTake(gte_view_t *view);

/* xy and z: the vertex as VXY0 and VZ0 hold it */
void GTE_ViewPlace(const gte_view_t *view, uint32_t xy, uint32_t z,
      gte_place_t *to);

/* Every register (data, control, then the flags: 65 words) copied out as
 * it is, and put back so, with nothing a write of one would also do */
void GTE_Keep(uint32_t *to);
void GTE_PutBack(const uint32_t *from);

#endif
