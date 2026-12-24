/* null_gpu: the part of libnx deko3d stands on, for running the real
 * deko3d library where there is no Switch (tools/dkhost/nullgpu.sh). The
 * library is built as devkitPro builds its debug one, so its own checks of
 * every call run, and it writes the GPU's command words for real.
 *
 * There is no GPU behind it and nothing is drawn. What the GPU would be
 * sent is walked when a fence is waited for: every word has to be part of
 * a well formed command, the addresses of targets, vertices, indices,
 * constants, descriptor sets, copies and compute jobs have to be memory
 * that is mapped, and the semaphores fences wait for are written as the
 * stream says. A breach is printed and counted. C99, test tool only. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include "dk_model.h"

static unsigned breaches;
static unsigned long long words, jobs, copies, buffers, lists;

unsigned dk_model_errors(void)
{
   fprintf(stderr, "[nullgpu] %llu command words in %llu lists: %llu compute jobs, %llu copies, "
         "%llu buffers bound; breaches %u\n", words, lists, jobs, copies, buffers, breaches);
   return breaches || !words;
}
int dk_model_fence_flushed(const DkFence *fence) { (void)fence; return 1; }
/* (dk_image.h: type, flags) */
unsigned dk_model_image_flags(const DkImage *image)
{
   u32 w[2];
   memcpy(w, image, sizeof(w));
   return w[1];
}
int dk_model_image_read(const DkImage *image, unsigned w, unsigned h, float *rgba)
{ (void)image; (void)w; (void)h; (void)rgba; return 0; }

static void breach(const char *what, u64 a, u64 b)
{
   if (breaches++ < 20)
      fprintf(stderr, "[nullgpu] breach: %s (%llx, %llx)\n", what, (unsigned long long)a, (unsigned long long)b);
}

/* ---- memory ---- */
#define MAX_MAPS 4096
static struct { void *cpu; u32 size; bool used; } maps[MAX_MAPS];
static struct { u64 iova; u32 map; bool used; } spaces[MAX_MAPS];
static u64 next_iova = 0x500000000ull;

Result nvMapInit(void) { return 0; }
void nvMapExit(void) {}
Result nvMapCreate(NvMap *m, void *cpu_addr, u32 size, u32 align, NvKind kind, bool cached)
{
   u32 i;
   for (i = 1; i < MAX_MAPS && maps[i].used; i++) ;
   if (i == MAX_MAPS || ((uintptr_t)cpu_addr & 0xfff) || (size & 0xfff))
   {
      breach("memory map", (u64)(uintptr_t)cpu_addr, size);
      return 1;
   }
   (void)align;
   maps[i].cpu  = cpu_addr;
   maps[i].size = size;
   maps[i].used = true;
   memset(m, 0, sizeof(*m));
   m->handle = m->id = i;
   m->size = size;
   m->cpu_addr = cpu_addr;
   m->kind = kind;
   m->has_init = true;
   m->is_cpu_cacheable = cached;
   return 0;
}
void nvMapClose(NvMap *m) { if (m->has_init) maps[m->handle].used = false; m->has_init = false; }

static u8 *mapped(u64 iova, u64 size)
{
   u32 i;
   for (i = 0; i < MAX_MAPS; i++)
      if (spaces[i].used && iova >= spaces[i].iova && iova + size <= spaces[i].iova + maps[spaces[i].map].size)
         return (u8 *)maps[spaces[i].map].cpu + (iova - spaces[i].iova);
   return NULL;
}
Result nvAddressSpaceCreate(NvAddressSpace *a, u32 page_size)
{ memset(a, 0, sizeof(*a)); a->page_size = page_size; a->has_init = true; return 0; }
void nvAddressSpaceClose(NvAddressSpace *a) { a->has_init = false; }
Result nvAddressSpaceAlloc(NvAddressSpace *a, bool sparse, u64 size, iova_t *out)
{
   (void)a; (void)sparse;
   next_iova = (next_iova + size - 1) & ~(size - 1);
   *out = next_iova;
   next_iova += size;
   return 0;
}
Result nvAddressSpaceFree(NvAddressSpace *a, iova_t iova, u64 size) { (void)a; (void)iova; (void)size; return 0; }
Result nvAddressSpaceMapFixed(NvAddressSpace *a, u32 handle, bool cached, NvKind kind, iova_t iova)
{
   u32 i;
   (void)a; (void)cached; (void)kind;
   for (i = 0; i < MAX_MAPS && spaces[i].used; i++) ;
   if (i == MAX_MAPS)
      return 1;
   spaces[i].iova = iova;
   spaces[i].map  = handle;
   spaces[i].used = true;
   return 0;
}
Result nvAddressSpaceMap(NvAddressSpace *a, u32 handle, bool cached, NvKind kind, iova_t *out)
{
   *out = next_iova;
   /* (a hole behind each, for what runs over) */
   next_iova += ((u64)maps[handle].size + 0x3ffff) & ~0x1ffffull;
   return nvAddressSpaceMapFixed(a, handle, cached, kind, *out);
}
Result nvAddressSpaceModify(NvAddressSpace *a, iova_t iova, u64 offset, u64 size, NvKind kind)
{
   (void)kind;
   if (((iova + offset) | size) & (a->page_size - 1) || !mapped(iova + offset, size))
      breach("memory kind changed", iova + offset, size);
   return 0;
}
Result nvAddressSpaceUnmap(NvAddressSpace *a, iova_t iova)
{
   u32 i;
   (void)a;
   for (i = 0; i < MAX_MAPS; i++)
      if (spaces[i].used && spaces[i].iova == iova)
      {
         spaces[i].used = false;
         return 0;
      }
   breach("unmap", iova, 0);
   return 0;
}

/* ---- the channel ---- */
typedef struct entry { u64 iova; u64 count; NvGpuChannel *channel; bool ready; } entry;
static entry *entries;
static size_t num_entries, cap_entries, num_ready;

/* One register of an engine written */
static void method(u32 sub, u32 m, u32 v)
{
   static u32 regs[8][0x2000];
   u64 a;
   regs[sub][m] = v;
#define ADDRESS(lo) (((u64)regs[sub][(lo) - 1] << 32) | regs[sub][lo])
   if (sub == 0)
   {
      if (m == 0x6c3 && !(v & 3))                                /* a semaphore's release */
      {
         u8 *p = mapped(ADDRESS(0x6c1), 4);
         if (p) memcpy(p, &regs[0][0x6c2], 4);
         else   breach("semaphore", ADDRESS(0x6c1), 0);
      }
      else if (m == 0x8e2)                                       /* a constant buffer */
      {
         buffers++;
         if (!mapped(ADDRESS(0x8e2), regs[0][0x8e0]))
            breach("constant buffer", ADDRESS(0x8e2), regs[0][0x8e0]);
      }
      else if (m >= 0x700 && m < 0x740 && (m & 3) == 2)          /* a vertex buffer's start */
      {
         buffers++;
         a = ADDRESS(m);
         if (a != 0x1000 && !mapped(a, 1))
            breach("vertex buffer", a, m);
      }
      else if (m >= 0x7c0 && m < 0x7e0 && (m & 1))               /* and its last byte */
      {
         a = ADDRESS(m);
         if (a != 0xfff && !mapped(a, 1))
            breach("vertex buffer's end", a, m);
      }
      else if (m == 0x5f3 && !mapped(ADDRESS(m), 4))
         breach("index buffer", ADDRESS(m), 0);
      else if (m >= 0x200 && m < 0x280 && (m & 15) == 4 && v && !mapped(ADDRESS(m - 3), 512))
         breach("colour target", ADDRESS(m - 3), v);
      else if (m == 0x3f9 && !mapped(ADDRESS(m), 512))
         breach("depth target", ADDRESS(m), 0);
   }
   if ((sub == 0 || sub == 1) && (m == 0x559 || m == 0x55f) && !mapped(ADDRESS(m - 1), ((u64)v + 1) * 32))
      breach("descriptor set", ADDRESS(m - 1), v);
   if (sub == 1 && m == 0xad)
   {
      jobs++;
      if (!mapped((u64)v << 8, 256))
         breach("compute job", (u64)v << 8, 0);
   }
   if (sub == 4 && m == 0xc0)
   {
      copies++;
      if (!mapped(ADDRESS(0x101), 1) || !mapped(ADDRESS(0x103), 1))
         breach("copy", ADDRESS(0x101), ADDRESS(0x103));
   }
}
static void walk(const entry *e)
{
   /* (a command's words may go on in the next piece of the stream) */
   static u32 left, mode, sub, at;
   const u8 *p = mapped(e->iova, e->count * 4);
   u64 i;
   lists++;
   if (!p)
   {
      breach("command memory", e->iova, e->count);
      return;
   }
   for (i = 0; i < e->count; i++)
   {
      u32 w;
      memcpy(&w, p + i * 4, 4);
      words++;
      if (left)
      {
         method(sub, at & 0x1fff, w);
         if (mode == 1)
            at++;
         else if (mode == 5)
         {
            at++;
            mode = 3;
         }
         left--;
         continue;
      }
      if (!w)
         continue;
      mode = w >> 29;
      sub  = (w >> 13) & 7;
      at   = w & 0x1fff;
      if (mode == 4)
         method(sub, at, (w >> 16) & 0x1fff);
      else if (mode == 1 || mode == 3 || mode == 5)
         left = (w >> 16) & 0x1fff;
      else
      {
         breach("not a command word", w, e->iova + i * 4);
         return;
      }
   }
}
/* What has been kicked off, in its order; or, with a channel, what it has
 * left is dropped */
static void run_ready(NvGpuChannel *closed)
{
   size_t i, left = 0;
   for (i = 0; i < num_entries; i++)
      if (entries[i].ready)
         walk(&entries[i]);
      else if (!closed || entries[i].channel != closed)
         entries[left++] = entries[i];
   num_entries = left;
   num_ready = 0;
}

Result nvInitialize(void) { return 0; }
void nvExit(void) {}
Result nvGpuInit(void) { return 0; }
void nvGpuExit(void) {}
Result nvFenceInit(void) { return 0; }
void nvFenceExit(void) {}
const nvioctl_gpu_characteristics *nvGpuGetCharacteristics(void)
{
   static nvioctl_gpu_characteristics c;
   c.num_gpc = 1;
   c.num_tpc_per_gpc = 2;
   c.sm_arch_warp_count = 128;
   return &c;
}
u32 nvGpuGetZcullCtxSize(void) { return 0x10000; }
const nvioctl_zcull_info *nvGpuGetZcullInfo(void)
{
   static const u32 z[10] = { 0x20, 0x20, 0x400, 0x800, 0x20, 0x20, 0xc0, 0x20, 0x40, 0x10 };
   return (const nvioctl_zcull_info *)(const void *)z;
}
Result nvGpuGetTimestamp(u64 *ts) { *ts = 0; return 0; }
Result nvGpuChannelCreate(NvGpuChannel *c, struct NvAddressSpace *as, NvChannelPriority prio)
{ static u32 id; (void)as; (void)prio; memset(c, 0, sizeof(*c)); c->fence.id = ++id; return 0; }
void nvGpuChannelClose(NvGpuChannel *c) { run_ready(c); }
Result nvGpuChannelZcullBind(NvGpuChannel *c, iova_t iova) { (void)c; (void)iova; return 0; }
Result nvGpuChannelAppendEntry(NvGpuChannel *c, iova_t start, size_t num, u32 flags, u32 threshold)
{
   (void)flags;
   if (num_entries == cap_entries)
   {
      cap_entries = cap_entries ? cap_entries * 2 : 1024;
      entries = realloc(entries, cap_entries * sizeof(*entries));
   }
   entries[num_entries].iova    = start;
   entries[num_entries].count   = num;
   entries[num_entries].channel = c;
   entries[num_entries++].ready = false;
   c->num_entries++;
   return threshold && c->num_entries >= threshold ? nvGpuChannelKickoff(c) : 0;
}
Result nvGpuChannelKickoff(NvGpuChannel *c)
{
   size_t i;
   for (i = 0; i < num_entries; i++)
      if (entries[i].channel == c && !entries[i].ready)
      {
         entries[i].ready = true;
         num_ready++;
      }
   c->fence.value += c->fence_incr;
   c->fence_incr = 0;
   c->num_entries = 0;
   return 0;
}
Result nvGpuChannelGetErrorNotification(NvGpuChannel *c, NvNotification *n) { (void)c; memset(n, 0, sizeof(*n)); return 0; }
Result nvGpuChannelGetErrorInfo(NvGpuChannel *c, NvError *e) { (void)c; memset(e, 0, sizeof(*e)); return 0; }
Result nvFenceWait(NvFence *f, s32 timeout)
{
   (void)f; (void)timeout;
   if (!num_ready)
   {
      /* (it would wait for ever) */
      breach("waiting for work that was not flushed", num_entries, 0);
      exit(4);
   }
   run_ready(NULL);
   return 0;
}
Result nvMultiFenceWait(NvMultiFence *f, s32 timeout) { (void)f; (void)timeout; return 0; }

void armDCacheFlush(void *addr, size_t size) { (void)addr; (void)size; }
void mutexLock(Mutex *m) { (void)m; }
void mutexUnlock(Mutex *m) { (void)m; }
u32 __nx_applet_exit_mode;
