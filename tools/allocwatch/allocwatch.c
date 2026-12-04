/* allocwatch: an LD_PRELOAD shim that records every allocation the core
 * makes during play.
 *
 * The host's dlsym("retro_run") is answered with a wrapper that counts
 * frames, and dlsym("retro_unload_game") with one that ends the watch.
 * From frame ALLOCWATCH_WARMUP on, an allocation on any thread whose first
 * caller outside libc is the core (a library named with ALLOCWATCH_CORE
 * in its path) is logged with the core frames above it; one a driver or
 * library makes for itself is only counted. At exit the log is written to
 * ALLOCWATCH_OUT (or stderr), one site per chain of core frames, as
 * offsets into the core; report.py names them.
 *
 * Lock-free: a record takes its log entry with an atomic add. The
 * libraries' address ranges are read once, at the first allocation
 * watched, so most callers are told apart without dladdr(). */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <execinfo.h>
#include <link.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void *__libc_malloc(size_t);
extern void *__libc_calloc(size_t, size_t);
extern void *__libc_realloc(void *, size_t);
extern void *__libc_memalign(size_t, size_t);

#define LOG   65536
#define CHAIN 12

struct entry
{
   void  *pc[CHAIN];
   int    depth;
   size_t bytes;
   long   frame;
};

static struct entry   log_[LOG];
static unsigned long  logged;     /* entries taken, may pass LOG */
static unsigned long  foreign;
static void         (*real_run)(void);
static void         (*real_unload)(void);
static volatile long  frames;
static volatile int   stopped;
static long           warmup = 60;
static const char    *core_name;
static __thread int   busy;

/* Loaded objects' executable ranges: 1 the core, 0 libc, 2 the rest */
#define RANGES 256
struct range { uintptr_t lo, hi; int kind; };
static struct range   ranges[RANGES];
static int            nranges;
static int            ranges_state; /* 0 unread, 1 reading, 2 ready */

static void run_wrapper(void)    { real_run(); frames++; }
static void unload_wrapper(void) { stopped = 1; real_unload(); }

static int kind_of(const char *name)
{
   if (strstr(name, "libc.so") || strstr(name, "libstdc++"))
      return 0;
   return strstr(name, core_name) ? 1 : 2;
}

static int add_ranges(struct dl_phdr_info *info, size_t size, void *data)
{
   int i;
   (void)size; (void)data;
   for (i = 0; i < info->dlpi_phnum && nranges < RANGES; i++)
      if (info->dlpi_phdr[i].p_type == PT_LOAD
            && (info->dlpi_phdr[i].p_flags & PF_X))
      {
         struct range *r = &ranges[nranges++];
         r->lo   = info->dlpi_addr + info->dlpi_phdr[i].p_vaddr;
         r->hi   = r->lo + info->dlpi_phdr[i].p_memsz;
         r->kind = kind_of(info->dlpi_name ? info->dlpi_name : "");
      }
   return 0;
}

static void read_ranges(void)
{
   int expect = 0;
   if (__atomic_compare_exchange_n(&ranges_state, &expect, 1, 0,
            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
   {
      dl_iterate_phdr(add_ranges, NULL);
      __atomic_store_n(&ranges_state, 2, __ATOMIC_RELEASE);
   }
}

static int in_core(void *pc, int *is_libc)
{
   Dl_info info;
   *is_libc = 0;
   if (__atomic_load_n(&ranges_state, __ATOMIC_ACQUIRE) == 2)
   {
      int i;
      for (i = 0; i < nranges; i++)
         if ((uintptr_t)pc >= ranges[i].lo && (uintptr_t)pc < ranges[i].hi)
         {
            if (!ranges[i].kind)
               *is_libc = 1;
            return ranges[i].kind == 1;
         }
   }
   if (!dladdr(pc, &info) || !info.dli_fname)
      return -1;
   if (strstr(info.dli_fname, "libc.so") || strstr(info.dli_fname, "libstdc++"))
   {
      *is_libc = 1;
      return 0;
   }
   return strstr(info.dli_fname, core_name) != NULL;
}

static void record(size_t size)
{
   void *pcs[48];
   int   n, i, depth = 8;

   if (busy || stopped || frames < warmup || !core_name)
      return;
   busy = 1;
   read_ranges();
   /* Most callers are known in a few frames: the whole chain only for
    * the core's, or past a first few frames all in libc */
again:
   n = backtrace(pcs, depth);
   for (i = 2; i < n; i++)
   {
      int libc, core = in_core(pcs[i], &libc);
      if (libc)
         continue;
      if (core > 0)
      {
         unsigned long slot;
         if (n == depth && depth < 48)
         {
            depth = 48;
            goto again;
         }
         slot = __atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED);
         if (slot < LOG)
         {
            struct entry *e = &log_[slot];
            int j;
            e->depth = 0;
            for (j = i; j < n && e->depth < CHAIN; j++)
               if (in_core(pcs[j], &libc) > 0)
                  e->pc[e->depth++] = pcs[j];
            e->bytes = size;
            e->frame = frames;
         }
      }
      else
         __atomic_fetch_add(&foreign, 1, __ATOMIC_RELAXED);
      break;
   }
   if (i == n && n == depth && depth < 48)
   {
      depth = 48;
      goto again;
   }
   busy = 0;
}

void *malloc(size_t s)                       { record(s);     return __libc_malloc(s); }
void *calloc(size_t n, size_t s)             { record(n * s); return __libc_calloc(n, s); }
void *realloc(void *p, size_t s)             { record(s);     return __libc_realloc(p, s); }
void *aligned_alloc(size_t a, size_t s)      { record(s);     return __libc_memalign(a, s); }
void *memalign(size_t a, size_t s)           { record(s);     return __libc_memalign(a, s); }
int   posix_memalign(void **p, size_t a, size_t s)
{
   record(s);
   *p = __libc_memalign(a, s);
   return *p ? 0 : 12;
}

void *dlsym(void *h, const char *name)
{
   static void *(*real)(void *, const char *);
   void *r;
   if (!real)
   {
      real = (void *(*)(void *, const char *))dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.34");
      if (!real)
         real = (void *(*)(void *, const char *))dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.2.5");
   }
   r = real(h, name);
   if (r && !strcmp(name, "retro_unload_game"))
   {
      real_unload = (void (*)(void))r;
      return (void *)unload_wrapper;
   }
   if (r && !strcmp(name, "retro_run"))
   {
      real_run = (void (*)(void))r;
      return (void *)run_wrapper;
   }
   return r;
}

__attribute__((constructor)) static void init(void)
{
   const char *w = getenv("ALLOCWATCH_WARMUP");
   core_name     = getenv("ALLOCWATCH_CORE");
   if (w)
      warmup = atol(w);
}

__attribute__((destructor)) static void fini(void)
{
   const char   *out = getenv("ALLOCWATCH_OUT");
   unsigned long k, n = logged < LOG ? logged : LOG;
   FILE         *f;

   busy = 1;
   if (!(f = out ? fopen(out, "a") : stderr))
      return;
   for (k = 0; k < n; k++)
   {
      int j;
      fprintf(f, "SITE n=1 bytes=%lu first_frame=%ld chain",
            (unsigned long)log_[k].bytes, log_[k].frame);
      for (j = 0; j < log_[k].depth; j++)
      {
         Dl_info info;
         uintptr_t off = 0;
         if (dladdr(log_[k].pc[j], &info) && info.dli_fbase)
            off = (uintptr_t)log_[k].pc[j] - (uintptr_t)info.dli_fbase;
         fprintf(f, " 0x%lx", (unsigned long)off);
      }
      fputc('\n', f);
   }
   fprintf(f, "TOTAL %lu after %ld frames (warmup %ld), %lu by drivers and libraries\n",
         logged, frames, warmup, foreign);
   if (out)
      fclose(f);
}
