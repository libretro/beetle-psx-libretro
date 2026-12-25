/* A system for switch_code.c, on Linux. SWITCH_WAY is how it
 * gives memory for code:
 *    loader   the Switch 2's: what is written is somewhere else altogether,
 *             and only what is published is there to be run (default)
 *    object   one block at two addresses, as from svcCreateCodeMemory()
 *    one      either written or run; what is run can be mapped again
 *    none     not at all
 * SWITCH_STATS prints how often code was published, each time that has
 * doubled. SWITCH_UNPUBLISHED loses all of it. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <switch.h>

enum { WAY_LOADER, WAY_OBJECT, WAY_ONE, WAY_NONE };

static int way(void)
{
   const char *name = getenv("SWITCH_WAY");
   return !name || !strcmp(name, "loader") ? WAY_LOADER : !strcmp(name, "object") ? WAY_OBJECT
      : !strcmp(name, "one") ? WAY_ONE : WAY_NONE;
}

/* Code: one jit is all the core asks for */

static int fd = -1;
static char *hidden;
static unsigned long published;

bool envIsSyscallHinted(unsigned svc)
{
   return (svc == 0x74 || svc == 0x75) && way() == WAY_ONE;
}

Handle envGetOwnProcessHandle(void)
{
   return way() == WAY_ONE ? 1 : INVALID_HANDLE;
}

void virtmemLock(void) { }
void virtmemUnlock(void) { }

void *virtmemFindAslr(size_t size, size_t guard)
{
   void *at = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
   (void)guard;
   munmap(at, size);
   return at;
}

Result jitCreate(Jit *jit, size_t size)
{
   if (way() == WAY_NONE || fd >= 0)
      return 1;
   fd = memfd_create("switch", 0);
   if (fd < 0 || ftruncate(fd, (off_t)size))
      return 1;
   jit->type     = way() == WAY_OBJECT ? JitType_CodeMemory : JitType_SetProcessMemoryPermission;
   jit->size     = size;
   jit->src_addr = malloc(16);
   jit->rx_addr  = mmap(NULL, size, way() == WAY_ONE ? PROT_NONE : PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
   hidden        = (char *)mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
   jit->rw_addr  = way() == WAY_ONE ? jit->src_addr : way() == WAY_OBJECT ? hidden : calloc(1, size);
   return 0;
}

Result jitTransitionToExecutable(Jit *jit)
{
   return mprotect(jit->rx_addr, jit->size, PROT_READ | PROT_EXEC) != 0;
}

Result jitClose(Jit *jit)
{
   if (jit->rw_addr != jit->src_addr && jit->rw_addr != hidden)
      free(jit->rw_addr);
   free(jit->src_addr);
   munmap(jit->rx_addr, jit->size);
   munmap(hidden, jit->size);
   close(fd);
   fd = -1;
   return 0;
}

Result svcMapProcessMemory(void *dst, Handle process, uint64_t src, uint64_t size)
{
   (void)src;
   return process != 1 || mmap(dst, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED_NOREPLACE, fd, 0) != dst;
}

Result svcUnmapProcessMemory(void *dst, Handle process, uint64_t src, uint64_t size)
{
   (void)src;
   return process != 1 || munmap(dst, size) != 0;
}

Result kaihenPublishJitAlias(Jit *jit, size_t offset, const void *bytes, size_t size)
{
   if (way() != WAY_LOADER || offset > jit->size || size > jit->size - offset)
      return 1;
   if (!getenv("SWITCH_UNPUBLISHED"))
      memcpy(hidden + offset, bytes, size);
   return 0;
}

void armDCacheFlush(void *at, size_t size) { (void)at; (void)size; }

void armICacheInvalidate(void *at, size_t size)
{
   /* What emulates this processor may go by the pages that are written to, and
    * these are written to at another address. Others run what is in them. */
   char *page           = (char *)((uintptr_t)at & ~(uintptr_t)0xfff);
   const size_t pages   = (size_t)((char *)at + size - page);
   const unsigned long n = __atomic_add_fetch(&published, 1, __ATOMIC_RELAXED);

   if (!(n & (n - 1)) && getenv("SWITCH_STATS"))
      fprintf(stderr, "switch: code published %lu times\n", n);
   mprotect(page, pages, PROT_READ | PROT_WRITE | PROT_EXEC);
   mprotect(page, pages, PROT_READ | PROT_EXEC);
   __builtin___clear_cache((char *)at, (char *)at + size);
}
