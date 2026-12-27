#ifndef RHI_GL_KEPT_H
#define RHI_GL_KEPT_H

/* What the OpenGL renderer last set of the state it reads back or sets most.
 *
 * Passes that run in the middle of others leave the state as they found it.
 * To ask the driver what that was makes one that runs behind the program, on
 * a thread of its own, catch up first. All of it was set here: it is noted as
 * it is set, and not set again to what it is. Where it is not known nothing
 * here has set it since somebody else had the context, so nothing here counts
 * on it: it is set to GL's default, not asked for.
 *
 * Included after the GL headers by the one file that calls GL; the names of
 * the calls are these functions' from there on. gl_kept_forget() goes
 * wherever somebody else may have used the context: the frontend between
 * frames, or a context that is new. Built with GL_KEPT_CHECK the renderer
 * asks the driver after all, at every call, and stops where the two differ. */

#define GL_KEPT_UNITS 8

enum gl_kept_cap
{
   GL_KEPT_SCISSOR = 0,
   GL_KEPT_BLEND,
   GL_KEPT_DEPTH,
   GL_KEPT_STENCIL,
   GL_KEPT_CAPS
};

/* What is known: a bit for each capability, then these, then the units' */
#define GL_KEPT_PROGRAM  (1u << 4)
#define GL_KEPT_VAO      (1u << 5)
#define GL_KEPT_ARRAY    (1u << 6)
#define GL_KEPT_ACTIVE   (1u << 7)
#define GL_KEPT_VIEWPORT (1u << 8)
#define GL_KEPT_DRAW_FBO (1u << 9)
#define GL_KEPT_READ_FBO (1u << 10)
#define GL_KEPT_UNIT(u)  (1u << (16 + (u)))

static struct
{
   unsigned  kept_known;
   unsigned  kept_on;       /* the capabilities, a bit each */
   GLuint    kept_program;
   GLuint    kept_vao;
   GLuint    kept_array;
   unsigned  kept_active;   /* counted from GL_TEXTURE0 */
   GLint     kept_viewport[4];
   GLuint    kept_draw_fbo;
   GLuint    kept_read_fbo;
   GLuint    kept_texture[GL_KEPT_UNITS];   /* GL_TEXTURE_2D's */
} gl_kept;

#ifdef GL_KEPT_CHECK
static void gl_kept_check_one(GLenum name, unsigned bit, GLint kept)
{
   GLint is = 0;
   if (!(gl_kept.kept_known & bit))
      return;
   glGetIntegerv(name, &is);
   if (is == kept)
      return;
   fprintf(stderr, "gl_kept: 0x%x is %d, not %d\n", (unsigned)name, (int)is, (int)kept);
   abort();
}

static void gl_kept_check(void)
{
   static const GLenum caps[GL_KEPT_CAPS] = {
      GL_SCISSOR_TEST, GL_BLEND, GL_DEPTH_TEST, GL_STENCIL_TEST
   };
   int i;
   for (i = 0; i < GL_KEPT_CAPS; i++)
      gl_kept_check_one(caps[i], 1u << i, (GLint)((gl_kept.kept_on >> i) & 1u));
   gl_kept_check_one(GL_CURRENT_PROGRAM, GL_KEPT_PROGRAM, (GLint)gl_kept.kept_program);
   gl_kept_check_one(GL_VERTEX_ARRAY_BINDING, GL_KEPT_VAO, (GLint)gl_kept.kept_vao);
   gl_kept_check_one(GL_ARRAY_BUFFER_BINDING, GL_KEPT_ARRAY, (GLint)gl_kept.kept_array);
   gl_kept_check_one(GL_ACTIVE_TEXTURE, GL_KEPT_ACTIVE,
         (GLint)(GL_TEXTURE0 + gl_kept.kept_active));
   if ((gl_kept.kept_known & GL_KEPT_ACTIVE) && gl_kept.kept_active < GL_KEPT_UNITS)
      gl_kept_check_one(GL_TEXTURE_BINDING_2D, GL_KEPT_UNIT(gl_kept.kept_active),
            (GLint)gl_kept.kept_texture[gl_kept.kept_active]);
#ifdef GL_READ_FRAMEBUFFER
   gl_kept_check_one(GL_DRAW_FRAMEBUFFER_BINDING, GL_KEPT_DRAW_FBO, (GLint)gl_kept.kept_draw_fbo);
   gl_kept_check_one(GL_READ_FRAMEBUFFER_BINDING, GL_KEPT_READ_FBO, (GLint)gl_kept.kept_read_fbo);
#endif
   if (gl_kept.kept_known & GL_KEPT_VIEWPORT)
   {
      GLint is[4];
      glGetIntegerv(GL_VIEWPORT, is);
      if (memcmp(is, gl_kept.kept_viewport, sizeof(is)))
      {
         fprintf(stderr, "gl_kept: another viewport\n");
         abort();
      }
   }
}
#else
#define gl_kept_check() ((void)0)
#endif

static void gl_kept_forget(void)
{
   gl_kept.kept_known = 0;
}

/* Whether @value is new for what @bit stands for; from here on it is that. */
static bool gl_kept_change(unsigned bit, GLuint *slot, GLuint value)
{
   if ((gl_kept.kept_known & bit) && *slot == value)
      return false;
   *slot = value;
   gl_kept.kept_known |= bit;
   return true;
}

static int gl_kept_cap(GLenum cap)
{
   switch (cap)
   {
      case GL_SCISSOR_TEST: return GL_KEPT_SCISSOR;
      case GL_BLEND:        return GL_KEPT_BLEND;
      case GL_DEPTH_TEST:   return GL_KEPT_DEPTH;
      case GL_STENCIL_TEST: return GL_KEPT_STENCIL;
   }
   return -1;
}

static bool gl_kept_switch(GLenum cap, bool on)
{
   const int      i    = gl_kept_cap(cap);
   const unsigned bit  = i < 0 ? 0u : 1u << i;
   const unsigned want = on ? bit : 0u;
   if (!bit)
      return true;
   if ((gl_kept.kept_known & bit) && (gl_kept.kept_on & bit) == want)
      return false;
   gl_kept.kept_known |= bit;
   gl_kept.kept_on     = (gl_kept.kept_on & ~bit) | want;
   return true;
}

static void gl_kept_enable(GLenum cap)
{
   gl_kept_check();
   if (gl_kept_switch(cap, true))
      glEnable(cap);
}

static void gl_kept_disable(GLenum cap)
{
   gl_kept_check();
   if (gl_kept_switch(cap, false))
      glDisable(cap);
}

static GLboolean gl_kept_is_enabled(GLenum cap)
{
   const int      i   = gl_kept_cap(cap);
   const unsigned bit = i < 0 ? 0u : 1u << i;
   if (!bit)
      return glIsEnabled(cap);
   if (!(gl_kept.kept_known & bit))
      gl_kept_disable(cap);
   return (gl_kept.kept_on & bit) ? GL_TRUE : GL_FALSE;
}

static void gl_kept_use_program(GLuint id)
{
   gl_kept_check();
   if (gl_kept_change(GL_KEPT_PROGRAM, &gl_kept.kept_program, id))
      glUseProgram(id);
}

static void gl_kept_bind_vertex_array(GLuint id)
{
   gl_kept_check();
   if (gl_kept_change(GL_KEPT_VAO, &gl_kept.kept_vao, id))
      glBindVertexArray(id);
}

static void gl_kept_bind_buffer(GLenum target, GLuint id)
{
   gl_kept_check();
   if (target != GL_ARRAY_BUFFER
         || gl_kept_change(GL_KEPT_ARRAY, &gl_kept.kept_array, id))
      glBindBuffer(target, id);
}

static void gl_kept_active_texture(GLenum unit)
{
   const unsigned u = (unsigned)(unit - GL_TEXTURE0);
   gl_kept_check();
   if ((gl_kept.kept_known & GL_KEPT_ACTIVE) && gl_kept.kept_active == u)
      return;
   gl_kept.kept_active = u;
   gl_kept.kept_known |= GL_KEPT_ACTIVE;
   glActiveTexture(unit);
}

/* The bit of the active unit's texture; 0 where the unit is not known, or
 * one of those that are not kept. */
static unsigned gl_kept_unit_bit(void)
{
   return (gl_kept.kept_known & GL_KEPT_ACTIVE)
      && gl_kept.kept_active < GL_KEPT_UNITS
      ? GL_KEPT_UNIT(gl_kept.kept_active) : 0u;
}

static void gl_kept_bind_texture(GLenum target, GLuint id)
{
   gl_kept_check();
   if (target == GL_TEXTURE_2D)
   {
      const unsigned bit = gl_kept_unit_bit();
      if (bit)
      {
         if (!gl_kept_change(bit, &gl_kept.kept_texture[gl_kept.kept_active], id))
            return;
      }
      else if (!(gl_kept.kept_known & GL_KEPT_ACTIVE))
         /* (it may be any unit's) */
         gl_kept.kept_known &= GL_KEPT_UNIT(0) - 1u;
   }
   glBindTexture(target, id);
}

static void gl_kept_viewport(GLint x, GLint y, GLsizei w, GLsizei h)
{
   GLint *v = gl_kept.kept_viewport;
   gl_kept_check();
   if ((gl_kept.kept_known & GL_KEPT_VIEWPORT)
         && v[0] == x && v[1] == y && v[2] == (GLint)w && v[3] == (GLint)h)
      return;
   v[0] = x;
   v[1] = y;
   v[2] = (GLint)w;
   v[3] = (GLint)h;
   gl_kept.kept_known |= GL_KEPT_VIEWPORT;
   glViewport(x, y, w, h);
}

static void gl_kept_bind_framebuffer(GLenum target, GLuint id)
{
   bool change;
   gl_kept_check();
#ifdef GL_READ_FRAMEBUFFER
   if (target == GL_READ_FRAMEBUFFER)
      change = gl_kept_change(GL_KEPT_READ_FBO, &gl_kept.kept_read_fbo, id);
   else if (target == GL_DRAW_FRAMEBUFFER)
      change = gl_kept_change(GL_KEPT_DRAW_FBO, &gl_kept.kept_draw_fbo, id);
   else
#endif
   {
      change  = gl_kept_change(GL_KEPT_READ_FBO, &gl_kept.kept_read_fbo, id);
      change |= gl_kept_change(GL_KEPT_DRAW_FBO, &gl_kept.kept_draw_fbo, id);
   }
   if (change)
      glBindFramebuffer(target, id);
}

/* What is deleted while it is bound is not from then on, and its name may be
 * another's next. (A program stays until another is used.) */
static void gl_kept_gone(unsigned bit, GLuint *slot, GLuint id)
{
   if (id && (gl_kept.kept_known & bit) && *slot == id)
      *slot = 0;
}

static void gl_kept_delete_vertex_arrays(GLsizei n, const GLuint *ids)
{
   GLsizei i;
   for (i = 0; i < n; i++)
      gl_kept_gone(GL_KEPT_VAO, &gl_kept.kept_vao, ids[i]);
   glDeleteVertexArrays(n, ids);
}

static void gl_kept_delete_buffers(GLsizei n, const GLuint *ids)
{
   GLsizei i;
   for (i = 0; i < n; i++)
      gl_kept_gone(GL_KEPT_ARRAY, &gl_kept.kept_array, ids[i]);
   glDeleteBuffers(n, ids);
}

static void gl_kept_delete_framebuffers(GLsizei n, const GLuint *ids)
{
   GLsizei i;
   for (i = 0; i < n; i++)
   {
      gl_kept_gone(GL_KEPT_READ_FBO, &gl_kept.kept_read_fbo, ids[i]);
      gl_kept_gone(GL_KEPT_DRAW_FBO, &gl_kept.kept_draw_fbo, ids[i]);
   }
   glDeleteFramebuffers(n, ids);
}

static void gl_kept_delete_textures(GLsizei n, const GLuint *ids)
{
   GLsizei  i;
   unsigned u;
   for (i = 0; i < n; i++)
      for (u = 0; u < GL_KEPT_UNITS; u++)
         gl_kept_gone(GL_KEPT_UNIT(u), &gl_kept.kept_texture[u], ids[i]);
   glDeleteTextures(n, ids);
}

static void gl_kept_get_integerv(GLenum name, GLint *out)
{
   gl_kept_check();
   switch (name)
   {
      case GL_CURRENT_PROGRAM:
         if (!(gl_kept.kept_known & GL_KEPT_PROGRAM))
            gl_kept_use_program(0);
         *out = (GLint)gl_kept.kept_program;
         return;
      case GL_VERTEX_ARRAY_BINDING:
         if (!(gl_kept.kept_known & GL_KEPT_VAO))
            gl_kept_bind_vertex_array(0);
         *out = (GLint)gl_kept.kept_vao;
         return;
      case GL_ARRAY_BUFFER_BINDING:
         if (!(gl_kept.kept_known & GL_KEPT_ARRAY))
            gl_kept_bind_buffer(GL_ARRAY_BUFFER, 0);
         *out = (GLint)gl_kept.kept_array;
         return;
#ifdef GL_READ_FRAMEBUFFER
      case GL_DRAW_FRAMEBUFFER_BINDING:
         if (!(gl_kept.kept_known & GL_KEPT_DRAW_FBO))
            gl_kept_bind_framebuffer(GL_DRAW_FRAMEBUFFER, 0);
         *out = (GLint)gl_kept.kept_draw_fbo;
         return;
      case GL_READ_FRAMEBUFFER_BINDING:
         if (!(gl_kept.kept_known & GL_KEPT_READ_FBO))
            gl_kept_bind_framebuffer(GL_READ_FRAMEBUFFER, 0);
         *out = (GLint)gl_kept.kept_read_fbo;
         return;
#endif
      case GL_ACTIVE_TEXTURE:
         if (!(gl_kept.kept_known & GL_KEPT_ACTIVE))
            gl_kept_active_texture(GL_TEXTURE0);
         *out = (GLint)(GL_TEXTURE0 + gl_kept.kept_active);
         return;
      case GL_TEXTURE_BINDING_2D:
      {
         unsigned bit;
         if (!(gl_kept.kept_known & GL_KEPT_ACTIVE))
            gl_kept_active_texture(GL_TEXTURE0);
         bit = gl_kept_unit_bit();
         if (!bit)
            break;   /* (a unit past those that are kept) */
         if (!(gl_kept.kept_known & bit))
            gl_kept_bind_texture(GL_TEXTURE_2D, 0);
         *out = (GLint)gl_kept.kept_texture[gl_kept.kept_active];
         return;
      }
      case GL_VIEWPORT:
         /* (every pass sets its own: any will do) */
         if (!(gl_kept.kept_known & GL_KEPT_VIEWPORT))
            gl_kept_viewport(0, 0, 1, 1);
         memcpy(out, gl_kept.kept_viewport, sizeof(gl_kept.kept_viewport));
         return;
   }
   glGetIntegerv(name, out);
}

#undef glEnable
#undef glDisable
#undef glIsEnabled
#undef glUseProgram
#undef glBindVertexArray
#undef glBindBuffer
#undef glActiveTexture
#undef glBindTexture
#undef glViewport
#undef glBindFramebuffer
#undef glDeleteVertexArrays
#undef glDeleteBuffers
#undef glDeleteFramebuffers
#undef glDeleteTextures
#undef glGetIntegerv
#define glEnable             gl_kept_enable
#define glDisable            gl_kept_disable
#define glIsEnabled          gl_kept_is_enabled
#define glUseProgram         gl_kept_use_program
#define glBindVertexArray    gl_kept_bind_vertex_array
#define glBindBuffer         gl_kept_bind_buffer
#define glActiveTexture      gl_kept_active_texture
#define glBindTexture        gl_kept_bind_texture
#define glViewport           gl_kept_viewport
#define glBindFramebuffer    gl_kept_bind_framebuffer
#define glDeleteVertexArrays gl_kept_delete_vertex_arrays
#define glDeleteBuffers      gl_kept_delete_buffers
#define glDeleteFramebuffers gl_kept_delete_framebuffers
#define glDeleteTextures     gl_kept_delete_textures
#define glGetIntegerv        gl_kept_get_integerv

#endif
