/* libnx's headers (switchbrew/libnx) for deko3d's sources on an x86-64
 * or other Linux host: what they do with the Switch's own instructions is
 * replaced. tools/dkhost/null_gpu.c has the functions. Test tool only. */
#ifndef NULLGPU_SWITCH_H
#define NULLGPU_SWITCH_H
#define armGetSystemTick     nullgpu_unused_armGetSystemTick
#define armGetSystemTickFreq nullgpu_unused_armGetSystemTickFreq
#define armTicksToNs         nullgpu_unused_armTicksToNs
#include_next <switch.h>
#undef armGetSystemTick
#undef armGetSystemTickFreq
#undef armTicksToNs
#ifdef __cplusplus
extern "C" {
#endif
static inline u64 armGetSystemTick(void) { return 0; }
static inline u64 armTicksToNs(u64 tick) { return tick; }
#ifdef __cplusplus
}
#endif
#endif
