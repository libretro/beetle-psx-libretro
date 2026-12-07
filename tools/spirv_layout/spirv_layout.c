/* spirv_layout: reads a prebuilt SPIR-V module (a glslc -mfmt=c .inc)
 * and writes what the Vulkan renderer needs to know of it, as a C
 * initialiser of ShaderModuleInfo (rhi/rhi_lib_vulkan.c): the module's
 * hash (the renderer's FNV-1a over its words, the key of its shader
 * cache and of the on-disk pipeline list) and the resource layout its
 * descriptor set and pipeline layouts are built from.
 *
 * The core never parses or hashes SPIR-V: every shader it runs is
 * prebuilt, so both are fixed when the shader is built and are checked
 * in beside it (rhi/shaders_vulkan/prebuilt/<name>.info.inc).
 * rebuild_shaders.sh writes them; CI runs --check so a shader rebuilt
 * without its layout fails.
 *
 * What counts as a resource follows SPIRV-Cross's
 * get_shader_resources(), which the core used to call at load time:
 * every non-Function, non-builtin variable, active or not. Modules are
 * stripped of debug instructions (names, source text) first: nothing
 * reads them, and they were an eighth of the SPIR-V the core carries.
 * Without names there are no name-matched immutable samplers; no
 * shader used them.
 *
 *   spirv_layout --strip <in.inc>            drop debug instructions, in place
 *   spirv_layout <in.inc> <out.info.inc>     write
 *   spirv_layout --check <in.inc> <info.inc> compare, exit 1 if stale or
 *                                            not stripped
 *   spirv_layout --dump <in.inc>             one line of fields, stdout
 *
 * C89. Build tool only; not part of the core. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

typedef unsigned int  u32;
#if defined(_MSC_VER) && _MSC_VER < 1600
typedef unsigned __int64 u64;
#else
typedef unsigned long long u64;
#endif

/* The renderer's limits, from the header it includes too. */
#include "../../rhi/rhi_vulkan_limits.h"

#define SL_NUM_SETS            VULKAN_NUM_DESCRIPTOR_SETS
/* Locations of a stage's interface the renderer does not bound: the
 * width of the masks. */
#define SL_MAX_LOCATIONS       32

/* Execution models */
#define SL_EXEC_VERTEX   0
#define SL_EXEC_FRAGMENT 4

/* SPIR-V opcodes */
#define SL_OP_SOURCE_CONTINUED      2
#define SL_OP_SOURCE                3
#define SL_OP_SOURCE_EXTENSION      4
#define SL_OP_NAME                  5
#define SL_OP_MEMBER_NAME           6
#define SL_OP_STRING                7
#define SL_OP_LINE                  8
#define SL_OP_NO_LINE               317
#define SL_OP_MODULE_PROCESSED      330
#define SL_OP_ENTRY_POINT           15
#define SL_OP_TYPE_BOOL             20
#define SL_OP_TYPE_INT              21
#define SL_OP_TYPE_FLOAT            22
#define SL_OP_TYPE_VECTOR           23
#define SL_OP_TYPE_MATRIX           24
#define SL_OP_TYPE_IMAGE            25
#define SL_OP_TYPE_SAMPLER          26
#define SL_OP_TYPE_SAMPLED_IMAGE    27
#define SL_OP_TYPE_ARRAY            28
#define SL_OP_TYPE_RUNTIME_ARRAY    29
#define SL_OP_TYPE_STRUCT           30
#define SL_OP_TYPE_POINTER          32
#define SL_OP_CONSTANT              43
#define SL_OP_SPEC_CONSTANT_TRUE    48
#define SL_OP_SPEC_CONSTANT_FALSE   49
#define SL_OP_SPEC_CONSTANT         50
#define SL_OP_SPEC_CONSTANT_COMPOSITE 51
#define SL_OP_VARIABLE              59
#define SL_OP_DECORATE              71
#define SL_OP_MEMBER_DECORATE       72

/* Decorations */
#define SL_DEC_SPEC_ID        1
#define SL_DEC_BLOCK          2
#define SL_DEC_BUFFER_BLOCK   3
#define SL_DEC_ROW_MAJOR      4
#define SL_DEC_COL_MAJOR      5
#define SL_DEC_ARRAY_STRIDE   6
#define SL_DEC_MATRIX_STRIDE  7
#define SL_DEC_BUILTIN        11
#define SL_DEC_LOCATION       30
#define SL_DEC_BINDING        33
#define SL_DEC_DESC_SET       34
#define SL_DEC_OFFSET         35

/* Storage classes */
#define SL_SC_UNIFORM_CONSTANT 0
#define SL_SC_INPUT            1
#define SL_SC_UNIFORM          2
#define SL_SC_OUTPUT           3
#define SL_SC_FUNCTION         7
#define SL_SC_PUSH_CONSTANT    9
#define SL_SC_STORAGE_BUFFER   12

/* Image dims */
#define SL_DIM_BUFFER   5
#define SL_DIM_SUBPASS  6

/* Per-id decoration flags */
#define SL_F_BLOCK        0x01u
#define SL_F_BUFFER_BLOCK 0x02u
#define SL_F_BUILTIN      0x04u
#define SL_F_SPEC_ID      0x08u
#define SL_F_MEMBER_BUILTIN 0x10u

struct sl_id
{
   u32 op;        /* defining opcode, 0 if none */
   u32 at;        /* word index of the defining instruction */
   u32 flags;
   u32 location;
   u32 binding;
   u32 set;
   u32 spec_id;
   u32 array_stride;
};

struct sl_member_dec
{
   u32 type;
   u32 member;
   u32 dec;
   u32 value;
};

struct sl_set_layout
{
   u32 sampled_image_mask;
   u32 storage_image_mask;
   u32 uniform_buffer_mask;
   u32 storage_buffer_mask;
   u32 sampled_buffer_mask;
   u32 input_attachment_mask;
   u32 sampler_mask;
   u32 separate_image_mask;
   u32 fp_mask;
   u32 immutable_sampler_mask;
   u64 immutable_samplers;
};

struct sl_layout
{
   u32 input_mask;
   u32 output_mask;
   u32 push_constant_size;
   u32 spec_constant_mask;
   struct sl_set_layout sets[SL_NUM_SETS];
};

struct sl_module
{
   const u32 *w;
   u32 n;
   u32 bound;
   struct sl_id *ids;
   struct sl_member_dec *mdec;
   u32 mdec_count;
   u32 entry_at;   /* word index of the first OpEntryPoint */
   u32 entry_len;
   const char *path;
};

static int sl_fail(const struct sl_module *m, const char *what)
{
   fprintf(stderr, "spirv_layout: %s: %s\n", m->path, what);
   return 0;
}

/* ---- reading the .inc ---- */

static u32 *sl_read_inc(const char *path, u32 *count)
{
   FILE *f = fopen(path, "rb");
   long len;
   char *text;
   u32 *words;
   u32 n = 0;
   long i;

   *count = 0;
   if (!f)
      return NULL;
   fseek(f, 0, SEEK_END);
   len = ftell(f);
   fseek(f, 0, SEEK_SET);
   text = (char*)malloc((size_t)len + 1);
   if (!text || fread(text, 1, (size_t)len, f) != (size_t)len)
   {
      fclose(f);
      free(text);
      return NULL;
   }
   fclose(f);
   text[len] = '\0';

   /* At most one word per 3 characters ("0x0"). */
   words = (u32*)malloc(((size_t)len / 3 + 1) * sizeof(u32));
   if (!words)
   {
      free(text);
      return NULL;
   }

   for (i = 0; i < len; i++)
   {
      if (text[i] == '0' && (text[i + 1] == 'x' || text[i + 1] == 'X'))
      {
         u32 v = 0;
         i += 2;
         while (isxdigit((unsigned char)text[i]))
         {
            int c = text[i];
            v = (v << 4) | (u32)(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
            i++;
         }
         words[n++] = v;
      }
   }
   free(text);
   *count = n;
   return words;
}

/* ---- module parse ---- */

static int sl_parse(struct sl_module *m)
{
   u32 i;
   u32 mdec_cap = 0;

   if (m->n < 5 || m->w[0] != 0x07230203u)
      return sl_fail(m, "not a SPIR-V module");
   m->bound = m->w[3];
   m->ids   = (struct sl_id*)calloc(m->bound, sizeof(*m->ids));
   if (!m->ids)
      return sl_fail(m, "out of memory");

   /* Count member decorations first. */
   for (i = 5; i < m->n; )
   {
      u32 wc = m->w[i] >> 16;
      if (!wc || i + wc > m->n)
         return sl_fail(m, "malformed instruction");
      if ((m->w[i] & 0xffffu) == SL_OP_MEMBER_DECORATE)
         mdec_cap++;
      i += wc;
   }
   m->mdec = (struct sl_member_dec*)calloc(mdec_cap + 1, sizeof(*m->mdec));
   if (!m->mdec)
      return sl_fail(m, "out of memory");

   for (i = 5; i < m->n; )
   {
      u32 wc = m->w[i] >> 16;
      u32 op = m->w[i] & 0xffffu;
      const u32 *o = &m->w[i + 1];
      u32 id;

      switch (op)
      {
         case SL_OP_ENTRY_POINT:
            if (!m->entry_at)
            {
               m->entry_at  = i;
               m->entry_len = wc;
            }
            break;
         case SL_OP_DECORATE:
            id = o[0];
            if (id >= m->bound)
               return sl_fail(m, "decoration target out of range");
            switch (o[1])
            {
               case SL_DEC_BLOCK:        m->ids[id].flags |= SL_F_BLOCK; break;
               case SL_DEC_BUFFER_BLOCK: m->ids[id].flags |= SL_F_BUFFER_BLOCK; break;
               case SL_DEC_BUILTIN:      m->ids[id].flags |= SL_F_BUILTIN; break;
               case SL_DEC_SPEC_ID:
                  m->ids[id].flags  |= SL_F_SPEC_ID;
                  m->ids[id].spec_id = o[2];
                  break;
               case SL_DEC_LOCATION:     m->ids[id].location = o[2]; break;
               case SL_DEC_BINDING:      m->ids[id].binding  = o[2]; break;
               case SL_DEC_DESC_SET:     m->ids[id].set      = o[2]; break;
               case SL_DEC_ARRAY_STRIDE: m->ids[id].array_stride = o[2]; break;
               default: break;
            }
            break;
         case SL_OP_MEMBER_DECORATE:
            if (o[0] >= m->bound)
               return sl_fail(m, "decoration target out of range");
            m->mdec[m->mdec_count].type   = o[0];
            m->mdec[m->mdec_count].member = o[1];
            m->mdec[m->mdec_count].dec    = o[2];
            m->mdec[m->mdec_count].value  = wc > 4 ? o[3] : 0;
            m->mdec_count++;
            if (o[2] == SL_DEC_BUILTIN)
               m->ids[o[0]].flags |= SL_F_MEMBER_BUILTIN;
            break;
         case SL_OP_TYPE_BOOL:
         case SL_OP_TYPE_INT:
         case SL_OP_TYPE_FLOAT:
         case SL_OP_TYPE_VECTOR:
         case SL_OP_TYPE_MATRIX:
         case SL_OP_TYPE_IMAGE:
         case SL_OP_TYPE_SAMPLER:
         case SL_OP_TYPE_SAMPLED_IMAGE:
         case SL_OP_TYPE_ARRAY:
         case SL_OP_TYPE_RUNTIME_ARRAY:
         case SL_OP_TYPE_STRUCT:
         case SL_OP_TYPE_POINTER:
            if (o[0] >= m->bound)
               return sl_fail(m, "result id out of range");
            m->ids[o[0]].op = op;
            m->ids[o[0]].at = i;
            break;
         case SL_OP_CONSTANT:
         case SL_OP_SPEC_CONSTANT_TRUE:
         case SL_OP_SPEC_CONSTANT_FALSE:
         case SL_OP_SPEC_CONSTANT:
         case SL_OP_SPEC_CONSTANT_COMPOSITE:
         case SL_OP_VARIABLE:
            if (o[1] >= m->bound)
               return sl_fail(m, "result id out of range");
            m->ids[o[1]].op = op;
            m->ids[o[1]].at = i;
            break;
         default:
            break;
      }
      i += wc;
   }
   if (!m->entry_at)
      return sl_fail(m, "no entry point");
   return 1;
}

/* Operand k (0-based, after the opcode word) of the instruction defining id. */
static u32 sl_operand(const struct sl_module *m, u32 id, u32 k)
{
   return m->w[m->ids[id].at + 1 + k];
}

static u32 sl_member_dec(const struct sl_module *m, u32 type, u32 member,
      u32 dec, int *found)
{
   u32 i;
   for (i = 0; i < m->mdec_count; i++)
   {
      if (     m->mdec[i].type   == type
            && m->mdec[i].member == member
            && m->mdec[i].dec    == dec)
      {
         *found = 1;
         return m->mdec[i].value;
      }
   }
   *found = 0;
   return 0;
}

/* Strip arrays from a type id. */
static u32 sl_strip_arrays(const struct sl_module *m, u32 type)
{
   while (     m->ids[type].op == SL_OP_TYPE_ARRAY
            || m->ids[type].op == SL_OP_TYPE_RUNTIME_ARRAY)
      type = sl_operand(m, type, 1);
   return type;
}

/* Length of an OpTypeArray: its length constant's low word. */
static u32 sl_array_length(const struct sl_module *m, u32 type)
{
   u32 len_id;
   if (m->ids[type].op == SL_OP_TYPE_RUNTIME_ARRAY)
      return 0;
   len_id = sl_operand(m, type, 2);
   return sl_operand(m, len_id, 2);
}

static int sl_interface_has(const struct sl_module *m, u32 id)
{
   /* OpEntryPoint: model, id, name string, interface ids. */
   const u32 *o = &m->w[m->entry_at + 1];
   u32 len      = m->entry_len - 1;
   u32 k        = 2;
   /* Skip the NUL-terminated name. */
   while (k < len)
   {
      u32 word = o[k++];
      if (!(word & 0xff000000u))
         break;
   }
   for (; k < len; k++)
      if (o[k] == id)
         return 1;
   return 0;
}

static int sl_struct_size(const struct sl_module *m, u32 st, u32 *size);

/* SPIRV-Cross get_declared_struct_member_size. */
static int sl_member_size(const struct sl_module *m, u32 st, u32 index,
      u32 *size)
{
   u32 member_count = (m->w[m->ids[st].at] >> 16) - 2;
   u32 t;
   u32 op;
   int found;

   if (index >= member_count)
      return sl_fail(m, "struct member out of range");
   t  = sl_operand(m, st, 1 + index);
   op = m->ids[t].op;

   if (op == SL_OP_TYPE_ARRAY || op == SL_OP_TYPE_RUNTIME_ARRAY)
   {
      if (!m->ids[t].array_stride)
         return sl_fail(m, "array member without ArrayStride");
      *size = m->ids[t].array_stride * sl_array_length(m, t);
      return 1;
   }
   if (op == SL_OP_TYPE_STRUCT)
      return sl_struct_size(m, t, size);
   if (op == SL_OP_TYPE_INT || op == SL_OP_TYPE_FLOAT)
   {
      *size = sl_operand(m, t, 1) / 8;
      return 1;
   }
   if (op == SL_OP_TYPE_VECTOR)
   {
      u32 comp = sl_operand(m, t, 1);
      *size    = sl_operand(m, comp, 1) / 8 * sl_operand(m, t, 2);
      return 1;
   }
   if (op == SL_OP_TYPE_MATRIX)
   {
      u32 columns = sl_operand(m, t, 2);
      u32 col     = sl_operand(m, t, 1);
      u32 rows    = sl_operand(m, col, 2);
      u32 stride  = sl_member_dec(m, st, index, SL_DEC_MATRIX_STRIDE, &found);
      if (!found)
         return sl_fail(m, "matrix member without MatrixStride");
      sl_member_dec(m, st, index, SL_DEC_ROW_MAJOR, &found);
      if (found)
      {
         *size = stride * rows;
         return 1;
      }
      sl_member_dec(m, st, index, SL_DEC_COL_MAJOR, &found);
      if (found)
      {
         *size = stride * columns;
         return 1;
      }
      return sl_fail(m, "matrix member without RowMajor/ColMajor");
   }
   return sl_fail(m, "member with opaque size");
}

/* SPIRV-Cross get_declared_struct_size: last member's offset + size. */
static int sl_struct_size(const struct sl_module *m, u32 st, u32 *size)
{
   u32 member_count;
   u32 offset;
   u32 msize;
   int found;

   if (m->ids[st].op != SL_OP_TYPE_STRUCT)
      return sl_fail(m, "push constant block is not a struct");
   member_count = (m->w[m->ids[st].at] >> 16) - 2;
   if (!member_count)
      return sl_fail(m, "empty struct");
   offset = sl_member_dec(m, st, member_count - 1, SL_DEC_OFFSET, &found);
   if (!found)
      return sl_fail(m, "struct member without Offset");
   if (!sl_member_size(m, st, member_count - 1, &msize))
      return 0;
   *size = offset + msize;
   return 1;
}

static int sl_reflect(const struct sl_module *m, struct sl_layout *out)
{
   u32 id;
   int have_push = 0;
   /* Execution model of the first entry point. */
   u32 exec      = m->w[m->entry_at + 1];

   memset(out, 0, sizeof(*out));

   for (id = 1; id < m->bound; id++)
   {
      const struct sl_id *v = &m->ids[id];
      u32 storage;
      u32 ptr;
      u32 inner;
      u32 inner_op;
      u32 img        = 0;
      u32 dim        = 0xffffffffu;
      u32 sampled    = 0;
      int fp         = 0;
      struct sl_set_layout *set;
      u32 binding;
      u32 bit;

      if (v->op == SL_OP_SPEC_CONSTANT_TRUE
            || v->op == SL_OP_SPEC_CONSTANT_FALSE
            || v->op == SL_OP_SPEC_CONSTANT
            || v->op == SL_OP_SPEC_CONSTANT_COMPOSITE)
      {
         if (v->flags & SL_F_SPEC_ID)
         {
            if (v->spec_id >= VULKAN_NUM_SPEC_CONSTANTS)
               return sl_fail(m, "constant_id past VULKAN_NUM_SPEC_CONSTANTS");
            out->spec_constant_mask |= 1u << v->spec_id;
         }
         continue;
      }

      if (v->op != SL_OP_VARIABLE)
         continue;

      storage = sl_operand(m, id, 2);
      ptr     = sl_operand(m, id, 0);
      if (storage == SL_SC_FUNCTION || m->ids[ptr].op != SL_OP_TYPE_POINTER)
         continue;
      inner    = sl_strip_arrays(m, sl_operand(m, ptr, 2));
      inner_op = m->ids[inner].op;

      /* Builtin variable, or a block with a builtin member. */
      if ((v->flags & SL_F_BUILTIN) || (m->ids[inner].flags & SL_F_MEMBER_BUILTIN))
         continue;

      if (inner_op == SL_OP_TYPE_SAMPLED_IMAGE)
         img = sl_operand(m, inner, 1);
      else if (inner_op == SL_OP_TYPE_IMAGE)
         img = inner;
      if (img)
      {
         u32 st  = sl_operand(m, img, 1);
         dim     = sl_operand(m, img, 2);
         sampled = sl_operand(m, img, 6);
         fp      = m->ids[st].op == SL_OP_TYPE_FLOAT;
      }

      if (storage == SL_SC_INPUT && sl_interface_has(m, id))
      {
         /* A vertex shader's inputs are the pipeline's attributes. */
         if (v->location >= (exec == SL_EXEC_VERTEX
                  ? (u32)VULKAN_NUM_VERTEX_ATTRIBS : (u32)SL_MAX_LOCATIONS))
            return sl_fail(m, "input location past VULKAN_NUM_VERTEX_ATTRIBS");
         out->input_mask |= 1u << v->location;
         continue;
      }
      if (storage == SL_SC_OUTPUT && sl_interface_has(m, id))
      {
         /* A fragment shader's outputs are the render targets. */
         if (v->location >= (exec == SL_EXEC_FRAGMENT
                  ? (u32)VULKAN_NUM_ATTACHMENTS : (u32)SL_MAX_LOCATIONS))
            return sl_fail(m, "output location past VULKAN_NUM_ATTACHMENTS");
         out->output_mask |= 1u << v->location;
         continue;
      }
      if (storage == SL_SC_PUSH_CONSTANT)
      {
         /* One push block; its whole declared size. */
         if (!have_push)
         {
            if (!sl_struct_size(m, sl_operand(m, ptr, 2), &out->push_constant_size))
               return 0;
            if (out->push_constant_size > VULKAN_PUSH_CONSTANT_SIZE)
               return sl_fail(m, "push constant block past VULKAN_PUSH_CONSTANT_SIZE");
            have_push = 1;
         }
         continue;
      }

      if (     storage != SL_SC_UNIFORM_CONSTANT
            && storage != SL_SC_UNIFORM
            && storage != SL_SC_STORAGE_BUFFER)
         continue;

      if (v->set >= SL_NUM_SETS)
         return sl_fail(m, "descriptor set past VULKAN_NUM_DESCRIPTOR_SETS");
      if (v->binding >= VULKAN_NUM_BINDINGS)
         return sl_fail(m, "binding past VULKAN_NUM_BINDINGS");
      set     = &out->sets[v->set];
      binding = v->binding;
      bit     = 1u << binding;

      if (storage == SL_SC_UNIFORM_CONSTANT && img && dim == SL_DIM_SUBPASS)
      {
         set->input_attachment_mask |= bit;
         if (fp)
            set->fp_mask |= bit;
      }
      else if (storage == SL_SC_UNIFORM && (m->ids[inner].flags & SL_F_BLOCK))
         set->uniform_buffer_mask |= bit;
      else if (storage == SL_SC_UNIFORM && (m->ids[inner].flags & SL_F_BUFFER_BLOCK))
         set->storage_buffer_mask |= bit;
      else if (storage == SL_SC_STORAGE_BUFFER)
         set->storage_buffer_mask |= bit;
      else if (storage == SL_SC_UNIFORM_CONSTANT && inner_op == SL_OP_TYPE_IMAGE
            && sampled == 2)
      {
         set->storage_image_mask |= bit;
         if (fp)
            set->fp_mask |= bit;
      }
      else if (storage == SL_SC_UNIFORM_CONSTANT && inner_op == SL_OP_TYPE_IMAGE
            && sampled == 1)
      {
         if (fp)
            set->fp_mask |= bit;
         if (dim == SL_DIM_BUFFER)
            set->sampled_buffer_mask |= bit;
         else
            set->separate_image_mask |= bit;
      }
      else if (storage == SL_SC_UNIFORM_CONSTANT && inner_op == SL_OP_TYPE_SAMPLER)
         set->sampler_mask |= bit;
      else if (storage == SL_SC_UNIFORM_CONSTANT
            && inner_op == SL_OP_TYPE_SAMPLED_IMAGE)
      {
         if (dim == SL_DIM_BUFFER)
            set->sampled_buffer_mask |= bit;
         else
            set->sampled_image_mask |= bit;
         if (fp)
            set->fp_mask |= bit;
      }
   }
   return 1;
}

/* ---- debug instructions ---- */

static int sl_is_debug_op(u32 op)
{
   switch (op)
   {
      case SL_OP_SOURCE_CONTINUED:
      case SL_OP_SOURCE:
      case SL_OP_SOURCE_EXTENSION:
      case SL_OP_NAME:
      case SL_OP_MEMBER_NAME:
      case SL_OP_STRING:
      case SL_OP_LINE:
      case SL_OP_NO_LINE:
      case SL_OP_MODULE_PROCESSED:
         return 1;
      default:
         break;
   }
   return 0;
}

/* Drops debug instructions in place; returns the new word count. Only
 * called on a module sl_parse accepted. */
static u32 sl_strip(u32 *w, u32 n)
{
   u32 i   = 5;
   u32 out = 5;
   while (i < n)
   {
      u32 wc = w[i] >> 16;
      if (!sl_is_debug_op(w[i] & 0xffffu))
      {
         memmove(&w[out], &w[i], wc * sizeof(u32));
         out += wc;
      }
      i += wc;
   }
   return out;
}

static int sl_has_debug(const struct sl_module *m)
{
   u32 i;
   for (i = 5; i < m->n; i += m->w[i] >> 16)
      if (sl_is_debug_op(m->w[i] & 0xffffu))
         return 1;
   return 0;
}

/* Writes words as glslc -mfmt=c does: four to a line. */
static int sl_write_inc(const char *path, const u32 *w, u32 n)
{
   FILE *f = fopen(path, "wb");
   u32 i;
   if (!f)
      return 0;
   fputc('{', f);
   for (i = 0; i < n; i++)
   {
      fprintf(f, "0x%08x", w[i]);
      if (i + 1 < n)
         fputs((i & 3) == 3 ? ",\n" : ",", f);
   }
   fputs("}\n", f);
   return !fclose(f);
}

/* The renderer's hasher_init + hasher_data. */
static u64 sl_module_hash(const struct sl_module *m)
{
   u64 h = 0xcbf29ce484222325ull;
   u32 i;
   for (i = 0; i < m->n; i++)
      h = (h * 0x100000001b3ull) ^ m->w[i];
   return h;
}

/* ---- output ---- */

static void sl_u64(char *buf, u64 v)
{
   if (v >> 32)
      sprintf(buf, "0x%08x%08xull", (u32)(v >> 32), (u32)v);
   else
      sprintf(buf, "0x%xu", (u32)v);
}

/* Appends to *dst; returns the new end. */
static char *sl_emit(char *dst, const struct sl_layout *l, u64 hash,
      const char *src)
{
   unsigned s;
   const char *base = strrchr(src, '/');
   base = base ? base + 1 : src;

   dst += sprintf(dst,
      "/* %s: written by tools/spirv_layout, do not edit.\n"
      " * ShaderModuleInfo: module_hash, then ResourceLayout: input_mask,\n"
      " * output_mask, push_constant_size, spec_constant_mask, then per\n"
      " * set: sampled_image, storage_image, uniform_buffer, storage_buffer,\n"
      " * sampled_buffer, input_attachment, sampler, separate_image, fp,\n"
      " * immutable_sampler masks and immutable_samplers. */\n"
      "{ 0x%08x%08xull,\n"
      "{ 0x%xu, 0x%xu, %uu, 0x%xu, {\n",
      base, (u32)(hash >> 32), (u32)hash,
      l->input_mask, l->output_mask, l->push_constant_size,
      l->spec_constant_mask);
   for (s = 0; s < SL_NUM_SETS; s++)
   {
      const struct sl_set_layout *t = &l->sets[s];
      char imm[32];
      sl_u64(imm, t->immutable_samplers);
      dst += sprintf(dst,
         "   { 0x%xu, 0x%xu, 0x%xu, 0x%xu, 0x%xu, 0x%xu, 0x%xu, 0x%xu, "
         "0x%xu, 0x%xu, %s }%s\n",
         t->sampled_image_mask, t->storage_image_mask,
         t->uniform_buffer_mask, t->storage_buffer_mask,
         t->sampled_buffer_mask, t->input_attachment_mask,
         t->sampler_mask, t->separate_image_mask, t->fp_mask,
         t->immutable_sampler_mask, imm,
         s + 1 < SL_NUM_SETS ? "," : "");
   }
   dst += sprintf(dst, "} } }\n");
   return dst;
}

static void sl_dump(const struct sl_layout *l, u64 hash)
{
   unsigned s;
   printf("hash=%08x%08x ", (u32)(hash >> 32), (u32)hash);
   printf("in=%x out=%x push=%u spec=%x", l->input_mask, l->output_mask,
         l->push_constant_size, l->spec_constant_mask);
   for (s = 0; s < SL_NUM_SETS; s++)
   {
      const struct sl_set_layout *t = &l->sets[s];
      printf(" s%u=%x,%x,%x,%x,%x,%x,%x,%x,%x,%x,%x:%x", s,
            t->sampled_image_mask, t->storage_image_mask,
            t->uniform_buffer_mask, t->storage_buffer_mask,
            t->sampled_buffer_mask, t->input_attachment_mask,
            t->sampler_mask, t->separate_image_mask, t->fp_mask,
            t->immutable_sampler_mask,
            (u32)(t->immutable_samplers >> 32), (u32)t->immutable_samplers);
   }
   printf("\n");
}

static int sl_usage(void)
{
   fprintf(stderr,
         "usage: spirv_layout --strip <in.inc>\n"
         "       spirv_layout <in.inc> <out.info.inc>\n"
         "       spirv_layout --check <in.inc> <info.inc>\n"
         "       spirv_layout --dump <in.inc>\n");
   return 2;
}

int main(int argc, char **argv)
{
   struct sl_module m;
   struct sl_layout l;
   const char *mode = "write";
   const char *in;
   const char *out = NULL;
   char text[4096];
   int ret = 1;

   if (argc == 4 && !strcmp(argv[1], "--check"))
   {
      mode = "check";
      in   = argv[2];
      out  = argv[3];
   }
   else if (argc == 3 && !strcmp(argv[1], "--strip"))
   {
      mode = "strip";
      in   = argv[2];
   }
   else if (argc == 3 && !strcmp(argv[1], "--dump"))
   {
      mode = "dump";
      in   = argv[2];
   }
   else if (argc == 3)
   {
      in  = argv[1];
      out = argv[2];
   }
   else
      return sl_usage();

   memset(&m, 0, sizeof(m));
   m.path = in;
   m.w    = sl_read_inc(in, &m.n);
   if (!m.w)
   {
      fprintf(stderr, "spirv_layout: cannot read %s\n", in);
      return 1;
   }
   if (!sl_parse(&m))
      goto done;

   if (!strcmp(mode, "strip"))
   {
      u32 n = sl_strip((u32*)m.w, m.n);
      if (sl_write_inc(in, m.w, n))
         ret = 0;
      else
         fprintf(stderr, "spirv_layout: cannot write %s\n", in);
      goto done;
   }

   if (!strcmp(mode, "check") && sl_has_debug(&m))
   {
      sl_fail(&m, "has debug instructions; run rebuild_shaders.sh");
      goto done;
   }

   if (!sl_reflect(&m, &l))
      goto done;

   if (!strcmp(mode, "dump"))
   {
      sl_dump(&l, sl_module_hash(&m));
      ret = 0;
      goto done;
   }

   sl_emit(text, &l, sl_module_hash(&m), in);

   if (!strcmp(mode, "check"))
   {
      FILE *f   = fopen(out, "rb");
      char have[4096];
      size_t n  = 0;
      if (f)
      {
         n = fread(have, 1, sizeof(have) - 1, f);
         fclose(f);
      }
      have[n] = '\0';
      if (!f || strcmp(have, text))
         fprintf(stderr, "spirv_layout: %s is %s; run rebuild_shaders.sh\n",
               out, f ? "stale" : "missing");
      else
         ret = 0;
   }
   else
   {
      FILE *f = fopen(out, "wb");
      if (f && fputs(text, f) >= 0 && !fclose(f))
         ret = 0;
      else
         fprintf(stderr, "spirv_layout: cannot write %s\n", out);
   }

done:
   free((void*)m.w);
   free(m.ids);
   free(m.mdec);
   return ret;
}
