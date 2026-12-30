/* The word each builder's state begins with once it is made: the state of
 * another layout, as in an older savestate, has another and is made anew.
 * One for each builder, a new one with every change to its state. The tests
 * find a state in a savestate by it (tools/patch_manager). */
#ifndef FF_MAGIC_H
#define FF_MAGIC_H

#define FB_MAGIC 0x46464235u /* "FFB5" */
#define BT_MAGIC 0x42544237u /* "BTB7" */
#define WM_MAGIC 0x4d574d35u /* "MWM5" */
#define CH_MAGIC 0x4d474332u /* "MGC2" */
#define CD_MAGIC 0x4d474632u /* "MGF2" */
#define MG_MAGIC 0x4d474232u /* "MGB2" */
#define JT_MAGIC 0x4d474a32u /* "MGJ2" */
#define SB_MAGIC 0x4d474e32u /* "MGN2" */
#define SM_MAGIC 0x4d475332u /* "MGS2" */

#endif
