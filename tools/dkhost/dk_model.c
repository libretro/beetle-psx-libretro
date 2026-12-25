/* dk_model: deko3d's calls on OpenGL 4.5, so that the deko3d renderer can
 * be run where there is no Switch.
 *
 * Built as a shared library the core is linked to in the place of
 * libdeko3d (tools/dkhost/run.sh). It is a model of the API, not of the
 * hardware: it says whether the device layer records the right commands,
 * not whether a Tegra X1 draws what they say.
 *
 * - Shaders. A DKSH file cannot be run here. The rebuild script keeps the
 *   GLSL each was compiled from (DEKO3D_WORK); DKMODEL_SHADERS names that
 *   directory, a shader is found there by its DKSH bytes, and OpenGL gets
 *   the GLSL uam got. uam's code generation is not tested.
 * - Conventions. Upper left origin and depth from 0 to 1, as RetroArch
 *   makes its device: a target's row 0 is clip space's y = 1, or -1 where
 *   the viewport swizzle turns y over.
 * - Time. The GPU does nothing until somebody waits for it: a submission's
 *   commands run when its fence is waited for, and read vertices,
 *   constants, descriptors and texels from memory then. Memory written
 *   again too early is a wrong picture. DKMODEL_EARLY=1 has them run at
 *   dkQueueFlush instead: memory written too late is one then.
 * - Caches. What the GPU writes to CPU-cached memory is not seen by the
 *   CPU before dkMemBlockFlushCpuCache.
 * - Rules. What deko3d's debug library checks of alignments, flags and
 *   ranges is checked here (the real one is run by nullgpu.sh), and what
 *   it cannot: an image read or written with no barrier behind what wrote
 *   it, a descriptor, an image or command memory changed while a
 *   submission that uses it is not done, a fence passed on before it was
 *   flushed, or signalled with no full barrier behind a copy, more
 *   barriers in a list than its control memory has room for. A breach is printed and counted; dk_model_errors() has the
 *   count.
 * - Known faults of deko3d 0.5.0 are kept: dkCmdBufBindBlendStates gives
 *   the alpha the colour's destination factor. (drako3d, which this is
 *   built as with RHI_DRAKO3D, has it right.)
 *
 * C99, Linux, test tool only. */

#define _GNU_SOURCE
#define GL_GLEXT_PROTOTYPES
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <dirent.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <deko3d.h>
#include "dk_model.h"

static unsigned dk_errors;
unsigned dk_model_errors(void) { return dk_errors; }

static void breach(const char *fmt, ...)
{
   va_list ap;
   if (dk_errors++ > 40)
      return;
   fputs("[dkmodel] breach: ", stderr);
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
   fputc('\n', stderr);
}
#define RULE(c, ...) do { if (!(c)) breach(__VA_ARGS__); } while (0)

/* ---- formats ---- */
typedef struct
{
   DkImageFormat dk;
   GLenum internal, format, type;
   unsigned bytes, block;      /* of a texel or block; block size */
   int kind;                   /* 0 float/unorm, 1 uint, 2 sint, 3 depth */
   int render, store, engine2d;
} m_format;
static const m_format formats[] = {
   { DkImageFormat_R8_Unorm,      GL_R8, GL_RED, GL_UNSIGNED_BYTE, 1, 1, 0, 1, 1, 1 },
   { DkImageFormat_RG8_Unorm,     GL_RG8, GL_RG, GL_UNSIGNED_BYTE, 2, 1, 0, 1, 1, 1 },
   { DkImageFormat_RGBA8_Unorm,   GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, 1, 0, 1, 1, 1 },
   { DkImageFormat_RGBA8_Unorm_sRGB, GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, 1, 0, 1, 0, 1 },
   { DkImageFormat_RGBA8_Uint,    GL_RGBA8UI, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, 4, 1, 1, 1, 1, 1 },
   { DkImageFormat_R16_Uint,      GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 2, 1, 1, 1, 1, 1 },
   { DkImageFormat_R16_Unorm,     GL_R16, GL_RED, GL_UNSIGNED_SHORT, 2, 1, 0, 1, 1, 1 },
   { DkImageFormat_R16_Float,     GL_R16F, GL_RED, GL_HALF_FLOAT, 2, 1, 0, 1, 1, 1 },
   { DkImageFormat_RG16_Float,    GL_RG16F, GL_RG, GL_HALF_FLOAT, 4, 1, 0, 1, 1, 1 },
   { DkImageFormat_RGBA16_Float,  GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, 8, 1, 0, 1, 1, 1 },
   { DkImageFormat_RGBA16_Unorm,  GL_RGBA16, GL_RGBA, GL_UNSIGNED_SHORT, 8, 1, 0, 1, 1, 1 },
   { DkImageFormat_RGBA16_Uint,   GL_RGBA16UI, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT, 8, 1, 1, 1, 1, 1 },
   { DkImageFormat_RGBA16_Sint,   GL_RGBA16I, GL_RGBA_INTEGER, GL_SHORT, 8, 1, 2, 1, 1, 1 },
   { DkImageFormat_R32_Uint,      GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, 4, 1, 1, 1, 1, 1 },
   { DkImageFormat_R32_Sint,      GL_R32I, GL_RED_INTEGER, GL_INT, 4, 1, 2, 1, 1, 1 },
   { DkImageFormat_R32_Float,     GL_R32F, GL_RED, GL_FLOAT, 4, 1, 0, 1, 1, 1 },
   { DkImageFormat_RG32_Float,    GL_RG32F, GL_RG, GL_FLOAT, 8, 1, 0, 1, 1, 1 },
   { DkImageFormat_RG32_Uint,     GL_RG32UI, GL_RG_INTEGER, GL_UNSIGNED_INT, 8, 1, 1, 1, 1, 1 },
   { DkImageFormat_RGBA32_Float,  GL_RGBA32F, GL_RGBA, GL_FLOAT, 16, 1, 0, 1, 1, 1 },
   { DkImageFormat_RGBA32_Uint,   GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT, 16, 1, 1, 1, 1, 1 },
   { DkImageFormat_RGBA32_Sint,   GL_RGBA32I, GL_RGBA_INTEGER, GL_INT, 16, 1, 2, 1, 1, 1 },
   { DkImageFormat_RGB10A2_Unorm, GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, 4, 1, 0, 1, 1, 1 },
   { DkImageFormat_RG11B10_Float, GL_R11F_G11F_B10F, GL_RGB, GL_UNSIGNED_INT_10F_11F_11F_REV, 4, 1, 0, 1, 1, 1 },
   { DkImageFormat_BGRA8_Unorm,   GL_RGBA8, GL_BGRA, GL_UNSIGNED_BYTE, 4, 1, 0, 1, 0, 1 },
   { DkImageFormat_ZF32,          GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, 4, 1, 3, 1, 0, 0 },
   { DkImageFormat_Z16,           GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, 2, 1, 3, 1, 0, 0 },
   { DkImageFormat_RGBA_BC1,      GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 0, 0, 8, 4, 0, 0, 0, 0 },
   { DkImageFormat_RGBA_BC2,      GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 0, 0, 16, 4, 0, 0, 0, 0 },
   { DkImageFormat_RGBA_BC3,      GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 0, 0, 16, 4, 0, 0, 0, 0 },
   { DkImageFormat_RGBA_BC7_Unorm, GL_COMPRESSED_RGBA_BPTC_UNORM, 0, 0, 16, 4, 0, 0, 0, 0 },
};
static const m_format *format_of(DkImageFormat f)
{
   unsigned i;
   for (i = 0; i < sizeof(formats) / sizeof(formats[0]); i++)
      if (formats[i].dk == f)
         return &formats[i];
   fprintf(stderr, "[dkmodel] format %d is not in the model\n", (int)f);
   exit(3);
}

/* ---- the device ---- */
struct tag_DkDevice { DkDeviceMaker maker; EGLDisplay dpy; EGLContext ctx; };
static struct tag_DkDevice *the_device;

/* Memory blocks: ordinary memory, at an address of its own on the GPU */
struct tag_DkMemBlock
{
   uint8_t *cpu;
   int owned;
   uint32_t size, flags;
   DkGpuAddr gpu;
   struct tag_DkMemBlock *next;
};
static struct tag_DkMemBlock *blocks;
static DkGpuAddr next_gpu = 0x4000000000ull;

/* What the GPU wrote to CPU-cached memory and the CPU does not see yet */
typedef struct m_unseen
{
   struct tag_DkMemBlock *block;
   uint32_t offset, size;
   uint8_t *data;
   struct m_unseen *next;
} m_unseen;
static m_unseen *unseen, **unseen_end = &unseen;

static struct tag_DkMemBlock *block_at(DkGpuAddr a, uint64_t size, const char *what)
{
   struct tag_DkMemBlock *b;
   for (b = blocks; b; b = b->next)
      if (a >= b->gpu && a + size <= b->gpu + b->size)
         return b;
   breach("%s: %llu bytes at %llx are in no memory block", what,
         (unsigned long long)size, (unsigned long long)a);
   return NULL;
}
static uint8_t *memory_at(DkGpuAddr a, uint64_t size, const char *what)
{
   struct tag_DkMemBlock *b = block_at(a, size, what);
   return b ? b->cpu + (a - b->gpu) : NULL;
}

/* An image's texels: a texture, at an address */
typedef struct m_texels
{
   GLuint tex;
   DkGpuAddr addr;
   uint64_t size;
   DkImageType type;
   DkImageFormat format;
   unsigned w, h, d, levels, samples, sx, sy;
   /* (in the order the GPU runs) */
   uint64_t written, read;
   int written_by, read_by_copy;      /* 1 target, 2 storage, 3 copy */
   uint64_t used_by;                  /* last submission */
   int alive;
   struct m_texels *next;
} m_texels;
static m_texels *all_texels;

#define M_LAYOUT 0x4c59
#define M_IMAGE  0x494d
typedef struct
{
   uint32_t magic, type, flags, format, ms, dims[3], levels, stride;
   uint32_t align, pad;
   uint64_t size, addr;
   m_texels *texels;
   int alias;                          /* a texel for every sample of them */
} m_image;
typedef char m_image_fits[sizeof(m_image) <= sizeof(DkImage) ? 1 : -1];
#define IMG(p) ((m_image *)(void *)(p))
#define CIMG(p) ((const m_image *)(const void *)(p))

/* What a descriptor says, kept outside of it: it has 32 bytes */
typedef struct
{
   m_image image;
   DkImageView view;
   int storage;
   GLuint gl_view;
   int used;
} m_view;
static m_view *views;
static unsigned num_views, cap_views;
typedef struct { uint32_t magic, index; uint32_t pad[6]; } m_descriptor;
#define M_DESC 0x44455343u
#define M_SAMP 0x53414d50u
static struct { GLuint gl; } samplers[256];
static unsigned num_samplers;
/* the submission that last used each descriptor, by its address */
static struct { DkGpuAddr set; uint32_t count; uint64_t *used; } desc_use;

/* ---- shaders ---- */
typedef struct { uint64_t hash; char path[512]; } m_source;
static m_source sources[256];
static unsigned num_sources;
typedef struct { uint32_t magic, stage; uint64_t hash; int source; } m_shader;
#define SHD(p) ((m_shader *)(void *)(p))

static uint64_t fnv(const uint8_t *d, size_t n)
{
   uint64_t h = 0xcbf29ce484222325ull;
   size_t i;
   for (i = 0; i < n; i++)
      h = (h ^ d[i]) * 0x100000001b3ull;
   return h;
}
static uint8_t *slurp(const char *path, size_t *n)
{
   FILE *f = fopen(path, "rb");
   uint8_t *d;
   long l;
   if (!f)
      return NULL;
   fseek(f, 0, SEEK_END);
   l = ftell(f);
   rewind(f);
   d = malloc((size_t)l + 1);
   if (fread(d, 1, (size_t)l, f) != (size_t)l)
      l = 0;
   d[l] = 0;
   fclose(f);
   *n = (size_t)l;
   return d;
}
static void find_sources(void)
{
   const char *dir = getenv("DKMODEL_SHADERS");
   DIR *d = dir ? opendir(dir) : NULL;
   struct dirent *e;
   if (!d)
   {
      fprintf(stderr, "[dkmodel] DKMODEL_SHADERS names no directory\n");
      exit(3);
   }
   while ((e = readdir(d)) != NULL)
   {
      size_t l = strlen(e->d_name), n;
      uint8_t *data;
      m_source *s = &sources[num_sources];
      if (l < 6 || strcmp(e->d_name + l - 5, ".dksh") || num_sources == 256)
         continue;
      snprintf(s->path, sizeof(s->path), "%s/%s", dir, e->d_name);
      if (!(data = slurp(s->path, &n)))
         continue;
      s->hash = fnv(data, n);
      strcpy(s->path + strlen(s->path) - 5, ".glsl");
      free(data);
      num_sources++;
   }
   closedir(d);
}

/* A vertex shader's bindings go where the fragment shader's are not:
 * OpenGL numbers them for all stages together. */
#define VS_UBO 16
#define VS_TEX 16
#define VS_SSBO 8
static GLuint compile(int source, GLenum stage)
{
   size_t n, at = 0;
   char *text = (char *)slurp(sources[source].path, &n), *out, *p, *line;
   GLuint sh;
   GLint ok;
   const char *src;
   if (!text)
      exit(3);
   out = malloc(n * 2 + 256);
   for (line = strtok_r(text, "\n", &p); line; line = strtok_r(NULL, "\n", &p))
   {
      char *b = strstr(line, "binding = ");
      /* (llvmpipe has 4.5, and nothing in these needs the later) */
      if (!strncmp(line, "#version 460", 12))
         at += (size_t)sprintf(out + at, "#version 450\n");
      else if (b && stage == GL_VERTEX_SHADER)
      {
         char *rest;
         long slot = strtol(b + 10, &rest, 10);
         slot += strstr(line, "sampler") ? VS_TEX : strstr(line, " buffer ") ? VS_SSBO : VS_UBO;
         at += (size_t)sprintf(out + at, "%.*sbinding = %ld%s", (int)(b - line), line, slot, rest);
         /* (a block of one name in both would be one block) */
         if (strstr(line, "std140) uniform "))
            at += (size_t)sprintf(out + at, "_of_the_vertex_shader");
         out[at++] = '\n';
      }
      else
         at += (size_t)sprintf(out + at, "%s\n", line);
   }
   src = out;
   sh = glCreateShader(stage);
   glShaderSource(sh, 1, &src, NULL);
   glCompileShader(sh);
   glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
   if (!ok)
   {
      char log[2048];
      glGetShaderInfoLog(sh, sizeof(log), NULL, log);
      fprintf(stderr, "[dkmodel] %s: %s\n", sources[source].path, log);
      exit(3);
   }
   free(out);
   free(text);
   return sh;
}
static struct { int a, b; GLuint prog; } programs[256];
static unsigned num_programs;
static GLuint program_of(int a, int b)
{
   unsigned i;
   GLint ok;
   for (i = 0; i < num_programs; i++)
      if (programs[i].a == a && programs[i].b == b)
         return programs[i].prog;
   programs[i].a = a;
   programs[i].b = b;
   programs[i].prog = glCreateProgram();
   if (b < 0)
      glAttachShader(programs[i].prog, compile(a, GL_COMPUTE_SHADER));
   else
   {
      glAttachShader(programs[i].prog, compile(a, GL_VERTEX_SHADER));
      glAttachShader(programs[i].prog, compile(b, GL_FRAGMENT_SHADER));
   }
   glLinkProgram(programs[i].prog);
   glGetProgramiv(programs[i].prog, GL_LINK_STATUS, &ok);
   if (!ok)
   {
      char log[2048];
      glGetProgramInfoLog(programs[i].prog, sizeof(log), NULL, log);
      fprintf(stderr, "[dkmodel] link %s + %s: %s\n", sources[a].path, b < 0 ? "" : sources[b].path, log);
      exit(3);
   }
   return programs[num_programs++].prog;
}

/* ---- commands ---- */
typedef enum
{
   OP_BARRIER, OP_SHADERS, OP_UBO, OP_SSBO, OP_TEX, OP_IMG, OP_IMGSET, OP_SAMPSET, OP_TARGETS,
   OP_RASTER, OP_MS, OP_COLOR, OP_WRITE, OP_BLEND, OP_DEPTH, OP_ATTRIBS, OP_STRIDES, OP_VTX, OP_IDX,
   OP_VIEWPORT, OP_SCISSOR, OP_BLENDCONST, OP_CLEARCOLOR, OP_CLEARDEPTH, OP_DISCARDDEPTH, OP_DRAW,
   OP_DRAWIDX, OP_DISPATCH, OP_COPYBUF, OP_COPYIMG, OP_BLIT, OP_BUF2IMG, OP_IMG2BUF, OP_RAW, OP_SWIZZLE
} m_opcode;
typedef struct
{
   m_opcode op;
   uint32_t a, b, c, d, e;
   DkGpuAddr addr, addr2;
   union
   {
      m_shader shaders[2];
      DkBufExtents buf;
      struct { m_image image[2]; DkImageView view[2]; } targets;
      struct { m_image src, dst; DkImageView sv, dv; DkImageRect sr, dr; DkCopyBuf buf; } copy;
      DkRasterizerState raster;
      DkMultisampleState ms;
      DkColorState color;
      DkColorWriteState write;
      DkBlendState blend[8];
      DkDepthStencilState depth;
      DkVtxAttribState attribs[32];
      DkVtxBufferState strides[16];
      DkViewport viewport;
      DkScissor scissor;
      float f[4];
      uint32_t u[4];
   } u;
} m_op;

typedef struct m_list
{
   m_op *ops;
   size_t n, cap;
   struct m_list *next;
   uint64_t submission;           /* 0: not submitted */
   int copied;                    /* since the last full barrier */
} m_list;

struct tag_DkCmdBuf
{
   DkCmdBufMaker maker;
   uint32_t words_left;
   m_list *cur;
   m_list *finished;              /* since the last clear */
   unsigned entries;              /* of control memory, since then */
};

static uint64_t submitted, flushed, completed;
static unsigned most_entries;
static int copied;                 /* by the list submitted last, and not waited for */

/* Every command takes command memory; more is asked for as deko3d does. */
static m_op *record(DkCmdBuf cb, m_opcode op, unsigned words)
{
   m_list *l;
   m_op *o;
   if (cb->words_left < words + 16)
   {
      if (!cb->maker.cbAddMem)
      {
         breach("out of command memory");
         exit(3);
      }
      cb->maker.cbAddMem(cb->maker.userData, cb, (words + 16) * 4);
      if (cb->words_left < words + 16)
      {
         breach("cbAddMem did not add enough command memory");
         exit(3);
      }
   }
   cb->words_left -= words;
   if (!cb->cur)
      cb->cur = calloc(1, sizeof(*cb->cur));
   l = cb->cur;
   if (l->n == l->cap)
   {
      l->cap = l->cap ? l->cap * 2 : 256;
      l->ops = realloc(l->ops, l->cap * sizeof(*l->ops));
   }
   o = &l->ops[l->n++];
   memset(o, 0, sizeof(*o));
   o->op = op;
   if (op >= OP_COPYBUF && op <= OP_IMG2BUF)
      l->copied = 1;
   return o;
}

DkCmdBuf dkCmdBufCreate(DkCmdBufMaker const *maker)
{
   DkCmdBuf cb = calloc(1, sizeof(*cb));
   cb->maker = *maker;
   return cb;
}
static void list_free(m_list *l)
{
   while (l)
   {
      m_list *n = l->next;
      if (l->submission > completed)
         breach("a command buffer is cleared while submission %llu, not done, runs it",
               (unsigned long long)l->submission);
      free(l->ops);
      free(l);
      l = n;
   }
}
void dkCmdBufClear(DkCmdBuf cb)
{
   list_free(cb->finished);
   list_free(cb->cur);
   cb->finished = cb->cur = NULL;
   cb->entries  = 0;
}
void dkCmdBufDestroy(DkCmdBuf cb) { dkCmdBufClear(cb); free(cb); }
void dkCmdBufAddMemory(DkCmdBuf cb, DkMemBlock mem, uint32_t offset, uint32_t size)
{
   RULE(!(offset & (DK_CMDMEM_ALIGNMENT - 1)) && !(size & (DK_CMDMEM_ALIGNMENT - 1)), "command memory misaligned");
   RULE(offset + size <= mem->size, "command memory out of its block");
   RULE((mem->flags & DkMemBlockFlags_CpuAccessMask) == DkMemBlockFlags_CpuUncached &&
         (mem->flags & DkMemBlockFlags_GpuAccessMask), "command memory has to be CPU uncached and GPU visible");
   cb->words_left = size / 4;
   cb->entries++;
   /* (so that whoever else has it is seen) */
   memset(mem->cpu + offset, 0xcd, size);
}
DkCmdList dkCmdBufFinishList(DkCmdBuf cb)
{
   m_list *l = cb->cur;
   if (!l)
      return 0;
   /* (16 bytes each, in chunks of 1 KB with room for 62, of which deko3d
    * keeps the last when the buffer is cleared) */
   cb->entries += 3;
   RULE(cb->entries <= 62, "%u control entries since the last clear: deko3d loses what is past 1 KB", cb->entries);
   if (cb->entries > most_entries)
      most_entries = cb->entries;
   cb->cur = NULL;
   l->next = cb->finished;
   cb->finished = l;
   return (DkCmdList)l;
}

void dkCmdBufBarrier(DkCmdBuf cb, DkBarrier mode, uint32_t inv)
{
   m_op *o = record(cb, OP_BARRIER, 12);
   o->a = mode;
   o->b = inv;
   if (mode != DkBarrier_Full)
      return;
   cb->cur->copied   = 0;
   cb->entries      += 2;
}
void dkCmdBufBindShaders(DkCmdBuf cb, uint32_t mask, DkShader const *const sh[], uint32_t n)
{
   m_op *o = record(cb, OP_SHADERS, 32);
   uint32_t i;
   o->a = mask;
   o->b = n;
   RULE(n <= 2, "more shaders than the model takes");
   RULE(!(mask & DkStageFlag_Compute) || mask == DkStageFlag_Compute, "compute has to be bound alone");
   for (i = 0; i < n && i < 2; i++)
   {
      o->u.shaders[i] = *SHD((void *)sh[i]);
      RULE(o->u.shaders[i].magic == M_DESC, "a shader that was not initialized is bound");
   }
}
static void bind_buffers(DkCmdBuf cb, m_opcode op, DkStage stage, uint32_t first, DkBufExtents const b[], uint32_t n)
{
   uint32_t i;
   for (i = 0; i < n; i++)
   {
      m_op *o = record(cb, op, 5);
      o->a = stage;
      o->b = first + i;
      o->u.buf = b[i];
   }
}
void dkCmdBufBindUniformBuffers(DkCmdBuf cb, DkStage stage, uint32_t first, DkBufExtents const b[], uint32_t n)
{
   uint32_t i;
   RULE(first + n <= DK_NUM_UNIFORM_BUFS, "uniform buffer slot %u", first + n);
   for (i = 0; i < n; i++)
      RULE(!(b[i].addr & (DK_UNIFORM_BUF_ALIGNMENT - 1)) && b[i].size <= DK_UNIFORM_BUF_MAX_SIZE,
            "uniform buffer at %llx, %u bytes", (unsigned long long)b[i].addr, b[i].size);
   bind_buffers(cb, OP_UBO, stage, first, b, n);
}
void dkCmdBufBindStorageBuffers(DkCmdBuf cb, DkStage stage, uint32_t first, DkBufExtents const b[], uint32_t n)
{
   RULE(first + n <= DK_NUM_STORAGE_BUFS, "storage buffer slot %u", first + n);
   bind_buffers(cb, OP_SSBO, stage, first, b, n);
}
void dkCmdBufBindTextures(DkCmdBuf cb, DkStage stage, uint32_t first, DkResHandle const h[], uint32_t n)
{
   uint32_t i;
   RULE(first + n <= DK_NUM_TEXTURE_BINDINGS, "texture slot %u", first + n);
   for (i = 0; i < n; i++)
   { m_op *o = record(cb, OP_TEX, 4); o->a = stage; o->b = first + i; o->c = h[i]; }
}
void dkCmdBufBindImages(DkCmdBuf cb, DkStage stage, uint32_t first, DkResHandle const h[], uint32_t n)
{
   uint32_t i;
   RULE(first + n <= DK_NUM_IMAGE_BINDINGS, "image slot %u", first + n);
   for (i = 0; i < n; i++)
   { m_op *o = record(cb, OP_IMG, 4); o->a = stage; o->b = first + i; o->c = h[i]; }
}
void dkCmdBufBindImageDescriptorSet(DkCmdBuf cb, DkGpuAddr a, uint32_t n)
{
   m_op *o = record(cb, OP_IMGSET, 8);
   RULE(!(a & (DK_IMAGE_DESCRIPTOR_ALIGNMENT - 1)) && n, "image descriptor set");
   o->addr = a; o->a = n;
}
void dkCmdBufBindSamplerDescriptorSet(DkCmdBuf cb, DkGpuAddr a, uint32_t n)
{
   m_op *o = record(cb, OP_SAMPSET, 8);
   RULE(!(a & (DK_SAMPLER_DESCRIPTOR_ALIGNMENT - 1)) && n, "sampler descriptor set");
   o->addr = a; o->a = n;
}
static void view_rules(const DkImageView *v, uint32_t flag, const char *what)
{
   const m_image *i = CIMG(v->pImage);
   RULE(i->magic == M_IMAGE, "%s: not an image", what);
   RULE((i->flags & flag) == flag, "%s: the image has not the usage flag for it", what);
   RULE(v->mipLevelOffset < i->levels, "%s: level %u of %u", what, v->mipLevelOffset, i->levels);
}
void dkCmdBufBindRenderTargets(DkCmdBuf cb, DkImageView const *const c[], uint32_t n, DkImageView const *d)
{
   m_op *o = record(cb, OP_TARGETS, 100);
   RULE(n <= 1, "more targets than the model takes");
   o->a = n;
   o->b = d != NULL;
   if (n)
   {
      view_rules(c[0], DkImageFlags_UsageRender, "colour target");
      RULE(format_of(CIMG(c[0]->pImage)->format)->kind != 3, "a depth image as a colour target");
      o->u.targets.view[0]  = *c[0];
      o->u.targets.image[0] = *CIMG(c[0]->pImage);
   }
   if (d)
   {
      view_rules(d, DkImageFlags_UsageRender, "depth target");
      RULE(format_of(CIMG(d->pImage)->format)->kind == 3, "a colour image as a depth target");
      o->u.targets.view[1]  = *d;
      o->u.targets.image[1] = *CIMG(d->pImage);
   }
}
void dkCmdBufBindRasterizerState(DkCmdBuf cb, DkRasterizerState const *s) { record(cb, OP_RASTER, 15)->u.raster = *s; }
void dkCmdBufBindMultisampleState(DkCmdBuf cb, DkMultisampleState const *s) { record(cb, OP_MS, 12)->u.ms = *s; }
void dkCmdBufBindColorState(DkCmdBuf cb, DkColorState const *s) { record(cb, OP_COLOR, 5)->u.color = *s; }
void dkCmdBufBindColorWriteState(DkCmdBuf cb, DkColorWriteState const *s) { record(cb, OP_WRITE, 2)->u.write = *s; }
void dkCmdBufBindBlendStates(DkCmdBuf cb, uint32_t first, DkBlendState const s[], uint32_t n)
{
   m_op *o = record(cb, OP_BLEND, 7 * n);
   RULE(!first && n && n <= 8, "blend states %u, %u", first, n);
   memcpy(o->u.blend, s, n * sizeof(*s));
}
void dkCmdBufBindDepthStencilState(DkCmdBuf cb, DkDepthStencilState const *s) { record(cb, OP_DEPTH, 3)->u.depth = *s; }
void dkCmdBufBindVtxAttribState(DkCmdBuf cb, DkVtxAttribState const s[], uint32_t n)
{
   m_op *o = record(cb, OP_ATTRIBS, 33);
   RULE(n <= DK_MAX_VERTEX_ATTRIBS, "%u attributes", n);
   o->a = n;
   memcpy(o->u.attribs, s, n * sizeof(*s));
}
void dkCmdBufBindVtxBufferState(DkCmdBuf cb, DkVtxBufferState const s[], uint32_t n)
{
   m_op *o = record(cb, OP_STRIDES, 64);
   RULE(n <= DK_MAX_VERTEX_BUFFERS, "%u vertex buffers", n);
   o->a = n;
   memcpy(o->u.strides, s, n * sizeof(*s));
}
void dkCmdBufBindVtxBuffers(DkCmdBuf cb, uint32_t first, DkBufExtents const b[], uint32_t n)
{
   RULE(first + n <= DK_MAX_VERTEX_BUFFERS, "vertex buffer %u", first + n);
   bind_buffers(cb, OP_VTX, 0, first, b, n);
}
void dkCmdBufBindIdxBuffer(DkCmdBuf cb, DkIdxFormat f, DkGpuAddr a)
{ m_op *o = record(cb, OP_IDX, 5); o->a = f; o->addr = a; }
void dkCmdBufSetViewports(DkCmdBuf cb, uint32_t first, DkViewport const v[], uint32_t n)
{ RULE(!first && n == 1, "viewports"); record(cb, OP_VIEWPORT, 12)->u.viewport = v[0]; }
void dkCmdBufSetViewportSwizzles(DkCmdBuf cb, uint32_t first, DkViewportSwizzle const v[], uint32_t n)
{
   RULE(!first && n == 1 && v[0].x == DkSwizzle_PositiveX && v[0].z == DkSwizzle_PositiveZ &&
         v[0].w == DkSwizzle_PositiveW, "viewport swizzles");
   record(cb, OP_SWIZZLE, 2)->a = v[0].y == DkSwizzle_NegativeY;
}
void dkCmdBufSetScissors(DkCmdBuf cb, uint32_t first, DkScissor const v[], uint32_t n)
{
   RULE(!first && n == 1, "scissors");
   RULE(v[0].x + v[0].width <= 0xffff && v[0].y + v[0].height <= 0xffff, "a scissor past 16 bits");
   record(cb, OP_SCISSOR, 3)->u.scissor = v[0];
}
void dkCmdBufSetBlendConst(DkCmdBuf cb, float r, float g, float b, float a)
{ m_op *o = record(cb, OP_BLENDCONST, 5); o->u.f[0] = r; o->u.f[1] = g; o->u.f[2] = b; o->u.f[3] = a; }
void dkCmdBufClearColor(DkCmdBuf cb, uint32_t t, uint32_t mask, const void *data)
{ m_op *o = record(cb, OP_CLEARCOLOR, 12); o->a = t; o->b = mask; memcpy(o->u.u, data, 16); }
void dkCmdBufClearDepthStencil(DkCmdBuf cb, bool depth, float value, uint8_t mask, uint8_t st)
{ m_op *o = record(cb, OP_CLEARDEPTH, 13); (void)st; o->a = depth; o->b = mask; o->u.f[0] = value; }
void dkCmdBufDiscardDepthStencil(DkCmdBuf cb) { record(cb, OP_DISCARDDEPTH, 1); }
void dkCmdBufDraw(DkCmdBuf cb, DkPrimitive p, uint32_t n, uint32_t inst, uint32_t first, uint32_t finst)
{ m_op *o = record(cb, OP_DRAW, 7); o->a = p; o->b = n; o->c = inst; o->d = first; o->e = finst; }
void dkCmdBufDrawIndexed(DkCmdBuf cb, DkPrimitive p, uint32_t n, uint32_t inst, uint32_t first, int32_t off, uint32_t finst)
{ m_op *o = record(cb, OP_DRAWIDX, 8); RULE(!off && !finst, "base vertex"); o->a = p; o->b = n; o->c = inst; o->d = first; }
void dkCmdBufDispatchCompute(DkCmdBuf cb, uint32_t x, uint32_t y, uint32_t z)
{ m_op *o = record(cb, OP_DISPATCH, 8); o->a = x; o->b = y; o->c = z; }
void dkCmdBufCopyBuffer(DkCmdBuf cb, DkGpuAddr s, DkGpuAddr d, uint32_t n)
{ m_op *o = record(cb, OP_COPYBUF, 12); o->addr = s; o->addr2 = d; o->a = n; }
/* What the GPU's own command stream is given directly: only the blend
 * registers are known here. */
void dkCmdBufReplayCmds(DkCmdBuf cb, const uint32_t *w, uint32_t n)
{
   m_op *o = record(cb, OP_RAW, n);
   const unsigned method = w[0] & 0x1fff;
   RULE(n == 2 && w[0] >> 29 == 1 && ((w[0] >> 16) & 0x1fff) == 1 && ((w[0] >> 13) & 7) == 0 &&
         method >= 0x780 && method < 0x7c0 && (method & 7) == 6, "raw commands the model does not know (%x)", w[0]);
   o->a = (method - 0x780) / 8;
   o->b = w[1];
}

static void rect_rules(const DkImageView *v, const DkImageRect *r, const char *what)
{
   const m_image *i = CIMG(v->pImage);
   unsigned w = i->dims[0] >> v->mipLevelOffset, h = i->dims[1] >> v->mipLevelOffset;
   RULE(r->width && r->height && r->depth, "%s: an empty rectangle", what);
   /* (part of a volume is legal; the renderer has no use for it) */
   RULE(i->type != DkImageType_3D || r->depth == i->dims[2], "%s: %u of a volume's %u slices", what, r->depth, i->dims[2]);
   RULE(r->x + r->width <= (w ? w : 1) && r->y + r->height <= (h ? h : 1),
         "%s: %u,%u %ux%u of a level of %ux%u", what, r->x, r->y, r->width, r->height, w, h);
}
static m_op *copy_op(DkCmdBuf cb, m_opcode op, DkImageView const *sv, DkImageRect const *sr,
      DkImageView const *dv, DkImageRect const *dr, uint32_t flag, const char *what)
{
   m_op *o = record(cb, op, 60);
   if (sv)
   {
      view_rules(sv, flag, what);
      rect_rules(sv, sr, what);
      o->u.copy.sv = *sv; o->u.copy.src = *CIMG(sv->pImage); o->u.copy.sr = *sr;
   }
   if (dv)
   {
      view_rules(dv, flag, what);
      rect_rules(dv, dr, what);
      o->u.copy.dv = *dv; o->u.copy.dst = *CIMG(dv->pImage); o->u.copy.dr = *dr;
   }
   return o;
}
void dkCmdBufCopyImage(DkCmdBuf cb, DkImageView const *sv, DkImageRect const *sr, DkImageView const *dv, DkImageRect const *dr, uint32_t f)
{
   RULE(!f, "copy flags");
   RULE(sr->width == dr->width && sr->height == dr->height && sr->depth == dr->depth, "copy: sizes differ");
   RULE(CIMG(sv->pImage)->ms == 0 && CIMG(dv->pImage)->ms == 0,
         "dkCmdBufCopyImage takes no account of samples: it would copy a part");
   copy_op(cb, OP_COPYIMG, sv, sr, dv, dr, 0, "copy");
}
void dkCmdBufBlitImage(DkCmdBuf cb, DkImageView const *sv, DkImageRect const *sr, DkImageView const *dv, DkImageRect const *dr, uint32_t f, uint32_t k)
{ (void)k; copy_op(cb, OP_BLIT, sv, sr, dv, dr, DkImageFlags_Usage2DEngine, "blit")->a = f; }
void dkCmdBufCopyBufferToImage(DkCmdBuf cb, DkCopyBuf const *s, DkImageView const *dv, DkImageRect const *dr, uint32_t f)
{ RULE(!f, "copy flags"); copy_op(cb, OP_BUF2IMG, NULL, NULL, dv, dr, 0, "upload")->u.copy.buf = *s; }
void dkCmdBufCopyImageToBuffer(DkCmdBuf cb, DkImageView const *sv, DkImageRect const *sr, DkCopyBuf const *d, uint32_t f)
{ RULE(!f, "copy flags"); copy_op(cb, OP_IMG2BUF, sv, sr, NULL, NULL, 0, "readback")->u.copy.buf = *d; }

/* ---- the queue: running what was recorded ---- */
struct tag_DkQueue { DkQueueMaker maker; };
static struct tag_DkQueue *the_queue;
typedef struct m_pending { m_list *list; uint64_t number; struct m_pending *next; } m_pending;
static m_pending *pending, **pending_end = &pending;

static struct
{
   m_shader vs, fs, cs;
   DkBufExtents ubo[6][16], ssbo[6][16], vtx[16];
   DkResHandle tex[6][32], img[6][8];
   uint8_t tex_set[6][32], img_set[6][8];
   DkGpuAddr imgset, sampset, idx;
   uint32_t imgset_n, sampset_n, idxfmt;
   int have_color, have_depth, targets_dirty;
   m_image color, depth;
   DkImageView color_view, depth_view;
   DkRasterizerState raster;
   DkMultisampleState ms;
   DkColorState cstate;
   DkBlendState blend;
   uint32_t dst_alpha_raw;
   DkDepthStencilState ds;
   DkVtxAttribState attribs[32];
   DkVtxBufferState strides[16];
   DkViewport viewport;
   DkScissor scissor;
   float blendc[4];
} q;
/* In the order the GPU runs: work, and up to where barriers have ordered it */
static uint64_t now, done_drawing, done_shading, done_all;
static GLuint fbo, rfbo, dfbo, vao;

/* Buffers of this submission by address: the CPU cannot write while the
 * model runs it, so each is taken from memory once */
static struct { DkGpuAddr a; uint32_t n; GLuint gl; } seen[4096];
static unsigned num_seen;
static GLuint spare_buffers[4096];
static unsigned num_spare;
static GLuint buffer_at(DkGpuAddr a, uint32_t n, const char *what)
{
   unsigned i;
   uint8_t *m;
   GLuint b;
   for (i = 0; i < num_seen; i++)
      if (seen[i].a == a && seen[i].n >= n)
         return seen[i].gl;
   if (!(m = memory_at(a, n, what)))
      return 0;
   if (num_seen == 4096)
   {
      for (i = 0; i < num_seen; i++)
         spare_buffers[num_spare++] = seen[i].gl;
      num_seen = 0;
   }
   if (num_spare)
      b = spare_buffers[--num_spare];
   else
      glCreateBuffers(1, &b);
   glNamedBufferData(b, n, m, GL_STREAM_DRAW);
   seen[num_seen].a = a;
   seen[num_seen].n = n;
   seen[num_seen++].gl = b;
   return b;
}
static void forget_buffers(void)
{
   while (num_seen)
      spare_buffers[num_spare++] = seen[--num_seen].gl;
}
/* The GPU writes memory */
static void gpu_wrote(DkGpuAddr a, uint32_t n, const uint8_t *data)
{
   struct tag_DkMemBlock *b = block_at(a, n, "GPU write");
   if (!b)
      return;
   forget_buffers();
   if ((b->flags & DkMemBlockFlags_CpuAccessMask) == DkMemBlockFlags_CpuCached)
   {
      m_unseen *u = calloc(1, sizeof(*u));
      u->block = b;
      u->offset = (uint32_t)(a - b->gpu);
      u->size = n;
      u->data = malloc(n);
      memcpy(u->data, data, n);
      *unseen_end = u;
      unseen_end = &u->next;
   }
   else
      memcpy(b->cpu + (a - b->gpu), data, n);
}

static uint64_t running;
/* use: 0 sampled, 1 target, 2 storage, 3 copied from, 4 copied to */
static void use_texels(m_texels *t, int use, int compute)
{
   static const char *names[] = { "sampled", "drawn to", "stored to", "copied from", "copied to" };
   const uint64_t shaded = done_shading > done_all ? done_shading : done_all;
   const uint64_t drawn  = done_drawing > shaded ? done_drawing : shaded;
   const int writes = use == 1 || use == 2 || use == 4;
   if (!t->alive)
      breach("an image whose memory went to another is %s", names[use]);
   t->used_by = running;
   /* (drawing is in order by itself; stores one after another with no
    * barrier are the renderer's, where they do not overlap, which the
    * Vulkan validation layer's synchronization checks see to) */
   if (t->written && !(t->written_by == 1 && use == 1) && !(t->written_by == 2 && use == 2))
   {
      uint64_t need = t->written_by == 3 || use >= 3 ? done_all
         : t->written_by == 1 && use == 0 && !compute ? drawn : shaded;
      if (t->written > need)
         breach("a %ux%u image is %s with no barrier behind it being %s", t->w, t->h, names[use],
               names[t->written_by == 3 ? 4 : t->written_by]);
   }
   if (writes && t->read && t->read > (t->read_by_copy || use == 4 ? done_all : shaded))
      breach("a %ux%u image is %s with no barrier behind it being read", t->w, t->h, names[use]);
   if (writes)
   {
      t->written    = now;
      t->written_by = use == 4 ? 3 : use;
      t->read       = 0;
   }
   else
   {
      t->read = now;
      t->read_by_copy = use == 3;
   }
}

static GLenum target_of(DkImageType t)
{
   switch (t)
   {
      case DkImageType_2D:      return GL_TEXTURE_2D;
      case DkImageType_2DMS:    return GL_TEXTURE_2D_MULTISAMPLE;
      case DkImageType_2DArray: return GL_TEXTURE_2D_ARRAY;
      case DkImageType_3D:      return GL_TEXTURE_3D;
      default: break;
   }
   fprintf(stderr, "[dkmodel] image type %d is not in the model\n", (int)t);
   exit(3);
}

static m_view *view_of(uint32_t id, const char *what)
{
   const uint8_t *m;
   m_descriptor d;
   m_view *v;
   if (id >= q.imgset_n)
   {
      breach("%s: descriptor %u of a set of %u", what, id, q.imgset_n);
      return NULL;
   }
   if (!(m = memory_at(q.imgset + id * 32ull, 32, what)))
      return NULL;
   memcpy(&d, m, sizeof(d));
   if (d.magic != M_DESC || d.index >= num_views)
   {
      breach("%s: descriptor %u was never written", what, id);
      return NULL;
   }
   if (desc_use.set != q.imgset)
   {
      desc_use.set = q.imgset;
      desc_use.count = q.imgset_n;
      free(desc_use.used);
      desc_use.used = calloc(q.imgset_n, sizeof(*desc_use.used));
   }
   desc_use.used[id] = running;
   v = &views[d.index];
   return v;
}
static GLuint gl_view(m_view *v)
{
   const m_image *i = &v->image;
   const DkImageFormat f = v->view.format ? v->view.format : i->format;
   if (i->type == DkImageType_Buffer)
   {
      GLuint b = buffer_at(i->addr, i->dims[0] * format_of(i->format)->bytes, "texel buffer");
      if (!v->gl_view)
         glCreateTextures(GL_TEXTURE_BUFFER, 1, &v->gl_view);
      glTextureBuffer(v->gl_view, format_of(i->format)->internal, b);
      return v->gl_view;
   }
   if (!v->gl_view)
   {
      const unsigned levels = v->view.mipLevelCount ? v->view.mipLevelCount : i->levels - v->view.mipLevelOffset;
      glGenTextures(1, &v->gl_view);
      glTextureView(v->gl_view, target_of(i->type), i->texels->tex, format_of(f)->internal,
            v->view.mipLevelOffset, i->ms ? 1 : levels, 0, i->type == DkImageType_2DArray ? i->dims[2] : 1);
   }
   return v->gl_view;
}

static void bind_stage(DkStage stage, int source)
{
   const int vs = stage == DkStage_Vertex;
   const GLuint prog = stage == DkStage_Compute ? program_of(q.cs.source, -1) : program_of(q.vs.source, q.fs.source);
   GLint n, i;
   (void)source;
   /* What the program reads, by OpenGL's own list of it */
   glGetProgramiv(prog, GL_ACTIVE_UNIFORMS, &n);
   for (i = 0; i < n; i++)
   {
      static const GLenum props[] = { GL_TYPE, GL_LOCATION };
      GLint p[2], unit;
      int image;
      glGetProgramResourceiv(prog, GL_UNIFORM, i, 2, props, 2, NULL, p);
      if (p[1] < 0 || stage != DkStage_Compute)
         continue;
      glGetUniformiv(prog, p[1], &unit);
      image = p[0] == GL_IMAGE_2D || p[0] == GL_UNSIGNED_INT_IMAGE_2D || p[0] == GL_INT_IMAGE_2D;
      if (image)
      {
         m_view *v = q.img_set[stage][unit] ? view_of(q.img[stage][unit] & 0xfffff, "image") : NULL;
         if (!v)
         {
            breach("a shader's image %d is not bound", unit);
            continue;
         }
         RULE(v->storage, "a descriptor for sampling is bound as an image");
         use_texels(v->image.texels, 2, 1);
         glBindImageTexture((GLuint)unit, gl_view(v), 0, GL_FALSE, 0, GL_READ_WRITE,
               format_of(v->view.format ? v->view.format : v->image.format)->internal);
      }
   }
   for (i = 0; i < n; i++)
   {
      static const GLenum props[] = { GL_TYPE, GL_LOCATION };
      GLint p[2], unit, slot;
      m_view *v;
      uint32_t s;
      glGetProgramResourceiv(prog, GL_UNIFORM, i, 2, props, 2, NULL, p);
      if (p[1] < 0 || p[0] == GL_IMAGE_2D || p[0] == GL_UNSIGNED_INT_IMAGE_2D || p[0] == GL_INT_IMAGE_2D)
         continue;
      glGetUniformiv(prog, p[1], &unit);
      if (stage != DkStage_Compute && (unit >= VS_TEX) != vs)
         continue;
      slot = unit - (vs ? VS_TEX : 0);
      v = q.tex_set[stage][slot] ? view_of(q.tex[stage][slot] & 0xfffff, "texture") : NULL;
      if (!v)
      {
         breach("a shader's texture %d is not bound (%s)", slot, sources[stage == DkStage_Compute ? q.cs.source : vs ? q.vs.source : q.fs.source].path);
         continue;
      }
      RULE(!v->storage, "a descriptor for storage is sampled");
      if (v->image.texels)
      {
         /* (a target of this very draw: what it reads there is for the
          * renderer to know; it must not be what this pass drew before) */
         m_texels *t = v->image.texels;
         if (!(q.have_color && t == q.color.texels) &&
               !(stage == DkStage_Compute && t->written == now))
            use_texels(t, 0, stage == DkStage_Compute);
         else if (stage != DkStage_Compute)
         {
            /* (the feedback shaders read the very pixels they draw to) */
            RULE(!strstr(sources[q.fs.source].path, "feedback") || t->written <= done_drawing,
                  "a feedback draw reads its target with no barrier behind what was drawn");
            glTextureBarrier();
         }
      }
      s = q.tex[stage][slot] >> 20;
      if (s >= q.sampset_n)
         breach("sampler %u of a set of %u", s, q.sampset_n);
      else
      {
         m_descriptor d;
         memcpy(&d, memory_at(q.sampset + s * 32ull, 32, "sampler"), sizeof(d));
         RULE(d.magic == M_SAMP, "sampler descriptor %u was never written", s);
         glBindSampler((GLuint)unit, d.magic == M_SAMP && v->image.type != DkImageType_Buffer && !v->image.ms
               ? samplers[d.index].gl : 0);
      }
      glBindTextureUnit((GLuint)unit, gl_view(v));
   }
   glGetProgramiv(prog, GL_ACTIVE_UNIFORM_BLOCKS, &n);
   for (i = 0; i < n; i++)
   {
      GLint unit, slot, size;
      DkBufExtents *b;
      GLuint gl;
      glGetActiveUniformBlockiv(prog, (GLuint)i, GL_UNIFORM_BLOCK_BINDING, &unit);
      glGetActiveUniformBlockiv(prog, (GLuint)i, GL_UNIFORM_BLOCK_DATA_SIZE, &size);
      if (stage != DkStage_Compute && (unit >= VS_UBO) != vs)
         continue;
      slot = unit - (vs ? VS_UBO : 0);
      b = &q.ubo[stage][slot];
      if (!b->size)
      {
         breach("a shader's uniform buffer %d is not bound (%s)", slot,
               sources[stage == DkStage_Compute ? q.cs.source : vs ? q.vs.source : q.fs.source].path);
         continue;
      }
      RULE(stage != DkStage_Compute || slot < 6, "a compute shader has 6 uniform buffers, not %d", slot + 1);
      gl = buffer_at(b->addr, b->size, "uniform buffer");
      if ((uint32_t)size > b->size)
      {
         /* (a block larger than what is bound: legal, past it is zeros) */
         static uint8_t zero[65536];
         GLuint big = num_spare ? spare_buffers[--num_spare] : 0;
         if (!big)
            glCreateBuffers(1, &big);
         memcpy(zero, memory_at(b->addr, b->size, "uniform buffer"), b->size);
         glNamedBufferData(big, size, zero, GL_STREAM_DRAW);
         memset(zero, 0, b->size);
         if (num_seen < 4096)
         { seen[num_seen].a = 0; seen[num_seen].n = 0; seen[num_seen++].gl = big; }
         gl = big;
      }
      glBindBufferBase(GL_UNIFORM_BUFFER, (GLuint)unit, gl);
   }
}

static GLenum compare_of(DkCompareOp op) { return GL_NEVER + (GLenum)op - 1; }
static GLenum factor_of(unsigned f)
{
   static const GLenum plain[] = { 0, GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA,
      GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR,
      GL_SRC_ALPHA_SATURATE };
   static const GLenum konst[] = { 0, GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR, GL_CONSTANT_ALPHA,
      GL_ONE_MINUS_CONSTANT_ALPHA };
   if (f & 0x20)
      return konst[f & 0x1f];
   return plain[f];
}
static GLenum blendop_of(DkBlendOp op)
{
   static const GLenum ops[] = { 0, GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX };
   return ops[op];
}
static void set_scissor(void)
{
   glEnable(GL_SCISSOR_TEST);
   glScissor((GLint)q.scissor.x, (GLint)q.scissor.y, (GLsizei)q.scissor.width, (GLsizei)q.scissor.height);
}
static void attach(GLuint fb, GLenum at, const m_image *i, unsigned level)
{ glNamedFramebufferTexture(fb, at, i ? i->texels->tex : 0, (GLint)level); }
static void set_targets(void)
{
   if (q.targets_dirty)
   {
      attach(fbo, GL_COLOR_ATTACHMENT0, q.have_color ? &q.color : NULL, q.color_view.mipLevelOffset);
      attach(fbo, GL_DEPTH_ATTACHMENT, q.have_depth ? &q.depth : NULL, q.depth_view.mipLevelOffset);
      glNamedFramebufferDrawBuffer(fbo, q.have_color ? GL_COLOR_ATTACHMENT0 : GL_NONE);
      if (glCheckNamedFramebufferStatus(fbo, GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
         breach("the targets do not go together (colour format %d, %u samples, depth %d)",
               q.have_color ? (int)q.color.format : 0, 1u << q.color.ms, q.have_depth);
      q.targets_dirty = 0;
   }
   glBindFramebuffer(GL_FRAMEBUFFER, fbo);
   if (q.have_color)
      use_texels(q.color.texels, 1, 0);
   if (q.have_depth)
      use_texels(q.depth.texels, 1, 0);
}

static void run_draw(const m_op *o)
{
   static const GLenum prims[] = { GL_POINTS, GL_LINES, GL_LINE_LOOP, GL_LINE_STRIP, GL_TRIANGLES,
      GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN };
   GLuint prog;
   unsigned i;
   const unsigned samples = q.have_color ? q.color.ms : q.have_depth ? q.depth.ms : 0;
   if (!q.vs.magic || !q.fs.magic)
   {
      breach("a draw without shaders");
      return;
   }
   RULE(q.viewport.width > 0, "a draw without a viewport");
   RULE((unsigned)q.ms.mode == samples, "multisample mode %d with targets of mode %u", (int)q.ms.mode, samples);
   prog = program_of(q.vs.source, q.fs.source);
   glUseProgram(prog);
   bind_stage(DkStage_Vertex, 0);
   bind_stage(DkStage_Fragment, 0);
   set_targets();
   set_scissor();
   glViewportIndexedf(0, q.viewport.x, q.viewport.y, q.viewport.width, q.viewport.height);
   glDepthRangef(q.viewport.near, q.viewport.far);
   RULE(q.raster.cullMode == DkFace_None, "culling is not in the model");
   glDisable(GL_CULL_FACE);
   glProvokingVertex(q.raster.provokingVertex == DkProvokingVertex_First
         ? GL_FIRST_VERTEX_CONVENTION : GL_LAST_VERTEX_CONVENTION);
   if (q.have_depth && q.ds.depthTestEnable)
   {
      glEnable(GL_DEPTH_TEST);
      glDepthFunc(compare_of(q.ds.depthCompareOp));
      glDepthMask(q.ds.depthWriteEnable);
   }
   else
      glDisable(GL_DEPTH_TEST);
   if (q.cstate.blendEnableMask & 1)
   {
      glEnable(GL_BLEND);
      glBlendEquationSeparate(blendop_of(q.blend.colorBlendOp), blendop_of(q.blend.alphaBlendOp));
      glBlendFuncSeparate(factor_of(q.blend.srcColorBlendFactor), factor_of(q.blend.dstColorBlendFactor),
            factor_of(q.blend.srcAlphaBlendFactor),
            factor_of((q.dst_alpha_raw & 0x1f) | (q.dst_alpha_raw & 0xc000 ? 0x20 : 0)));
      glBlendColor(q.blendc[0], q.blendc[1], q.blendc[2], q.blendc[3]);
   }
   else
      glDisable(GL_BLEND);
   if (q.ms.alphaToCoverageEnable) glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE); else glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
   glBindVertexArray(vao);
   for (i = 0; i < 16; i++)
   {
      const DkVtxAttribState *a = &q.attribs[i];
      static const struct { unsigned s, n; GLenum f, u, i; } sizes[] = {
         { DkVtxAttribSize_1x32, 1, GL_FLOAT, GL_UNSIGNED_INT, GL_INT }, { DkVtxAttribSize_2x32, 2, GL_FLOAT, GL_UNSIGNED_INT, GL_INT },
         { DkVtxAttribSize_3x32, 3, GL_FLOAT, GL_UNSIGNED_INT, GL_INT }, { DkVtxAttribSize_4x32, 4, GL_FLOAT, GL_UNSIGNED_INT, GL_INT },
         { DkVtxAttribSize_1x16, 1, GL_HALF_FLOAT, GL_UNSIGNED_SHORT, GL_SHORT }, { DkVtxAttribSize_2x16, 2, GL_HALF_FLOAT, GL_UNSIGNED_SHORT, GL_SHORT },
         { DkVtxAttribSize_4x16, 4, GL_HALF_FLOAT, GL_UNSIGNED_SHORT, GL_SHORT }, { DkVtxAttribSize_4x8, 4, 0, GL_UNSIGNED_BYTE, GL_BYTE } };
      unsigned k;
      DkBufExtents *b;
      if (!a->type || a->isFixed)
      {
         glDisableVertexAttribArray(i);
         glVertexAttrib4f(i, 0, 0, 0, 1);
         continue;
      }
      for (k = 0; k < 8 && sizes[k].s != a->size; k++) ;
      if (k == 8)
      {
         breach("vertex attribute size %x is not in the model", (unsigned)a->size);
         continue;
      }
      b = &q.vtx[a->bufferId];
      if (!b->size)
      {
         breach("attribute %u reads vertex buffer %u, which is not bound", i, (unsigned)a->bufferId);
         continue;
      }
      glEnableVertexAttribArray(i);
      if (a->type == DkVtxAttribType_Uint || a->type == DkVtxAttribType_Sint)
         glVertexAttribIFormat(i, (GLint)sizes[k].n, a->type == DkVtxAttribType_Uint ? sizes[k].u : sizes[k].i, a->offset);
      else
         glVertexAttribFormat(i, (GLint)sizes[k].n, a->type == DkVtxAttribType_Float ? sizes[k].f : sizes[k].u,
               a->type == DkVtxAttribType_Unorm, a->offset);
      glVertexAttribBinding(i, a->bufferId);
      glVertexBindingDivisor(a->bufferId, q.strides[a->bufferId].divisor);
      glBindVertexBuffer(a->bufferId, buffer_at(b->addr, b->size, "vertex buffer"), 0, (GLsizei)q.strides[a->bufferId].stride);
   }
   if (o->op == OP_DRAW)
      glDrawArraysInstancedBaseInstance(prims[o->a], (GLint)o->d, (GLsizei)o->b, (GLsizei)o->c, o->e);
   else
   {
      const uint32_t first = o->d * 4;
      GLuint ib = buffer_at(q.idx, first + o->b * 4, "index buffer");
      RULE(q.idx && q.idxfmt == DkIdxFormat_Uint32, "index buffer");
      glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib);
      glDrawElementsInstanced(prims[o->a], (GLsizei)o->b, GL_UNSIGNED_INT, (void *)(uintptr_t)first, (GLsizei)o->c);
   }
   glBindVertexArray(0);
}

static void run_dispatch(const m_op *o)
{
   const GLuint prog = program_of(q.cs.source, -1);
   GLint n, i;
   DkBufExtents *wrote[16];
   GLuint names[16];
   unsigned num = 0;
   glUseProgram(prog);
   bind_stage(DkStage_Compute, 0);
   glGetProgramInterfaceiv(prog, GL_SHADER_STORAGE_BLOCK, GL_ACTIVE_RESOURCES, &n);
   for (i = 0; i < n; i++)
   {
      static const GLenum prop = GL_BUFFER_BINDING;
      GLint slot;
      DkBufExtents *b;
      glGetProgramResourceiv(prog, GL_SHADER_STORAGE_BLOCK, (GLuint)i, 1, &prop, 1, NULL, &slot);
      b = &q.ssbo[DkStage_Compute][slot];
      if (!b->size)
      {
         breach("a shader's storage buffer %d is not bound", slot);
         continue;
      }
      wrote[num] = b;
      names[num] = buffer_at(b->addr, b->size, "storage buffer");
      glBindBufferBase(GL_SHADER_STORAGE_BUFFER, (GLuint)slot, names[num++]);
   }
   glDispatchCompute(o->a, o->b, o->c);
   glMemoryBarrier(GL_ALL_BARRIER_BITS);
   while (num--)
   {
      uint8_t *d = malloc(wrote[num]->size);
      glGetNamedBufferSubData(names[num], 0, wrote[num]->size, d);
      gpu_wrote(wrote[num]->addr, wrote[num]->size, d);
      free(d);
   }
}

static void copy_row_size(const m_image *i, unsigned w, unsigned h, uint32_t *bytes, uint32_t *rows)
{
   const m_format *f = format_of(i->format);
   *bytes = (w + f->block - 1) / f->block * f->bytes;
   *rows = (h + f->block - 1) / f->block;
}
static void run_copy(m_op *o)
{
   m_image *s = &o->u.copy.src, *d = &o->u.copy.dst;
   DkImageRect *sr = &o->u.copy.sr, *dr = &o->u.copy.dr;
   const DkCopyBuf *b = &o->u.copy.buf;
   uint32_t bytes, rows, stride, y;
   if (o->op == OP_COPYIMG)
   {
      use_texels(s->texels, 3, 0);
      use_texels(d->texels, 4, 0);
      if (s->alias)
      {
         const unsigned x = s->texels->sx, y2 = s->texels->sy;
         RULE(d->alias && !(sr->x % x || sr->width % x || dr->x % x || sr->y % y2 || sr->height % y2 || dr->y % y2),
               "a copy of samples that splits a pixel");
         sr->x /= x; sr->width /= x; dr->x /= x; sr->y /= y2; sr->height /= y2; dr->y /= y2;
      }
      glCopyImageSubData(s->texels->tex, target_of(s->texels->type), o->u.copy.sv.mipLevelOffset, (GLint)sr->x, (GLint)sr->y, (GLint)sr->z,
            d->texels->tex, target_of(d->texels->type), o->u.copy.dv.mipLevelOffset, (GLint)dr->x, (GLint)dr->y, (GLint)dr->z,
            (GLsizei)sr->width, (GLsizei)sr->height, (GLsizei)sr->depth);
      return;
   }
   if (o->op == OP_BLIT)
   {
      use_texels(s->texels, 3, 0);
      use_texels(d->texels, 4, 0);
      glNamedFramebufferTexture(rfbo, GL_COLOR_ATTACHMENT0, s->texels->tex, o->u.copy.sv.mipLevelOffset);
      glNamedFramebufferTexture(dfbo, GL_COLOR_ATTACHMENT0, d->texels->tex, o->u.copy.dv.mipLevelOffset);
      glDisable(GL_SCISSOR_TEST);
      RULE(!s->ms || (sr->width == dr->width && sr->height == dr->height && (o->a & DkBlitFlag_FilterLinear) && s->ms < 3),
            "a scaled blit of samples");
      glBlitNamedFramebuffer(rfbo, dfbo, (GLint)sr->x, (GLint)sr->y, (GLint)(sr->x + sr->width), (GLint)(sr->y + sr->height),
            (GLint)dr->x, (GLint)dr->y, (GLint)(dr->x + dr->width), (GLint)(dr->y + dr->height), GL_COLOR_BUFFER_BIT,
            s->ms ? GL_NEAREST : o->a & DkBlitFlag_FilterLinear ? GL_LINEAR : GL_NEAREST);
      return;
   }
   if (o->op == OP_BUF2IMG)
   {
      const m_format *f = format_of(d->format);
      const uint8_t *m;
      uint8_t *t;
      copy_row_size(d, dr->width, dr->height, &bytes, &rows);
      stride = b->rowLength ? b->rowLength : bytes;
      RULE(!b->imageHeight && (dr->depth == 1 || f->block == 1), "a layer stride is not in the model");
      rows *= dr->depth;
      use_texels(d->texels, 4, 0);
      if (!(m = memory_at(b->addr, (uint64_t)stride * (rows - 1) + bytes, "upload")))
         return;
      t = malloc((size_t)bytes * rows);
      for (y = 0; y < rows; y++)
         memcpy(t + (size_t)y * bytes, m + (size_t)y * stride, bytes);
      glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
      if (d->type == DkImageType_3D)
         glTextureSubImage3D(d->texels->tex, o->u.copy.dv.mipLevelOffset, (GLint)dr->x, (GLint)dr->y, (GLint)dr->z,
               (GLsizei)dr->width, (GLsizei)dr->height, (GLsizei)dr->depth, f->format, f->type, t);
      else if (f->block > 1)
         glCompressedTextureSubImage2D(d->texels->tex, o->u.copy.dv.mipLevelOffset, (GLint)dr->x, (GLint)dr->y, (GLsizei)dr->width,
               (GLsizei)dr->height, f->internal, (GLsizei)(bytes * rows), t);
      else
         glTextureSubImage2D(d->texels->tex, o->u.copy.dv.mipLevelOffset, (GLint)dr->x, (GLint)dr->y, (GLsizei)dr->width,
               (GLsizei)dr->height, f->format, f->type, t);
      free(t);
      return;
   }
   {
      const m_format *f = format_of(s->format);
      uint8_t *t;
      copy_row_size(s, sr->width, sr->height, &bytes, &rows);
      stride = b->rowLength ? b->rowLength : bytes;
      use_texels(s->texels, 3, 0);
      t = malloc((size_t)bytes * rows);
      glPixelStorei(GL_PACK_ALIGNMENT, 1);
      glGetTextureSubImage(s->texels->tex, o->u.copy.sv.mipLevelOffset, (GLint)sr->x, (GLint)sr->y, (GLint)sr->z,
            (GLsizei)sr->width, (GLsizei)sr->height, 1, f->format, f->type, (GLsizei)(bytes * rows), t);
      for (y = 0; y < rows; y++)
         gpu_wrote(b->addr + (uint64_t)y * stride, bytes, t + (size_t)y * bytes);
      free(t);
   }
}

static void run_op(m_op *o)
{
   unsigned i;
   now++;
   switch (o->op)
   {
      case OP_BARRIER:
      {
         const int image = (o->b & DkInvalidateFlags_Image) != 0;
         /* (one that leaves the texture cache as it is orders nothing that
          * the rules here look for) */
         if (!image)
            break;
         if (o->a >= DkBarrier_Full)
            done_all = now;
         if (o->a >= DkBarrier_Primitives)
            done_shading = now;
         if (o->a >= DkBarrier_Fragments)
         {
            done_drawing = now;
            glTextureBarrier();
         }
         break;
      }
      case OP_SHADERS:
         for (i = 0; i < o->b; i++)
            if (o->u.shaders[i].stage == DkStage_Vertex) q.vs = o->u.shaders[i];
            else if (o->u.shaders[i].stage == DkStage_Fragment) q.fs = o->u.shaders[i];
            else q.cs = o->u.shaders[i];
         break;
      case OP_UBO:  q.ubo[o->a][o->b] = o->u.buf; break;
      case OP_SSBO: q.ssbo[o->a][o->b] = o->u.buf; break;
      case OP_TEX:  q.tex[o->a][o->b] = o->c; q.tex_set[o->a][o->b] = 1; break;
      case OP_IMG:  q.img[o->a][o->b] = o->c; q.img_set[o->a][o->b] = 1; break;
      case OP_IMGSET:  q.imgset = o->addr; q.imgset_n = o->a; break;
      case OP_SAMPSET: q.sampset = o->addr; q.sampset_n = o->a; break;
      case OP_TARGETS:
         q.have_color = (int)o->a;
         q.have_depth = (int)o->b;
         q.color = o->u.targets.image[0];
         q.depth = o->u.targets.image[1];
         q.color_view = o->u.targets.view[0];
         q.depth_view = o->u.targets.view[1];
         q.targets_dirty = 1;
         break;
      case OP_RASTER: q.raster = o->u.raster; break;
      case OP_MS:     q.ms = o->u.ms; break;
      case OP_COLOR:  q.cstate = o->u.color; break;
      case OP_WRITE:  RULE(o->u.write.masks == 0xffffffffu, "colour masks are not in the model"); break;
      case OP_BLEND:
      {
#ifdef RHI_DRAKO3D
         const unsigned f = o->u.blend[0].dstAlphaBlendFactor;
#else
         const unsigned f = o->u.blend[0].dstColorBlendFactor;
#endif
         q.blend = o->u.blend[0];
         q.dst_alpha_raw = (f & 0x1f) | (f & 0x20 ? 0xc000 : 0);
         break;
      }
      case OP_RAW:    if (!o->a) q.dst_alpha_raw = o->b; break;
      case OP_DEPTH:  q.ds = o->u.depth; break;
      case OP_ATTRIBS:
         memset(q.attribs, 0, sizeof(q.attribs));
         memcpy(q.attribs, o->u.attribs, o->a * sizeof(q.attribs[0]));
         break;
      case OP_STRIDES:
         memset(q.strides, 0, sizeof(q.strides));
         memcpy(q.strides, o->u.strides, o->a * sizeof(q.strides[0]));
         break;
      case OP_VTX:      q.vtx[o->b] = o->u.buf; break;
      case OP_IDX:      q.idx = o->addr; q.idxfmt = o->a; break;
      /* (clip space's y is up: the origin is the upper left) */
      case OP_SWIZZLE:  glClipControl(o->a ? GL_LOWER_LEFT : GL_UPPER_LEFT, GL_ZERO_TO_ONE); break;
      case OP_VIEWPORT: q.viewport = o->u.viewport; break;
      case OP_SCISSOR:  q.scissor = o->u.scissor; break;
      case OP_BLENDCONST: memcpy(q.blendc, o->u.f, sizeof(q.blendc)); break;
      case OP_CLEARCOLOR:
      {
         const int kind = q.have_color ? format_of(q.color.format)->kind : 0;
         RULE(q.have_color && !o->a, "a clear with no colour target");
         set_targets();
         set_scissor();
         if (kind == 1)      glClearBufferuiv(GL_COLOR, 0, o->u.u);
         else if (kind == 2) glClearBufferiv(GL_COLOR, 0, (const GLint *)o->u.u);
         else                glClearBufferfv(GL_COLOR, 0, o->u.f);
         break;
      }
      case OP_CLEARDEPTH:
         RULE(q.have_depth, "a depth clear with no depth target");
         set_targets();
         set_scissor();
         glDepthMask(GL_TRUE);
         glClearBufferfv(GL_DEPTH, 0, o->u.f);
         break;
      case OP_DISCARDDEPTH:
      {
         /* (to something no one would draw with) */
         static const float gone = 0.25f;
         set_targets();
         glDisable(GL_SCISSOR_TEST);
         glDepthMask(GL_TRUE);
         glClearBufferfv(GL_DEPTH, 0, &gone);
         break;
      }
      case OP_DRAW: case OP_DRAWIDX: run_draw(o); break;
      case OP_DISPATCH: run_dispatch(o); break;
      case OP_COPYBUF:
      {
         uint8_t *m = memory_at(o->addr, o->a, "buffer copy");
         if (m)
            gpu_wrote(o->addr2, o->a, m);
         break;
      }
      case OP_COPYIMG: case OP_BLIT: case OP_BUF2IMG: case OP_IMG2BUF: run_copy(o); break;
   }
   {
      GLenum e = glGetError();
      if (e)
         breach("OpenGL error %x running command %d (format %u, type %u)", e, (int)o->op,
               o->op >= OP_COPYIMG && o->op <= OP_BUF2IMG ? o->u.copy.dst.format : 0,
               o->op >= OP_COPYIMG && o->op <= OP_BUF2IMG ? o->u.copy.dst.type : 0);
   }
}

static void complete(uint64_t number)
{
   while (pending && pending->number <= number)
   {
      m_pending *p = pending;
      size_t i;
      running = p->number;
      for (i = 0; p->list && i < p->list->n; i++)
         run_op(&p->list->ops[i]);
      forget_buffers();
      completed = p->number;
      pending = p->next;
      if (!pending)
         pending_end = &pending;
      free(p);
   }
   if (completed < number)
      completed = number;
}

DkQueue dkQueueCreate(DkQueueMaker const *maker)
{
   the_queue = calloc(1, sizeof(*the_queue));
   the_queue->maker = *maker;
   RULE(maker->commandMemorySize >= DK_QUEUE_MIN_CMDMEM_SIZE &&
         !(maker->commandMemorySize & (DK_MEMBLOCK_ALIGNMENT - 1)), "queue command memory");
   RULE(!(maker->perWarpScratchMemorySize & (DK_PER_WARP_SCRATCH_MEM_ALIGNMENT - 1)), "queue scratch memory");
   return the_queue;
}
void dkQueueDestroy(DkQueue queue) { dkQueueWaitIdle(queue); fprintf(stderr, "[dkmodel] at most %u control entries in a command buffer\n", most_entries); free(queue); the_queue = NULL; }
bool dkQueueIsInErrorState(DkQueue queue) { (void)queue; return false; }
void dkQueueSubmitCommands(DkQueue queue, DkCmdList cmds)
{
   m_pending *p = calloc(1, sizeof(*p));
   (void)queue;
   p->list = (m_list *)cmds;
   p->number = ++submitted;
   if (p->list)
   {
      RULE(!p->list->submission, "a command list is submitted twice");
      p->list->submission = p->number;
      copied = p->list->copied;
   }
   *pending_end = p;
   pending_end = &p->next;
}
typedef struct { uint32_t magic, flush; uint64_t number; } m_fence;
void dkQueueSignalFence(DkQueue queue, DkFence *f, bool flush)
{
   m_fence *m = (m_fence *)(void *)f;
   (void)queue;
   RULE(!copied, "a fence signalled with no full barrier after a copy");
   m->magic = M_DESC;
   m->flush = flush;
   m->number = submitted;
}
void dkQueueFlush(DkQueue queue)
{
   (void)queue;
   flushed = submitted;
   if (getenv("DKMODEL_EARLY"))
   {
      /* (run, but not known to be done: what is let go of now is as wrong
       * as it was) */
      const uint64_t known = completed;
      complete(flushed);
      completed = known;
   }
}
DkResult dkFenceWait(DkFence *f, int64_t timeout)
{
   m_fence *m = (m_fence *)(void *)f;
   if (m->magic != M_DESC)
      return DkResult_Success;
   RULE(m->number <= flushed, "waiting for a fence that was not flushed: it would never come");
   if (!timeout && m->number > completed)
      return DkResult_Timeout;
   if (m->number > completed)
      complete(m->number);
   return DkResult_Success;
}
void dkQueueWaitIdle(DkQueue queue) { dkQueueFlush(queue); complete(submitted); }
int dk_model_fence_flushed(const DkFence *f)
{
   const m_fence *m = (const m_fence *)(const void *)f;
   return m->magic == M_DESC && m->flush && m->number <= flushed;
}

/* ---- memory ---- */
DkMemBlock dkMemBlockCreate(DkMemBlockMaker const *maker)
{
   DkMemBlock b = calloc(1, sizeof(*b));
   uint32_t cpu = maker->flags & DkMemBlockFlags_CpuAccessMask;
   RULE(maker->size && !(maker->size & (DK_MEMBLOCK_ALIGNMENT - 1)), "memory block of %u bytes", maker->size);
   RULE(!((uintptr_t)maker->storage & (DK_MEMBLOCK_ALIGNMENT - 1)), "memory block storage misaligned");
   if (maker->flags & (DkMemBlockFlags_Code | DkMemBlockFlags_Image))
      RULE(maker->flags & DkMemBlockFlags_GpuAccessMask, "code or image memory the GPU cannot see");
   b->flags = maker->flags;
   if ((maker->flags & DkMemBlockFlags_Code) && !cpu)
      b->flags |= DkMemBlockFlags_CpuUncached;
   b->size = maker->size;
   b->cpu = maker->storage;
   if (!b->cpu)
   {
      b->owned = 1;
      if (posix_memalign((void **)&b->cpu, DK_MEMBLOCK_ALIGNMENT, maker->size))
         exit(3);
   }
   /* (what is there before anybody writes it is anything) */
   memset(b->cpu, 0xa5, b->size);
   b->gpu = next_gpu;
   next_gpu += ((uint64_t)b->size + 0x1ffff) & ~0xffffull;
   b->next = blocks;
   blocks = b;
   return b;
}
static void drop_texels(DkGpuAddr a, uint64_t size, const char *why)
{
   m_texels *t;
   for (t = all_texels; t; t = t->next)
      if (t->alive && t->addr < a + size && a < t->addr + t->size)
      {
         if (t->used_by > completed)
            breach("%s over an image that submission %llu, not done, uses", why, (unsigned long long)t->used_by);
         t->alive = 0;
         glDeleteTextures(1, &t->tex);
      }
}
void dkMemBlockDestroy(DkMemBlock b)
{
   struct tag_DkMemBlock **l = &blocks;
   drop_texels(b->gpu, b->size, "memory is given back");
   while (*l != b)
      l = &(*l)->next;
   *l = b->next;
   if (b->owned)
      free(b->cpu);
   free(b);
}
void *dkMemBlockGetCpuAddr(DkMemBlock b)
{
   RULE(b->flags & DkMemBlockFlags_CpuAccessMask, "the CPU address of memory it cannot see");
   return b->cpu;
}
DkGpuAddr dkMemBlockGetGpuAddr(DkMemBlock b) { return b->gpu; }
uint32_t dkMemBlockGetSize(DkMemBlock b) { return b->size; }
DkResult dkMemBlockFlushCpuCache(DkMemBlock b, uint32_t offset, uint32_t size)
{
   m_unseen **l = &unseen;
   RULE(offset < b->size && size <= b->size - offset, "cache flush out of its block");
   while (*l)
   {
      m_unseen *u = *l;
      if (u->block == b && u->offset < offset + size && offset < u->offset + u->size)
      {
         /* (by whole cache lines, so at least what was asked for) */
         memcpy(b->cpu + u->offset, u->data, u->size);
         *l = u->next;
         free(u->data);
         free(u);
      }
      else
         l = &u->next;
   }
   unseen_end = l;
   return DkResult_Success;
}

/* ---- images, samplers, shaders ---- */
void dkImageLayoutInitialize(DkImageLayout *obj, DkImageLayoutMaker const *k)
{
   m_image *l = IMG(obj);
   const m_format *f = format_of(k->format);
   unsigned i, sx, sy;
   memset(obj, 0, sizeof(*obj));
   RULE(k->dimensions[0] && k->mipLevels, "image without a size");
   RULE(k->type != DkImageType_2DMS || k->msMode, "a multisampled image of one sample");
   RULE(!(k->flags & DkImageFlags_UsageRender) || f->render, "format %d cannot be drawn to", (int)k->format);
   RULE(!(k->flags & DkImageFlags_UsageLoadStore) || f->store, "format %d cannot be stored to", (int)k->format);
   RULE(!(k->flags & DkImageFlags_Usage2DEngine) || (f->engine2d && k->type != DkImageType_3D), "format %d is not for the 2D engine", (int)k->format);
   l->magic = M_LAYOUT;
   l->type = k->type;
   l->flags = k->flags;
   l->format = k->format;
   l->ms = k->type == DkImageType_2DMS ? k->msMode : 0;
   l->levels = k->type == DkImageType_2DMS || k->type == DkImageType_Buffer ? 1 : k->mipLevels;
   for (i = 0; i < 3; i++)
      l->dims[i] = k->dimensions[i];
   if (k->type == DkImageType_2D || k->type == DkImageType_2DMS)
      l->dims[2] = 1;
   if (k->type == DkImageType_Buffer)
   {
      l->size = (uint64_t)l->dims[0] * f->bytes;
      l->align = f->bytes;
      return;
   }
   sx = l->ms == 0 ? 1 : l->ms == 3 ? 4 : 2;
   sy = l->ms >= 2 ? 2 : 1;
   for (i = 0; i < l->levels; i++)
   {
      uint32_t w = l->dims[0] * sx >> i, h = l->dims[1] * sy >> i, bytes, rows;
      copy_row_size(l, w ? w : 1, h ? h : 1, &bytes, &rows);
      l->size += (uint64_t)((bytes + 63) & ~63u) * ((rows + 127) & ~127u) * (l->type == DkImageType_3D ? l->dims[2] : 1);
   }
   if (l->type == DkImageType_2DArray)
      l->size *= l->dims[2];
   l->align = f->kind == 3 ? 0x20000 : 512;
   l->size = (l->size + l->align - 1) & ~(uint64_t)(l->align - 1);
}
uint64_t dkImageLayoutGetSize(DkImageLayout const *obj) { return CIMG(obj)->size; }
uint32_t dkImageLayoutGetAlignment(DkImageLayout const *obj) { return CIMG(obj)->align; }
void dkImageInitialize(DkImage *obj, DkImageLayout const *layout, DkMemBlock mem, uint32_t offset)
{
   m_image *i = IMG(obj);
   m_texels *t;
   memcpy(obj, layout, sizeof(*layout));
   RULE(CIMG(layout)->magic == M_LAYOUT, "an image without a layout");
   RULE(!(offset & (i->align - 1)), "image at %x, which needs %x", offset, i->align);
   RULE(offset + i->size <= mem->size, "image past its block");
   i->magic = M_IMAGE;
   i->addr = mem->gpu + offset;
   i->texels = NULL;
   if (i->type == DkImageType_Buffer)
      return;
   RULE(mem->flags & DkMemBlockFlags_Image, "an image in memory not made for images");
   /* The same memory again, a texel for every sample */
   for (t = all_texels; t; t = t->next)
      if (t->alive && t->addr == i->addr && t->samples > 1 && t->format == i->format && i->type == DkImageType_2D &&
            t->w * t->sx == i->dims[0] && t->h * t->sy == i->dims[1])
      {
         i->texels = t;
         i->alias = 1;
         return;
      }
   drop_texels(i->addr, i->size, "an image is made");
   t = calloc(1, sizeof(*t));
   t->addr = i->addr;
   t->size = i->size;
   t->type = i->type;
   t->format = i->format;
   t->w = i->dims[0];
   t->h = i->dims[1];
   t->d = i->dims[2];
   t->levels = i->levels;
   t->samples = 1u << i->ms;
   t->sx = i->ms == 0 ? 1 : i->ms == 3 ? 4 : 2;
   t->sy = i->ms >= 2 ? 2 : 1;
   t->alive = 1;
   glCreateTextures(target_of(t->type), 1, &t->tex);
   if (t->samples > 1)
      glTextureStorage2DMultisample(t->tex, (GLsizei)t->samples, format_of(t->format)->internal, (GLsizei)t->w, (GLsizei)t->h, GL_TRUE);
   else if (t->type == DkImageType_2D)
      glTextureStorage2D(t->tex, (GLsizei)t->levels, format_of(t->format)->internal, (GLsizei)t->w, (GLsizei)t->h);
   else
      glTextureStorage3D(t->tex, (GLsizei)t->levels, format_of(t->format)->internal, (GLsizei)t->w, (GLsizei)t->h, (GLsizei)t->d);
   t->next = all_texels;
   all_texels = t;
   i->texels = t;
}
DkGpuAddr dkImageGetGpuAddr(DkImage const *obj) { return CIMG(obj)->addr; }
static DkGpuAddr gpu_of(const void *cpu)
{
   struct tag_DkMemBlock *b;
   for (b = blocks; b; b = b->next)
      if ((const uint8_t *)cpu >= b->cpu && (const uint8_t *)cpu < b->cpu + b->size)
         return b->gpu + (DkGpuAddr)((const uint8_t *)cpu - b->cpu);
   return 0;
}
void dkImageDescriptorInitialize(DkImageDescriptor *obj, DkImageView const *view, bool storage, bool decay)
{
   const DkGpuAddr at = gpu_of(obj);
   m_descriptor d;
   m_view *v;
   unsigned i;
   RULE(CIMG(view->pImage)->magic == M_IMAGE, "a descriptor of no image");
   RULE(!decay, "decayed samples are not in the model");
   RULE(!storage || (CIMG(view->pImage)->flags & DkImageFlags_UsageLoadStore), "a storage descriptor of an image not made for it");
   if (at && desc_use.set && at >= desc_use.set && at < desc_use.set + desc_use.count * 32ull)
   {
      const uint64_t used = desc_use.used[(at - desc_use.set) / 32];
      if (used > completed)
         breach("a descriptor is written again while submission %llu, not done, uses it", (unsigned long long)used);
   }
   memset(&d, 0, sizeof(d));
   memcpy(&d, obj, sizeof(d));
   i = d.magic == M_DESC && d.index < num_views ? d.index : num_views;
   if (i == num_views)
   {
      if (num_views == cap_views)
      {
         cap_views = cap_views ? cap_views * 2 : 1024;
         views = realloc(views, cap_views * sizeof(*views));
      }
      num_views++;
      memset(&views[i], 0, sizeof(views[i]));
   }
   v = &views[i];
   if (v->gl_view)
      glDeleteTextures(1, &v->gl_view);
   v->gl_view = 0;
   v->image = *CIMG(view->pImage);
   v->view = *view;
   v->storage = storage;
   memset(&d, 0, sizeof(d));
   d.magic = M_DESC;
   d.index = i;
   memcpy(obj, &d, sizeof(d));
}
void dkSamplerDescriptorInitialize(DkSamplerDescriptor *obj, DkSampler const *s)
{
   static const GLenum wraps[] = { GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_BORDER };
   static const GLenum mins[2][3] = {
      { GL_NEAREST, GL_NEAREST_MIPMAP_NEAREST, GL_NEAREST_MIPMAP_LINEAR },
      { GL_LINEAR, GL_LINEAR_MIPMAP_NEAREST, GL_LINEAR_MIPMAP_LINEAR } };
   m_descriptor d;
   GLuint g;
   glCreateSamplers(1, &g);
   glSamplerParameteri(g, GL_TEXTURE_MIN_FILTER, (GLint)mins[s->minFilter - 1][s->mipFilter - 1]);
   glSamplerParameteri(g, GL_TEXTURE_MAG_FILTER, s->magFilter == DkFilter_Linear ? GL_LINEAR : GL_NEAREST);
   glSamplerParameteri(g, GL_TEXTURE_WRAP_S, (GLint)wraps[s->wrapMode[0]]);
   glSamplerParameteri(g, GL_TEXTURE_WRAP_T, (GLint)wraps[s->wrapMode[1]]);
   glSamplerParameteri(g, GL_TEXTURE_WRAP_R, (GLint)wraps[s->wrapMode[2]]);
   if (s->compareEnable)
   {
      glSamplerParameteri(g, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
      glSamplerParameteri(g, GL_TEXTURE_COMPARE_FUNC, (GLint)compare_of(s->compareOp));
   }
   memset(&d, 0, sizeof(d));
   d.magic = M_SAMP;
   d.index = num_samplers;
   samplers[num_samplers++ % 256].gl = g;
   memcpy(obj, &d, sizeof(d));
}
void dkShaderInitialize(DkShader *obj, DkShaderMaker const *k)
{
   static const DkStage stages[] = { DkStage_Vertex, DkStage_Fragment, DkStage_Geometry, DkStage_TessCtrl, DkStage_TessEval, DkStage_Compute };
   const uint8_t *d = k->codeMem->cpu + k->codeOffset;
   uint32_t h[6], size, type, scratch;
   m_shader *s = SHD(obj);
   memset(obj, 0, sizeof(*obj));
   RULE(k->codeMem->flags & DkMemBlockFlags_Code, "shader code in memory not made for it");
   RULE(!(k->codeOffset & (DK_SHADER_CODE_ALIGNMENT - 1)), "shader code misaligned");
   memcpy(h, d, sizeof(h));
   if (h[0] != 0x48534b44u)
   {
      breach("not a DKSH shader at %x", k->codeOffset);
      return;
   }
   size = h[2] + h[3];
   RULE(k->codeOffset + size <= k->codeMem->size - DK_SHADER_CODE_UNUSABLE_SIZE, "shader code in the end of its block");
   memcpy(&type, d + h[4], 4);
   memcpy(&scratch, d + h[4] + 20, 4);
   RULE(!the_queue || scratch <= the_queue->maker.perWarpScratchMemorySize, "a shader needs %u bytes a warp, the queue has %u",
         scratch, the_queue->maker.perWarpScratchMemorySize);
   s->stage = stages[type];
   s->hash = fnv(d, size);
   for (s->source = 0; s->source < (int)num_sources; s->source++)
      if (sources[s->source].hash == s->hash)
         break;
   if (s->source == (int)num_sources)
   {
      breach("DKMODEL_SHADERS has no source for the shader at %x", k->codeOffset);
      return;
   }
   s->magic = M_DESC;
}
bool dkShaderIsValid(DkShader const *obj) { return SHD((void *)obj)->magic == M_DESC; }
DkStage dkShaderGetStage(DkShader const *obj) { return (DkStage)SHD((void *)obj)->stage; }
void dkMultisampleStateSetLocations(DkMultisampleState *obj, DkSampleLocation const *l, uint32_t n)
{ (void)obj; RULE(!l && !n, "sample locations are not in the model"); }

DkDevice dkDeviceCreate(DkDeviceMaker const *maker)
{
   static const EGLint cfg_attr[] = { EGL_SURFACE_TYPE, 0, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE };
   static const EGLint ctx_attr[] = { EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5,
      EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
   EGLConfig cfg;
   EGLint n;
   the_device = calloc(1, sizeof(*the_device));
   the_device->maker = *maker;
   if (maker->flags != (DkDeviceFlags_DepthZeroToOne | DkDeviceFlags_OriginUpperLeft))
   {
      fprintf(stderr, "[dkmodel] only an upper left origin and depth from 0 to 1 are in the model\n");
      return NULL;
   }
   setenv("EGL_PLATFORM", "surfaceless", 0);
   the_device->dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
   if (!eglInitialize(the_device->dpy, NULL, NULL) || !eglBindAPI(EGL_OPENGL_API) ||
         !eglChooseConfig(the_device->dpy, cfg_attr, &cfg, 1, &n) || n < 1 ||
         !(the_device->ctx = eglCreateContext(the_device->dpy, cfg, EGL_NO_CONTEXT, ctx_attr)) ||
         !eglMakeCurrent(the_device->dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, the_device->ctx))
   {
      fprintf(stderr, "[dkmodel] no OpenGL 4.5 context\n");
      return NULL;
   }
   fprintf(stderr, "[dkmodel] on %s, %s\n", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
   glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE);
   glEnable(GL_FRAMEBUFFER_SRGB);
   glCreateFramebuffers(1, &fbo);
   glCreateFramebuffers(1, &rfbo);
   glCreateFramebuffers(1, &dfbo);
   glGenVertexArrays(1, &vao);
   find_sources();
   return the_device;
}
void dkDeviceDestroy(DkDevice d)
{
   RULE(!blocks, "the device goes while there are memory blocks");
   eglMakeCurrent(d->dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
   eglDestroyContext(d->dpy, d->ctx);
   free(d);
}

/* For the frontend: a frame's texels, RGBA32F */
unsigned dk_model_image_flags(const DkImage *i) { return CIMG(i)->flags; }
int dk_model_image_read(const DkImage *image, unsigned w, unsigned h, float *rgba)
{
   const m_image *i = CIMG(image);
   if (i->magic != M_IMAGE || !i->texels || !i->texels->alive || w > i->dims[0] || h > i->dims[1])
      return 0;
   glPixelStorei(GL_PACK_ALIGNMENT, 1);
   glGetTextureSubImage(i->texels->tex, 0, 0, 0, 0, (GLsizei)w, (GLsizei)h, 1, GL_RGBA, GL_FLOAT,
         (GLsizei)(w * h * 16), rgba);
   return i->texels->written <= now;
}
