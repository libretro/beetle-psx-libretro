/* rhi/rhi_gl_ring.h against a GPU that never finishes anything before it is
 * waited for: no byte may be written that a draw issued earlier and not
 * waited for still reads. Used as rhi_lib_gl.c does: a window of a third of
 * the ring for vertices of which a flush fills some, just what a flush has
 * for indices, and for uploads the same without waiting: one that finds no
 * room does without, and the GPU gets on by itself.
 *
 *   sh tools/glhost/ring_lanes.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>
#include <boolean.h>

typedef unsigned int GLenum;
typedef unsigned int GLbitfield;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;
typedef uint64_t GLuint64;
typedef struct fake_sync { unsigned long at; } *GLsync;
#define BEETLE_GL_APIENTRYP *
#define GL_MAP_WRITE_BIT              0x0002
#define GL_SYNC_GPU_COMMANDS_COMPLETE 0x9117
#define GL_SYNC_FLUSH_COMMANDS_BIT    0x0001
#define GL_TIMEOUT_EXPIRED            0x911B
#define GL_CONDITION_SATISFIED        0x911C

#define RING_BYTES (12 * 640)
static uint8_t       storage[RING_BYTES];
static unsigned long read_by[RING_BYTES]; /* the last draw to read it */
static unsigned long issued, done, waits, refused;
static long          syncs;
static bool          is_mapped;

static void *glMapBufferRange(GLenum target, GLintptr at, GLsizeiptr n, GLbitfield flags)
{
   (void)target; (void)at; (void)n; (void)flags;
   is_mapped = true;
   return storage;
}
static void glUnmapBuffer(GLenum target) { (void)target; is_mapped = false; }
static GLsync glFenceSync(GLenum what, GLbitfield flags)
{
   GLsync s = (GLsync)malloc(sizeof(*s));
   (void)what; (void)flags;
   s->at = issued;
   syncs++;
   return s;
}
static void glDeleteSync(GLsync s) { free(s); syncs--; }
static GLenum glClientWaitSync(GLsync s, GLbitfield flags, GLuint64 ns)
{
   static unsigned slow;
   if (!ns)
   {
      if (s->at > done)
         refused++;
      return s->at > done ? GL_TIMEOUT_EXPIRED : GL_CONDITION_SATISFIED;
   }
   if (!(flags & GL_SYNC_FLUSH_COMMANDS_BIT) || ++slow % 3 == 0)
      return GL_TIMEOUT_EXPIRED;
   if (s->at > done)
   {
      done = s->at;
      waits++;
   }
   return GL_CONDITION_SATISFIED;
}

#include "../../rhi/rhi_gl_ring.h"

static void fake_storage(GLenum target, GLsizeiptr n, const void *data, GLbitfield flags)
{
   (void)target; (void)n; (void)data; (void)flags;
}

static unsigned rnd(void)
{
   static unsigned long s = 12345;
   s = (s * 1103515245ul + 12345ul) & 0x7ffffffful;
   return (unsigned)(s >> 8);
}

/* window: what is asked for before it is known how much is written; 0: that */
static int run(const char *name, size_t window, size_t most, bool wait)
{
   gl_ring       ring;
   size_t        at = 0, i, n, back = 0;
   unsigned      turn, wraps = 0;
   unsigned long bad = 0;

   memset(read_by, 0, sizeof(read_by));
   issued = done = waits = refused = 0;
   if (!gl_ring_make(&ring, fake_storage, 0, RING_BYTES))
      return 1;
   for (turn = 0; turn < 200000; turn++)
   {
      size_t was = at;
      n  = rnd() % (rnd() % 4 ? most / 8 : most + 1);
      if (!wait && rnd() % 8 == 0 && done < issued)
         done += 1 + rnd() % (issued - done);
      at = gl_ring_window(&ring, at, window ? window : n, wait);
      if (at == GL_RING_BUSY)
      {
         at = was;
         continue;
      }
      if (at < was)
         wraps++;
      if (at + (window ? window : n) > RING_BYTES)
         bad++;
      else
         for (i = at; i < at + n; i++)
            if (read_by[i] > done)
               bad++;
      issued++;
      for (i = at; i < at + n && i < RING_BYTES; i++)
         read_by[i] = issued;
      if (issued - done > back)
         back = issued - done;
      gl_ring_passed(&ring, at, at + n);
      at += n;
   }
   gl_ring_free(&ring, 0);
   printf("%s: %u times round, %lu waits, %lu refused, up to %lu in flight, %lu bytes written too early, %ld fences left\n",
         name, wraps, waits, refused, (unsigned long)back, bad, syncs);
   return bad || syncs || is_mapped || !wraps || (wait ? !waits : waits || !refused);
}

int main(void)
{
   gl_ring none;
   int     fail = 0;
   if (gl_ring_make(&none, NULL, 0, RING_BYTES) || none.held)
   {
      printf("a ring without storage\n");
      fail = 1;
   }
   gl_ring_free(&none, 0);
   is_mapped = false;
   fail |= run("vertices", RING_BYTES / 3, RING_BYTES / 3, true);
   fail |= run("indices", 0, RING_BYTES / 16, true);
   fail |= run("uploads", 0, RING_BYTES, false);
   return fail;
}
