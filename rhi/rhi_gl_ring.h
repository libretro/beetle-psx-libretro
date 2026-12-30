#ifndef RHI_GL_RING_H__
#define RHI_GL_RING_H__

/* A buffer object that is mapped once, for good, and written front to back,
 * round and round: the CPU writes straight into it, and draws and uploads
 * read it, with no map and unmap around each. On a driver that runs GL on a thread of its
 * own those two make the caller wait for that thread to catch up.
 *
 * Nothing renames the storage at the wrap, so what draws may still read is
 * kept off by fences, one for each of the ring's parts: put there once the
 * last draw out of the part was issued, and waited for before the part is
 * written again, which is most of a ring later.
 *
 * Desktop OpenGL with GL_ARB_buffer_storage (4.4). gl_ring_make is false
 * without it, and the caller keeps to maps of its own.
 *
 * Included by rhi_lib_gl.c, after its GL headers. */

#if !defined(HAVE_OPENGLES) && !defined(HAVE_OPENGLES2) && !defined(HAVE_OPENGLES3) \
   && defined(GL_SYNC_GPU_COMMANDS_COMPLETE)
#define RHI_GL_HAVE_RING
#endif

#ifndef GL_MAP_PERSISTENT_BIT
#define GL_MAP_PERSISTENT_BIT 0x0040
#endif
#ifndef GL_MAP_COHERENT_BIT
#define GL_MAP_COHERENT_BIT   0x0080
#endif

#define GL_RING_PARTS 12

typedef void (BEETLE_GL_APIENTRYP PFN_BEETLE_GL_BUFFERSTORAGE)(GLenum target,
      GLsizeiptr size, const void *data, GLbitfield flags);

typedef struct gl_ring
{
   uint8_t *held;                /* all of it; NULL: not one of these */
#ifdef RHI_GL_HAVE_RING
   size_t   part, size;          /* bytes */
   GLsync   fence[GL_RING_PARTS];
#endif
} gl_ring;

/* Storage for the buffer bound to target; bytes a multiple of GL_RING_PARTS.
 * False: the buffer still has none, or (after a map that failed) one that
 * must not be used - the caller makes another buffer. */
static bool gl_ring_make(gl_ring *ring, PFN_BEETLE_GL_BUFFERSTORAGE storage,
      GLenum target, size_t bytes)
{
   memset(ring, 0, sizeof(*ring));
#ifdef RHI_GL_HAVE_RING
   if (storage)
   {
      const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT
            | GL_MAP_COHERENT_BIT;
      storage(target, (GLsizeiptr)bytes, NULL, flags);
      ring->size = bytes;
      ring->part = bytes / GL_RING_PARTS;
      ring->held = (uint8_t *)glMapBufferRange(target, 0, (GLsizeiptr)bytes, flags);
   }
#else
   (void)storage;
   (void)target;
   (void)bytes;
#endif
   return ring->held != NULL;
}

/* The draws out of [from, to) are issued, and nothing before to is written
 * again until the ring comes round. */
static void gl_ring_passed(gl_ring *ring, size_t from, size_t to)
{
#ifdef RHI_GL_HAVE_RING
   size_t i;
   if (!ring->held)
      return;
   for (i = from / ring->part; i < to / ring->part; i++)
   {
      if (ring->fence[i])
         glDeleteSync(ring->fence[i]);
      ring->fence[i] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
   }
#else
   (void)ring;
   (void)from;
   (void)to;
#endif
}

/* Where the next `bytes` can be written: at `at`, behind what was drawn, or
 * at the start if they do not fit there. The draws of the last time round are
 * done with them then. Those are what the ring holds besides back, so this
 * waits only for a GPU that is frames behind - or, without wait, gives
 * GL_RING_BUSY then, and the caller does without the ring. */
#define GL_RING_BUSY ((size_t)-1)
static size_t gl_ring_window(gl_ring *ring, size_t at, size_t bytes, bool wait)
{
#ifdef RHI_GL_HAVE_RING
   size_t i;
   if (!ring->held || !bytes)
      return at;
   if (at + bytes > ring->size)
   {
      gl_ring_passed(ring, at, ring->size);
      at = 0;
   }
   for (i = at / ring->part; i <= (at + bytes - 1) / ring->part; i++)
   {
      GLenum got;
      if (!ring->fence[i])
         continue;
      do
         got = glClientWaitSync(ring->fence[i], GL_SYNC_FLUSH_COMMANDS_BIT,
               wait ? (GLuint64)1000000000 : (GLuint64)0);
      while (wait && got == GL_TIMEOUT_EXPIRED);
      if (got == GL_TIMEOUT_EXPIRED)
         return GL_RING_BUSY;
      glDeleteSync(ring->fence[i]);
      ring->fence[i] = 0;
   }
#else
   (void)ring;
   (void)bytes;
   (void)wait;
#endif
   return at;
}

/* Before the buffer, which is bound to target, is deleted. */
static void gl_ring_free(gl_ring *ring, GLenum target)
{
#ifdef RHI_GL_HAVE_RING
   unsigned i;
   for (i = 0; i < GL_RING_PARTS; i++)
      if (ring->fence[i])
         glDeleteSync(ring->fence[i]);
   if (ring->held)
      glUnmapBuffer(target);
#else
   (void)target;
#endif
   memset(ring, 0, sizeof(*ring));
}

#endif
