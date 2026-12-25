/* A system for switch_code.c, on Linux. SWITCH_WAY is how it
 * gives memory for code:
 *    loader   the Switch 2's: what is written is somewhere else altogether,
 *             and only what is published is there to be run (default)
 *    object   one block at two addresses, as from svcCreateCodeMemory()
 *    one      either written or run; what is run can be mapped again
 *    none     not at all
 * Memory of the process can be mapped more than once in the ways 'object' and
 * 'one', though none of the heap: that has to be a program's first, and is
 * gone from where it was meanwhile. SWITCH_MAP_FAILS=n refuses the nth map
 * of such memory.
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

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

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
   return ((svc >= 0x73 && svc <= 0x75) || svc == 0x77 || svc == 0x78)
      && (way() == WAY_ONE || way() == WAY_OBJECT);
}

Handle envGetOwnProcessHandle(void)
{
   return way() == WAY_ONE || way() == WAY_OBJECT ? 1 : INVALID_HANDLE;
}

static bool locked;
static int reservations;

void virtmemLock(void) { locked = true; }
void virtmemUnlock(void) { locked = false; }

void *virtmemFindAslr(size_t size, size_t guard)
{
   void *at = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
   (void)guard;
   if (at == MAP_FAILED || !locked)
      return NULL;
   munmap(at, size);
   return at;
}

void *virtmemFindCodeMemory(size_t size, size_t guard)
{
   return virtmemFindAslr(size, guard);
}

VirtmemReservation *virtmemAddReservation(void *at, size_t size)
{
   (void)at; (void)size;
   if (!locked)
      return NULL;
   reservations++;
   return (VirtmemReservation *)malloc(1);
}

void virtmemRemoveReservation(VirtmemReservation *room)
{
   if (!locked)
      abort();
   reservations--;
   free(room);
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

/* One block of the heap at a time that is a program's */

static struct { int fd; uint64_t at, heap, size; int writable, maps; } block = { -1, 0, 0, 0, 0, 0 };

#define PAGES(a, b, c) (!(((a) | (b) | (c)) & 0xfff) && (c))

Result svcMapProcessCodeMemory(Handle process, uint64_t dst, uint64_t src, uint64_t size)
{
   if (process != 1 || block.fd >= 0 || !PAGES(dst, src, size))
      return 1;
   block.fd = memfd_create("block", 0);
   if (block.fd < 0 || pwrite(block.fd, (void *)src, size, 0) != (ssize_t)size)
      return 1;
   if (mmap((void *)dst, size, PROT_NONE, MAP_SHARED | MAP_FIXED_NOREPLACE, block.fd, 0) != (void *)dst)
      return 1;
   mprotect((void *)src, size, PROT_NONE);
   block.at = dst; block.heap = src; block.size = size;
   block.writable = block.maps = 0;
   return 0;
}

Result svcUnmapProcessCodeMemory(Handle process, uint64_t dst, uint64_t src, uint64_t size)
{
   if (process != 1 || block.fd < 0 || block.maps || dst != block.at || src != block.heap || size != block.size)
      return 1;
   mprotect((void *)src, size, PROT_READ | PROT_WRITE);
   if (pread(block.fd, (void *)src, size, 0) != (ssize_t)size)
      return 1;
   munmap((void *)dst, size);
   close(block.fd);
   block.fd = -1;
   return 0;
}

Result svcSetProcessMemoryPermission(Handle process, uint64_t at, uint64_t size, uint32_t perm)
{
   if (process != 1 || block.fd < 0 || at != block.at || size != block.size || perm != Perm_Rw)
      return 1;
   block.writable = 1;
   return mprotect((void *)at, size, PROT_READ | PROT_WRITE) != 0;
}

static bool in_block(uint64_t src, uint64_t size)
{
   return block.fd >= 0 && src >= block.at && size <= block.size && src - block.at <= block.size - size;
}

Result svcMapProcessMemory(void *dst, Handle process, uint64_t src, uint64_t size)
{
   int   of    = fd;
   off_t from  = 0;
   if (process != 1 || !PAGES((uint64_t)dst, src, size))
      return 1;
   if (in_block(src, size))
   {
      static int maps;
      const char *fails = getenv("SWITCH_MAP_FAILS");
      if (!block.writable || (fails && atoi(fails) == ++maps))
         return 1;
      of   = block.fd;
      from = (off_t)(src - block.at);
   }
   else if (way() != WAY_ONE)
      return 1;
   if (mmap(dst, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED_NOREPLACE, of, from) != dst)
      return 1;
   if (of == block.fd)
   {
      block.maps++;
      if (getenv("SWITCH_STATS"))
         fprintf(stderr, "switch: memory mapped at %p\n", dst);
   }
   return 0;
}

Result svcUnmapProcessMemory(void *dst, Handle process, uint64_t src, uint64_t size)
{
   if (process != 1 || munmap(dst, size))
      return 1;
   if (in_block(src, size))
      block.maps--;
   return 0;
}

/* Everything that was taken was given back */
__attribute__((destructor)) static void at_end(void)
{
   if (fd < 0 && block.fd < 0 && !reservations)
      return;
   fprintf(stderr, "switch: memory was left mapped\n");
   _exit(1);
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
