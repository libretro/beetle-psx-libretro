/* spv_deko3d: prepares a SPIR-V module for deko3d's shader compiler.
 *
 * uam (https://github.com/devkitPro/uam) takes OpenGL GLSL, which
 * spirv-cross writes from SPIR-V. OpenGL has neither descriptor sets nor
 * push constants, and deko3d numbers each kind of binding from 0 in every
 * stage: 16 uniform buffers (a compute shader has the first 6 as such),
 * 16 storage buffers, 32 textures, 8 images. This tool takes a module
 * tools/spirv_d3d/spv_lower has been over (specialization constants read
 * from a uniform buffer at set 2, input attachments plain textures) and
 * gives every binding its deko3d slot:
 *
 *   texture                 slot = binding
 *   uniform buffer, set 1   slot = binding (0, 1)
 *   specialization buffer   slot 2
 *   push constants          slot 3, made a uniform buffer
 *   uniform buffer, set 0   slot = binding (4 and up)
 *   storage image           0, 1.. in binding order
 *   storage buffer          0, 1.. in binding order
 *
 * A texture without a sampler (what was an input attachment) becomes one
 * with a sampler, which a fetch does not use: OpenGL has no other kind.
 *
 *   spv_deko3d <in.spv> <out.spv> <out.info>
 *
 * out.info has a line per binding, "bind <kind> <set> <binding> <slot>"
 * (the kinds of rhi/rhi_deko3d_shaders.h; push constants are set 255),
 * the workgroup size, "local x y z", "inputs <mask>", the vertex
 * attributes a vertex shader reads, and "msstore" where the module stores
 * to a multisampled image, which the renderer does not ask of this layer.
 * C89. Build tool only. */

#include "../spirv_d3d/spv_io.h"

#define OP_ENTRY_POINT 15
#define OP_EXECUTION_MODE 16
#define OP_TYPE_IMAGE 25
#define OP_TYPE_SAMPLED_IMAGE 27
#define OP_TYPE_ARRAY 28
#define OP_TYPE_STRUCT 30
#define OP_TYPE_POINTER 32
#define OP_VARIABLE 59
#define OP_LOAD 61
#define OP_DECORATE 71
#define OP_IMAGE 100

#define DEC_BUFFER_BLOCK 3
#define DEC_LOCATION 30
#define DEC_BINDING 33
#define DEC_SET 34

#define SC_UNIFORM_CONSTANT 0
#define SC_INPUT 1
#define SC_UNIFORM 2
#define SC_PUSH_CONSTANT 9
#define SC_STORAGE_BUFFER 12

/* As rhi/rhi_deko3d_shaders.h */
enum
{
   KIND_TEXTURE = 1,
   KIND_IMAGE,
   KIND_UBO,
   KIND_SSBO,
   KIND_PUSH,
   KIND_SPEC
};

#define SLOT_SPEC 2
#define SLOT_PUSH 3
#define MAX_BINDINGS 32

typedef struct id_info
{
   u32 opcode;
   u32 word[4];       /* the first operands after the result id */
   u32 set, binding, location;
   u32 combined;      /* of an image type: the sampled image type made of it */
   int has_binding, has_location, buffer_block;
   int bare;          /* a variable: a texture without a sampler */
} id_info;

typedef struct bound
{
   u32 id, set, binding, slot;
   int kind;
} bound;

int main(int argc, char **argv)
{
   spv_buf in, out;
   id_info *ids;
   bound list[MAX_BINDINGS];
   unsigned num = 0, i, j, images = 0, buffers = 0;
   unsigned long inputs = 0;
   int msstore = 0;
   u32 local[3] = { 1, 1, 1 };
   u32 model = 0, next_id;
   size_t p;
   FILE *f;
   if (argc != 4)
      spv_die("usage: spv_deko3d <in.spv> <out.spv> <out.info>", NULL);
   spv_read(argv[1], &in);
   memset(&out, 0, sizeof(out));
   ids = (id_info *)calloc(in.w[3], sizeof(*ids));
   if (!ids)
      spv_die("out of memory", NULL);

   next_id = in.w[3];
   for (p = 5; p < in.n; p += in.w[p] >> 16)
   {
      const u32 *w = in.w + p;
      const u32 op = w[0] & 0xffff, n = w[0] >> 16;
      if (!n)
         spv_die("malformed module", argv[1]);
      if (op == OP_ENTRY_POINT)
         model = w[1];
      else if (op == OP_EXECUTION_MODE && w[2] == 17)
         memcpy(local, w + 3, sizeof(local));
      else if (op == OP_DECORATE)
      {
         id_info *d = &ids[w[1]];
         if (w[2] == DEC_BINDING)
         {
            d->binding = w[3];
            d->has_binding = 1;
         }
         else if (w[2] == DEC_SET)
            d->set = w[3];
         else if (w[2] == DEC_LOCATION)
         {
            d->location = w[3];
            d->has_location = 1;
         }
         else if (w[2] == DEC_BUFFER_BLOCK)
            d->buffer_block = 1;
      }
      else if (op == OP_TYPE_POINTER || op == OP_TYPE_IMAGE ||
            op == OP_TYPE_SAMPLED_IMAGE || op == OP_TYPE_STRUCT || op == OP_TYPE_ARRAY)
      {
         id_info *d = &ids[w[1]];
         d->opcode = op;
         for (i = 0; i < 4 && i + 2 < n; i++)
            d->word[i] = w[i + 2];
         if (op == OP_TYPE_IMAGE)
         {
            d->word[3] = w[7];      /* Sampled: 1 a texture, 2 storage */
            if (w[6] && w[7] == 2)
               msstore = 1;
         }
      }
      else if (op == OP_VARIABLE)
      {
         const id_info *ptr = &ids[w[1]];
         const id_info *type = &ids[ptr->word[1]];
         const id_info *d = &ids[w[2]];
         bound *b;
         if (w[3] == SC_INPUT && model == 0 && d->has_location)
            inputs |= 1ul << d->location;
         if (w[3] != SC_UNIFORM_CONSTANT && w[3] != SC_UNIFORM &&
               w[3] != SC_PUSH_CONSTANT && w[3] != SC_STORAGE_BUFFER)
            continue;
         if (num == MAX_BINDINGS)
            spv_die("too many bindings", argv[1]);
         b = &list[num++];
         b->id = w[2];
         b->set = d->set;
         b->binding = d->binding;
         b->slot = d->binding;
         if (w[3] == SC_PUSH_CONSTANT)
         {
            b->kind = KIND_PUSH;
            b->set = 255;
            b->slot = SLOT_PUSH;
         }
         else if (w[3] == SC_STORAGE_BUFFER || type->buffer_block)
            b->kind = KIND_SSBO;
         else if (w[3] == SC_UNIFORM)
         {
            b->kind = d->set == 2 ? KIND_SPEC : KIND_UBO;
            if (d->set == 2)
               b->slot = SLOT_SPEC;
            else if (d->set == 1 ? d->binding > 1 : d->binding < 4)
               spv_die("no slot for a uniform buffer", argv[1]);
            if (b->slot > 15 || (model == 5 && b->slot > 5))
               spv_die("a uniform buffer's slot is too high", argv[1]);
         }
         else if (type->opcode == OP_TYPE_SAMPLED_IMAGE)
            b->kind = KIND_TEXTURE;
         else if (type->opcode == OP_TYPE_IMAGE && type->word[3] != 2)
         {
            b->kind = KIND_TEXTURE;
            ids[w[2]].bare = 1;
            if (!ids[ptr->word[1]].combined)
               ids[ptr->word[1]].combined = next_id++;
         }
         else if (type->opcode == OP_TYPE_IMAGE)
            b->kind = KIND_IMAGE;
         else
            spv_die("a binding of an unknown kind", argv[1]);
         if (b->kind != KIND_PUSH && !d->has_binding)
            spv_die("a variable without a binding", argv[1]);
      }
   }
   /* (by set and binding, so that images and buffers are numbered so) */
   for (i = 0; i < num; i++)
      for (j = i + 1; j < num; j++)
         if (list[j].set * 256 + list[j].binding < list[i].set * 256 + list[i].binding)
         {
            const bound t = list[i];
            list[i] = list[j];
            list[j] = t;
         }
   for (i = 0; i < num; i++)
      if (list[i].kind == KIND_IMAGE)
         list[i].slot = images++;
      else if (list[i].kind == KIND_SSBO)
         list[i].slot = buffers++;
   if (images > 8 || buffers > 16)
      spv_die("too many images or storage buffers", argv[1]);

   spv_push_n(&out, in.w, 5);
   for (p = 5; p < in.n; p += in.w[p] >> 16)
   {
      u32 *w = in.w + p;
      const u32 op = w[0] & 0xffff, n = w[0] >> 16;
      if (op == OP_DECORATE && (w[2] == DEC_BINDING || w[2] == DEC_SET))
         continue;
      /* Decorations come before the first type: the new ones go in front
       * of the first of any kind. */
      if (op == OP_DECORATE && num)
      {
         for (i = 0; i < num; i++)
         {
            u32 d[4];
            d[0] = (4u << 16) | OP_DECORATE;
            d[1] = list[i].id;
            d[2] = DEC_BINDING;
            d[3] = list[i].slot;
            spv_push_n(&out, d, 4);
            d[2] = DEC_SET;
            d[3] = 0;
            spv_push_n(&out, d, 4);
         }
         break;
      }
      spv_push_n(&out, w, n);
   }
   for (; p < in.n; p += in.w[p] >> 16)
   {
      u32 *w = in.w + p;
      const u32 op = w[0] & 0xffff, n = w[0] >> 16;
      if (op == OP_DECORATE && (w[2] == DEC_BINDING || w[2] == DEC_SET))
         continue;
      if (op == OP_TYPE_POINTER && w[2] == SC_PUSH_CONSTANT)
         w[2] = SC_UNIFORM;
      else if (op == OP_VARIABLE && w[3] == SC_PUSH_CONSTANT)
         w[3] = SC_UNIFORM;
      else if (op == OP_TYPE_POINTER && w[2] == SC_UNIFORM_CONSTANT && ids[w[3]].combined)
         w[3] = ids[w[3]].combined;
      else if (op == OP_LOAD && ids[w[3]].bare)
      {
         u32 im[4];
         im[0] = (4u << 16) | OP_IMAGE;
         im[1] = w[1];
         im[2] = w[2];
         im[3] = next_id++;
         w[1] = ids[w[1]].combined;
         w[2] = im[3];
         spv_push_n(&out, w, n);
         spv_push_n(&out, im, 4);
         continue;
      }
      spv_push_n(&out, w, n);
      if (op == OP_TYPE_IMAGE && ids[w[1]].combined)
      {
         spv_push(&out, (3u << 16) | OP_TYPE_SAMPLED_IMAGE);
         spv_push(&out, ids[w[1]].combined);
         spv_push(&out, w[1]);
      }
   }
   out.w[3] = next_id;
   spv_write(argv[2], out.w, out.n);

   f = fopen(argv[3], "w");
   if (!f)
      spv_die("cannot write", argv[3]);
   for (i = 0; i < num; i++)
      fprintf(f, "bind %d %u %u %u\n", list[i].kind, list[i].set, list[i].binding, list[i].slot);
   fprintf(f, "local %u %u %u\ninputs %lu\n", local[0], local[1], local[2], inputs);
   if (msstore)
      fputs("msstore\n", f);
   fclose(f);
   return 0;
}
