#include "switch_code.h"

#ifdef HAVE_SWITCH_CODE

#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include <memalign.h>
#include <rthreads/rthreads.h>

#include <switch.h>
#ifdef __SWITCH2__
#include <kaihen.h>
#endif

#define SVC_SET_PROCESS_MEMORY_PERMISSION 0x73
#define SVC_MAP_PROCESS_MEMORY            0x74
#define SVC_UNMAP_PROCESS_MEMORY          0x75
#define SVC_MAP_PROCESS_CODE_MEMORY       0x77
#define SVC_UNMAP_PROCESS_CODE_MEMORY     0x78

static struct
{
   Jit      jit;
   slock_t *lock;
   uint8_t *run;
   uint8_t *write;     /* NULL: there is no memory */
   bool     mapped;    /* write is a mapping made here */
} code;

/* The jit's pages once more, to write to */
static uint8_t *map_to_write(void *run, size_t size)
{
   void *at;
   bool  done;

   if (     !envIsSyscallHinted(SVC_MAP_PROCESS_MEMORY)
         || !envIsSyscallHinted(SVC_UNMAP_PROCESS_MEMORY)
         || envGetOwnProcessHandle() == INVALID_HANDLE)
      return NULL;

   virtmemLock();
   at   = virtmemFindAslr(size, 0x1000);
   done = at && R_SUCCEEDED(svcMapProcessMemory(at, envGetOwnProcessHandle(),
            (u64)(uintptr_t)run, size));
   virtmemUnlock();
   return done ? (uint8_t *)at : NULL;
}

void *switch_code_make(size_t size)
{
   if (code.write)
      return NULL;

   memset(&code, 0, sizeof(code));
   code.lock = slock_new();
   if (!code.lock)
      return NULL;
   if (R_FAILED(jitCreate(&code.jit, size)))
   {
      slock_free(code.lock);
      return NULL;
   }

   code.run = (uint8_t *)jitGetRxAddr(&code.jit);
   if (     code.jit.type == JitType_CodeMemory
         || code.jit.rw_addr != code.jit.src_addr)
      code.write = (uint8_t *)jitGetRwAddr(&code.jit);
   else if (R_SUCCEEDED(jitTransitionToExecutable(&code.jit)))
   {
      /* Memory that is either written or run: blocks are compiled while
       * others run, so it stays executable */
      code.write  = map_to_write(code.run, code.jit.size);
      code.mapped = code.write != NULL;
   }
   if (!code.write)
   {
      jitClose(&code.jit);
      slock_free(code.lock);
      return NULL;
   }
   return code.run;
}

void switch_code_free(void)
{
   if (!code.write)
      return;
   if (code.mapped && R_FAILED(svcUnmapProcessMemory(code.write,
               envGetOwnProcessHandle(), (u64)(uintptr_t)code.run,
               code.jit.size)))
      return;
   jitClose(&code.jit);
   slock_free(code.lock);
   code.write = NULL;
}

intptr_t switch_code_write_offset(void)
{
   return (intptr_t)((uintptr_t)code.write - (uintptr_t)code.run);
}

void switch_code_publish(void *address, uint32_t size)
{
   const size_t offset = (size_t)((uint8_t *)address - code.run);
   uint8_t     *from   = code.write + offset;

   if (!size)
      return;
#ifdef __SWITCH2__
   /* The loader has what runs, and is handed what is to be there */
   if (!code.mapped && code.jit.type != JitType_CodeMemory)
   {
      bool done;
      slock_lock(code.lock);
      done = R_SUCCEEDED(kaihenPublishJitAlias(&code.jit, offset, from, size));
      slock_unlock(code.lock);
      if (!done)
         abort(); /* What was there before would run */
   }
   else
#endif
      armDCacheFlush(from, size);
   armICacheInvalidate(address, size);
}

/* The system maps the memory of a process once more, as often as asked, but
 * none of the heap: only what it has as a program's. So the block is made
 * data of one first, as a program's own is that was loaded from a file. */

static struct
{
   VirtmemReservation *room;
   uint8_t *heap;      /* What the block is made of; not to be touched then */
   uint8_t *block;
   uint8_t *base;      /* NULL: there is no map */
   size_t   size;
   unsigned count;     /* Parts that are mapped */
   switch_map_part_t parts[SWITCH_MAP_PARTS];
} map;

static bool map_unmake(void)
{
   const Handle process = envGetOwnProcessHandle();

   while (map.count)
   {
      const switch_map_part_t *part = &map.parts[map.count - 1];
      if (R_FAILED(svcUnmapProcessMemory(map.base + part->at, process,
                  (u64)(uintptr_t)(map.block + part->offset), part->size)))
         return false;
      map.count--;
   }
   if (map.block && R_FAILED(svcUnmapProcessCodeMemory(process,
               (u64)(uintptr_t)map.block, (u64)(uintptr_t)map.heap, map.size)))
      return false;
   map.block = NULL;
   if (map.room)
   {
      virtmemLock();
      virtmemRemoveReservation(map.room);
      virtmemUnlock();
      map.room = NULL;
   }
   memalign_free(map.heap);
   map.heap = NULL;
   map.base = NULL;
   return true;
}

/* 'align' is a power of two. The room is kept from everyone else. */
static bool map_find_room(size_t space, size_t align)
{
   uint8_t *at;

   virtmemLock();
   at = (uint8_t *)virtmemFindAslr(space + align, SWITCH_MAP_PAGE);
   if (at)
   {
      map.base = (uint8_t *)(((uintptr_t)at + align - 1) & ~(uintptr_t)(align - 1));
      map.room = virtmemAddReservation(map.base, space);
   }
   virtmemUnlock();
   return map.room != NULL;
}

void *switch_map_make(size_t size, size_t space,
      const switch_map_part_t *parts, unsigned count)
{
   const Handle process = envGetOwnProcessHandle();
   void        *at;

   if (map.heap || count > SWITCH_MAP_PARTS || process == INVALID_HANDLE
         || !envIsSyscallHinted(SVC_SET_PROCESS_MEMORY_PERMISSION)
         || !envIsSyscallHinted(SVC_MAP_PROCESS_MEMORY)
         || !envIsSyscallHinted(SVC_UNMAP_PROCESS_MEMORY)
         || !envIsSyscallHinted(SVC_MAP_PROCESS_CODE_MEMORY)
         || !envIsSyscallHinted(SVC_UNMAP_PROCESS_CODE_MEMORY))
      return NULL;

   memset(&map, 0, sizeof(map));
   map.size = size;
   map.heap = (uint8_t *)memalign_alloc(SWITCH_MAP_PAGE, size);
   if (!map.heap)
      return NULL;
   memset(map.heap, 0, size);

   virtmemLock();
   at = virtmemFindCodeMemory(size, SWITCH_MAP_PAGE);
   if (at && R_SUCCEEDED(svcMapProcessCodeMemory(process,
               (u64)(uintptr_t)at, (u64)(uintptr_t)map.heap, size)))
      map.block = (uint8_t *)at;
   virtmemUnlock();

   /* The dynarec's code has the map's address in it: one instruction if it
    * is a multiple of 4 GB, up to three if not */
   if (     !map.block
         || R_FAILED(svcSetProcessMemoryPermission(process,
               (u64)(uintptr_t)map.block, size, Perm_Rw))
         || (  !map_find_room(space, (size_t)1 << 32)
            && !map_find_room(space, (size_t)1 << 16)))
   {
      map_unmake();
      return NULL;
   }

   for (; map.count < count; map.count++)
   {
      const switch_map_part_t *part = &parts[map.count];
      if (R_FAILED(svcMapProcessMemory(map.base + part->at, process,
                  (u64)(uintptr_t)(map.block + part->offset), part->size)))
      {
         map_unmake();
         return NULL;
      }
      map.parts[map.count] = *part;
   }
   return map.base;
}

void switch_map_free(void)
{
   if (map.base)
      map_unmake();
}

#endif
