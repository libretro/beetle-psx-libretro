#include "switch_code.h"

#ifdef HAVE_SWITCH_CODE

#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include <boolean.h>
#include <rthreads/rthreads.h>

#include <switch.h>
#ifdef __SWITCH2__
#include <kaihen.h>
#endif

#define SVC_MAP_PROCESS_MEMORY   0x74
#define SVC_UNMAP_PROCESS_MEMORY 0x75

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

#endif
