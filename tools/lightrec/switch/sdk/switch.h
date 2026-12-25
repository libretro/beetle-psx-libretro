/* As much of libnx and libounce as switch_code.c asks for, on
 * Linux on a 64-bit ARM processor: system.c has the functions. */
#ifndef SWITCH_TEST_SDK_H
#define SWITCH_TEST_SDK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The file is built with what only the Switch 2 has in it */
#ifndef __SWITCH2__
#define __SWITCH2__ 1
#endif

typedef uint8_t u8;
typedef uint64_t u64;
typedef uint32_t Result;
typedef uint32_t Handle;
typedef enum { JitType_SetProcessMemoryPermission, JitType_CodeMemory } JitType;
typedef struct
{
   JitType type;
   size_t size;
   void *src_addr;
   void *rx_addr;
   void *rw_addr;
} Jit;

typedef struct VirtmemReservation VirtmemReservation;
enum { Perm_Rw = 3 };
#define INVALID_HANDLE  ((Handle)0)
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc)    ((rc) != 0)
#define jitGetRxAddr(j) ((j)->rx_addr)
#define jitGetRwAddr(j) ((j)->rw_addr)

bool envIsSyscallHinted(unsigned svc);
Handle envGetOwnProcessHandle(void);
Result jitCreate(Jit *jit, size_t size);
Result jitTransitionToExecutable(Jit *jit);
Result jitClose(Jit *jit);
Result kaihenPublishJitAlias(Jit *jit, size_t offset, const void *bytes, size_t size);
void armDCacheFlush(void *at, size_t size);
void armICacheInvalidate(void *at, size_t size);
void virtmemLock(void);
void virtmemUnlock(void);
void *virtmemFindAslr(size_t size, size_t guard);
void *virtmemFindCodeMemory(size_t size, size_t guard);
VirtmemReservation *virtmemAddReservation(void *at, size_t size);
void virtmemRemoveReservation(VirtmemReservation *room);
Result svcSetProcessMemoryPermission(Handle process, uint64_t at, uint64_t size, uint32_t perm);
Result svcMapProcessCodeMemory(Handle process, uint64_t dst, uint64_t src, uint64_t size);
Result svcUnmapProcessCodeMemory(Handle process, uint64_t dst, uint64_t src, uint64_t size);
Result svcMapProcessMemory(void *dst, Handle process, uint64_t src, uint64_t size);
Result svcUnmapProcessMemory(void *dst, Handle process, uint64_t src, uint64_t size);

#endif
