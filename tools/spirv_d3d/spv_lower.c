/* spv_lower: rewrites a SPIR-V module so that D3D can run it.
 *
 * D3D has no specialization constants and no NumWorkgroups system
 * value. Both are read instead from one constant buffer the renderer
 * binds at descriptor set 2, binding 0 (D3D11 b12, D3D12 space 2 b0):
 *
 *   struct { uvec4 spec[8]; uvec4 num_workgroups; }
 *
 * spec[k >> 2][k & 3] holds the bits of the constant with SpecId k (a
 * bool is 0 or 1), num_workgroups.xyz the Dispatch() counts. Every
 * OpSpecConstant* becomes a load at the top of the entry point, and
 * every OpSpecConstantOp the instruction it stands for. The module must
 * have its entry point inlined first (spirv-opt --merge-return
 * --inline-entry-points-exhaustive --eliminate-dead-functions), so that
 * every use is in that one function.
 *
 * D3D has no input attachments either. A subpass input becomes a plain
 * texture and its subpassLoad a texel fetch at the fragment's position:
 * the renderer binds there a texture holding what the attachment held
 * before the draw.
 *
 * The optimiser run on the lowered module (spirv-opt -O) may rewrite
 * float arithmetic that is not marked NoContraction: a division by a
 * constant becomes a multiplication by its reciprocal, a*c + b*c becomes
 * (a + b)*c. Each rounds differently from what the Vulkan renderer's own
 * module computes, and a colour that sits on a rounding boundary then
 * comes out one step away (seen: the bilinear filter). So the sums,
 * products and quotients are all marked NoContraction here, and --loosen
 * takes the mark off again after the optimiser, leaving it only where
 * the shader had it (those results are given a name to tell them by).
 *
 *   spv_lower <in.spv|in.inc> <out.spv> <out.spec>
 *   spv_lower --binary <in.inc> <out.spv>      only convert
 *   spv_lower --loosen <in.spv> <out.spv>      after the optimiser
 *
 * out.spec lists "id default" per constant, in hex, for the renderer's
 * defaults. C89. Build tool only. */

#include "spv_io.h"

#define OP_NAME 5
#define OP_EXT_INST_IMPORT 11
#define OP_CAPABILITY 17
#define OP_TYPE_VOID 19
#define OP_TYPE_IMAGE 25
#define OP_IMAGE_FETCH 95
#define OP_IMAGE_READ 98
#define OP_CONVERT_F_TO_S 110
#define OP_IADD 128
#define OP_ENTRY_POINT 15
#define OP_TYPE_BOOL 20
#define OP_TYPE_INT 21
#define OP_TYPE_FLOAT 22
#define OP_TYPE_VECTOR 23
#define OP_TYPE_ARRAY 28
#define OP_TYPE_RUNTIME_ARRAY 29
#define OP_TYPE_STRUCT 30
#define OP_TYPE_POINTER 32
#define OP_CONSTANT 43
#define OP_SPEC_CONSTANT_TRUE 48
#define OP_SPEC_CONSTANT_FALSE 49
#define OP_SPEC_CONSTANT 50
#define OP_SPEC_CONSTANT_COMPOSITE 51
#define OP_SPEC_CONSTANT_OP 52
#define OP_FUNCTION 54
#define OP_VARIABLE 59
#define OP_LOAD 61
#define OP_STORE 62
#define OP_ACCESS_CHAIN 65
#define OP_IN_BOUNDS_ACCESS_CHAIN 66
#define OP_DECORATE 71
#define OP_MEMBER_DECORATE 72
#define OP_VECTOR_SHUFFLE 79
#define OP_COMPOSITE_CONSTRUCT 80
#define OP_BITCAST 124
#define OP_INOTEQUAL 171
#define OP_LABEL 248

#define DEC_BLOCK 2
#define DEC_ARRAY_STRIDE 6
#define DEC_BUILTIN 11
#define DEC_SPEC_ID 1
#define DEC_BINDING 33
#define DEC_DESCRIPTOR_SET 34
#define DEC_OFFSET 35
#define BUILTIN_NUM_WORKGROUPS 24
#define BUILTIN_FRAG_COORD 15
#define DEC_INPUT_ATTACHMENT_INDEX 43
#define DEC_NO_CONTRACTION 42
#define OP_FNEGATE 127
#define OP_FADD 129
#define OP_FSUB 131
#define OP_FMUL 133
#define OP_FDIV 136
#define OP_FREM 140
#define OP_FMOD 141
#define OP_VECTOR_TIMES_SCALAR 142
/* The name given to a result the shader itself declared precise. */
#define PRECISE_NAME "bpsx.precise"
#define CAP_INPUT_ATTACHMENT 40
#define DIM_2D 1
#define DIM_SUBPASS_DATA 6

#define SC_UNIFORM 2
#define SC_INPUT 1
#define SC_PRIVATE 6

#define MAX_SPEC 32

static u32 *W;
static size_t NW;
static u32 bound;
static u32 spec_ids[65536];
static unsigned char is_spec[65536];

static u32 op_of(size_t i) { return W[i] & 0xffffu; }
static u32 wc_of(size_t i) { return W[i] >> 16; }

static u32 new_id(void) { return bound++; }

/* Finds a type instruction by its words after the result id. */
static u32 find_type(u32 opcode, const u32 *ops, unsigned nops)
{
   size_t i;
   for (i = 5; i < NW; i += wc_of(i))
   {
      if (op_of(i) == OP_FUNCTION)
         break;
      if (op_of(i) == opcode && wc_of(i) == 2 + nops &&
            (!nops || !memcmp(&W[i + 2], ops, nops * sizeof(u32))))
         return W[i + 1];
   }
   return 0;
}

static size_t find_def(u32 id)
{
   size_t i;
   for (i = 5; i < NW; i += wc_of(i))
   {
      u32 op = op_of(i);
      if (op == OP_FUNCTION)
         break;
      if ((op >= OP_TYPE_BOOL && op <= 39) && W[i + 1] == id)
         return i;
      if (op >= OP_CONSTANT && op <= OP_SPEC_CONSTANT_OP && W[i + 2] == id)
         return i;
      if (op == OP_VARIABLE && W[i + 2] == id)
         return i;
   }
   return 0;
}

/* A type of the module, or a new one in @add. */
static u32 need_type(spv_buf *add, u32 opcode, const u32 *ops, unsigned nops)
{
   u32 id = find_type(opcode, ops, nops);
   if (!id)
   {
      id = new_id();
      spv_push(add, ((2 + nops) << 16) | opcode);
      spv_push(add, id);
      spv_push_n(add, ops, nops);
   }
   return id;
}

/* Subpass inputs into textures read at the fragment's position. */
static void lower_subpass(void)
{
   static unsigned char is_sp[65536];   /* loaded subpass image: 1, 2 multisampled */
   u32 sp_ty[4], sp_to[4], sp_ms[4];
   unsigned nsp = 0, k;
   u32 frag_coord = 0, new_frag_coord = 0;
   u32 t_float, t_v4, t_v2, t_int, t_iv2, p_in_v4, c_zero = 0;
   u32 ops[7];
   spv_buf out, add;
   size_t i;
   int globals_done = 0, decos_done = 0;

   for (i = 5; i < NW; i += wc_of(i))
   {
      if (!wc_of(i))
         return;
      if (op_of(i) == OP_TYPE_IMAGE && W[i + 3] == DIM_SUBPASS_DATA && nsp < 4)
      {
         sp_ty[nsp] = W[i + 1];
         sp_ms[nsp] = W[i + 6];
         nsp++;
      }
      if (op_of(i) == OP_DECORATE && W[i + 2] == DEC_BUILTIN && W[i + 3] == BUILTIN_FRAG_COORD)
         frag_coord = W[i + 1];
   }
   if (!nsp)
      return;
   memset(is_sp, 0, sizeof(is_sp));
   memset(&out, 0, sizeof(out));
   memset(&add, 0, sizeof(add));

   /* The texture type each becomes: one the module has, or itself. */
   for (k = 0; k < nsp; k++)
   {
      size_t d = find_def(sp_ty[k]);
      ops[0] = W[d + 2]; ops[1] = DIM_2D; ops[2] = W[d + 4]; ops[3] = 0;
      ops[4] = W[d + 6]; ops[5] = 1; ops[6] = 0;
      sp_to[k] = find_type(OP_TYPE_IMAGE, ops, 7);
      if (!sp_to[k])
         sp_to[k] = sp_ty[k];
   }
   ops[0] = 32;
   t_float = need_type(&add, OP_TYPE_FLOAT, ops, 1);
   ops[0] = t_float; ops[1] = 4;
   t_v4 = need_type(&add, OP_TYPE_VECTOR, ops, 2);
   ops[1] = 2;
   t_v2 = need_type(&add, OP_TYPE_VECTOR, ops, 2);
   ops[0] = 32; ops[1] = 1;
   t_int = need_type(&add, OP_TYPE_INT, ops, 2);
   ops[0] = t_int; ops[1] = 2;
   t_iv2 = need_type(&add, OP_TYPE_VECTOR, ops, 2);
   ops[0] = SC_INPUT; ops[1] = t_v4;
   p_in_v4 = need_type(&add, OP_TYPE_POINTER, ops, 2);
   for (i = 5; i < NW && op_of(i) != OP_FUNCTION; i += wc_of(i))
      if (op_of(i) == OP_CONSTANT && wc_of(i) == 4 && W[i + 1] == t_int && !W[i + 3])
         c_zero = W[i + 2];
   if (!c_zero)
   {
      c_zero = new_id();
      spv_push(&add, (4u << 16) | OP_CONSTANT);
      spv_push(&add, t_int);
      spv_push(&add, c_zero);
      spv_push(&add, 0);
   }
   if (!frag_coord)
   {
      frag_coord = new_frag_coord = new_id();
      spv_push(&add, (4u << 16) | OP_VARIABLE);
      spv_push(&add, p_in_v4);
      spv_push(&add, frag_coord);
      spv_push(&add, SC_INPUT);
   }

   spv_push_n(&out, W, 5);
   for (i = 5; i < NW; i += wc_of(i))
   {
      u32 op = op_of(i), wc = wc_of(i);
      if (op == OP_CAPABILITY && W[i + 1] == CAP_INPUT_ATTACHMENT)
         continue;
      if (op == OP_DECORATE && W[i + 2] == DEC_INPUT_ATTACHMENT_INDEX)
         continue;
      if (op == OP_ENTRY_POINT && new_frag_coord)
      {
         spv_push(&out, ((wc + 1) << 16) | op);
         spv_push_n(&out, &W[i + 1], wc - 1);
         spv_push(&out, new_frag_coord);
         continue;
      }
      /* (annotations end where the types begin) */
      if (!decos_done && op >= OP_TYPE_VOID && op != OP_DECORATE && op != OP_MEMBER_DECORATE &&
            op != 73 && op != 74 && op != 75)
      {
         decos_done = 1;
         if (new_frag_coord)
         {
            spv_push(&out, (4u << 16) | OP_DECORATE);
            spv_push(&out, new_frag_coord);
            spv_push(&out, DEC_BUILTIN);
            spv_push(&out, BUILTIN_FRAG_COORD);
         }
      }
      if (op == OP_FUNCTION && !globals_done)
      {
         globals_done = 1;
         spv_push_n(&out, add.w, add.n);
      }
      for (k = 0; k < nsp; k++)
      {
         if (op == OP_NAME && W[i + 1] == sp_ty[k] && sp_to[k] != sp_ty[k])
            break;
         if (op == OP_TYPE_IMAGE && W[i + 1] == sp_ty[k])
         {
            if (sp_to[k] == sp_ty[k])
            {
               spv_push(&out, W[i]);
               spv_push(&out, W[i + 1]);
               spv_push(&out, W[i + 2]);
               spv_push(&out, DIM_2D);
               spv_push(&out, W[i + 4]);
               spv_push(&out, 0);
               spv_push(&out, W[i + 6]);
               spv_push(&out, 1);
               spv_push(&out, 0);
            }
            break;
         }
         if (op == OP_TYPE_POINTER && W[i + 3] == sp_ty[k])
         {
            spv_push(&out, W[i]);
            spv_push(&out, W[i + 1]);
            spv_push(&out, W[i + 2]);
            spv_push(&out, sp_to[k]);
            break;
         }
         if (op == OP_LOAD && W[i + 1] == sp_ty[k])
         {
            is_sp[W[i + 2]] = (unsigned char)(sp_ms[k] ? 2 : 1);
            spv_push(&out, W[i]);
            spv_push(&out, sp_to[k]);
            spv_push_n(&out, &W[i + 2], wc - 2);
            break;
         }
      }
      if (k < nsp)
         continue;
      if (op == OP_IMAGE_READ && is_sp[W[i + 3]])
      {
         u32 pos = new_id(), xy = new_id(), ixy = new_id(), at = new_id();
         int ms = is_sp[W[i + 3]] == 2;
         if (ms && (wc != 7 || W[i + 5] != 0x40u))
            spv_die("multisampled subpass read without a sample", NULL);
         spv_push(&out, (4u << 16) | OP_LOAD);
         spv_push(&out, t_v4); spv_push(&out, pos); spv_push(&out, frag_coord);
         spv_push(&out, (7u << 16) | OP_VECTOR_SHUFFLE);
         spv_push(&out, t_v2); spv_push(&out, xy); spv_push(&out, pos); spv_push(&out, pos);
         spv_push(&out, 0); spv_push(&out, 1);
         spv_push(&out, (4u << 16) | OP_CONVERT_F_TO_S);
         spv_push(&out, t_iv2); spv_push(&out, ixy); spv_push(&out, xy);
         spv_push(&out, (5u << 16) | OP_IADD);
         spv_push(&out, t_iv2); spv_push(&out, at); spv_push(&out, ixy); spv_push(&out, W[i + 4]);
         spv_push(&out, (7u << 16) | OP_IMAGE_FETCH);
         spv_push(&out, W[i + 1]); spv_push(&out, W[i + 2]); spv_push(&out, W[i + 3]);
         spv_push(&out, at);
         spv_push(&out, ms ? 0x40u : 0x2u);
         spv_push(&out, ms ? W[i + 6] : c_zero);
         continue;
      }
      spv_push_n(&out, &W[i], wc);
   }
   out.w[3] = bound;
   W = out.w;
   NW = out.n;
}

int main(int argc, char **argv)
{
   spv_buf in, out, decos, globals, entry, names;
   size_t first_anno = 0;
   size_t i, first_fn = 0, last_anno = 0, entry_insert = 0;
   u32 nw_var = 0, entry_fn = 0;
   u32 t_uint, t_v4, t_v3, t_arr, t_struct, p_struct, p_uint, p_v4, t_bool;
   u32 p_priv_v3 = 0, p_priv_uint = 0, var_cb, c[9];
   unsigned nspec = 0, k;
   int need_cb = 0;
   FILE *sf;

   if (argc == 4 && !strcmp(argv[1], "--binary"))
   {
      spv_read(argv[2], &in);
      spv_write(argv[3], in.w, in.n);
      return 0;
   }
   if (argc == 4 && !strcmp(argv[1], "--loosen"))
   {
      static unsigned char named[65536];
      const size_t len = (sizeof(PRECISE_NAME) + 3) / 4;
      spv_read(argv[2], &in);
      W = in.w;
      NW = in.n;
      memset(&out, 0, sizeof(out));
      for (i = 5; i < NW; i += wc_of(i))
         if (op_of(i) == OP_NAME && wc_of(i) == 2 + len && W[i + 1] < 65536 &&
               !memcmp(&W[i + 2], PRECISE_NAME, sizeof(PRECISE_NAME)))
            named[W[i + 1]] = 1;
      spv_push_n(&out, W, 5);
      for (i = 5; i < NW; i += wc_of(i))
      {
         if (op_of(i) == OP_NAME && W[i + 1] < 65536 && named[W[i + 1]] && wc_of(i) == 2 + len &&
               !memcmp(&W[i + 2], PRECISE_NAME, sizeof(PRECISE_NAME)))
            continue;
         if (op_of(i) == OP_DECORATE && W[i + 2] == DEC_NO_CONTRACTION &&
               !(W[i + 1] < 65536 && named[W[i + 1]]))
            continue;
         spv_push_n(&out, &W[i], wc_of(i));
      }
      spv_write(argv[3], out.w, out.n);
      return 0;
   }
   if (argc != 4)
   {
      fprintf(stderr, "usage: spv_lower <in> <out.spv> <out.spec>\n");
      return 1;
   }
   spv_read(argv[1], &in);
   W = in.w;
   NW = in.n;
   bound = W[3];
   if (bound > 65536 - 64)
      spv_die("id bound too large", argv[1]);
   lower_subpass();
   memset(is_spec, 0, sizeof(is_spec));
   memset(spec_ids, 0xff, sizeof(spec_ids));
   memset(&out, 0, sizeof(out));
   memset(&decos, 0, sizeof(decos));
   memset(&globals, 0, sizeof(globals));
   memset(&entry, 0, sizeof(entry));
   memset(&names, 0, sizeof(names));

   /* Survey. */
   for (i = 5; i < NW; i += wc_of(i))
   {
      u32 op = op_of(i);
      if (!wc_of(i))
         spv_die("bad instruction", argv[1]);
      if (op == OP_ENTRY_POINT)
         entry_fn = W[i + 2];
      if (op == OP_DECORATE && W[i + 2] == DEC_SPEC_ID)
         spec_ids[W[i + 1]] = W[i + 3];
      if (op == OP_DECORATE && W[i + 2] == DEC_BUILTIN &&
            W[i + 3] == BUILTIN_NUM_WORKGROUPS)
         nw_var = W[i + 1];
      if ((op == OP_DECORATE || op == OP_MEMBER_DECORATE) && !first_anno)
         first_anno = i;
      if (op == OP_DECORATE || op == OP_MEMBER_DECORATE)
         last_anno = i + wc_of(i);
      if (op >= OP_SPEC_CONSTANT_TRUE && op <= OP_SPEC_CONSTANT_OP)
      {
         is_spec[W[i + 2]] = 1;
         need_cb = 1;
         if (op != OP_SPEC_CONSTANT_COMPOSITE && op != OP_SPEC_CONSTANT_OP)
         {
            if (spec_ids[W[i + 2]] == 0xffffffffu)
               spv_die("spec constant without SpecId", argv[1]);
            if (spec_ids[W[i + 2]] >= MAX_SPEC)
               spv_die("SpecId past 31", argv[1]);
            nspec++;
         }
      }
      if (op == OP_TYPE_ARRAY && is_spec[W[i + 3]])
         spv_die("array sized by a spec constant", argv[1]);
      if (op == OP_FUNCTION && !first_fn)
         first_fn = i;
   }
   if (nw_var)
      need_cb = 1;
   if (!first_fn || !entry_fn)
      spv_die("no function", argv[1]);

   if (!need_cb)
   {
      spv_write(argv[2], W, NW);
      sf = fopen(argv[3], "w");
      if (sf)
         fclose(sf);
      return 0;
   }

   /* Types and the buffer. */
   {
      u32 ops[3];
      ops[0] = 32; ops[1] = 0;
      t_uint = find_type(OP_TYPE_INT, ops, 2);
      if (!t_uint)
      {
         t_uint = new_id();
         spv_push(&globals, (4u << 16) | OP_TYPE_INT);
         spv_push(&globals, t_uint);
         spv_push(&globals, 32);
         spv_push(&globals, 0);
      }
      t_bool = find_type(OP_TYPE_BOOL, NULL, 0);
      ops[0] = t_uint; ops[1] = 4;
      t_v4 = find_type(OP_TYPE_VECTOR, ops, 2);
      if (!t_v4)
      {
         t_v4 = new_id();
         spv_push(&globals, (4u << 16) | OP_TYPE_VECTOR);
         spv_push(&globals, t_v4);
         spv_push(&globals, t_uint);
         spv_push(&globals, 4);
      }
      ops[1] = 3;
      t_v3 = find_type(OP_TYPE_VECTOR, ops, 2);
      if (!t_v3 && nw_var)
      {
         t_v3 = new_id();
         spv_push(&globals, (4u << 16) | OP_TYPE_VECTOR);
         spv_push(&globals, t_v3);
         spv_push(&globals, t_uint);
         spv_push(&globals, 3);
      }
      for (k = 0; k < 9; k++)
      {
         c[k] = new_id();
         spv_push(&globals, (4u << 16) | OP_CONSTANT);
         spv_push(&globals, t_uint);
         spv_push(&globals, c[k]);
         spv_push(&globals, k);
      }
      t_arr = new_id();
      spv_push(&globals, (4u << 16) | OP_TYPE_ARRAY);
      spv_push(&globals, t_arr);
      spv_push(&globals, t_v4);
      spv_push(&globals, c[8]);
      t_struct = new_id();
      spv_push(&globals, (4u << 16) | OP_TYPE_STRUCT);
      spv_push(&globals, t_struct);
      spv_push(&globals, t_arr);
      spv_push(&globals, t_v4);
      p_struct = new_id();
      spv_push(&globals, (4u << 16) | OP_TYPE_POINTER);
      spv_push(&globals, p_struct);
      spv_push(&globals, SC_UNIFORM);
      spv_push(&globals, t_struct);
      p_uint = new_id();
      spv_push(&globals, (4u << 16) | OP_TYPE_POINTER);
      spv_push(&globals, p_uint);
      spv_push(&globals, SC_UNIFORM);
      spv_push(&globals, t_uint);
      p_v4 = new_id();
      spv_push(&globals, (4u << 16) | OP_TYPE_POINTER);
      spv_push(&globals, p_v4);
      spv_push(&globals, SC_UNIFORM);
      spv_push(&globals, t_v4);
      var_cb = new_id();
      spv_push(&globals, (4u << 16) | OP_VARIABLE);
      spv_push(&globals, p_struct);
      spv_push(&globals, var_cb);
      spv_push(&globals, SC_UNIFORM);
      if (nw_var)
      {
         p_priv_v3 = new_id();
         spv_push(&globals, (4u << 16) | OP_TYPE_POINTER);
         spv_push(&globals, p_priv_v3);
         spv_push(&globals, SC_PRIVATE);
         spv_push(&globals, t_v3);
         p_priv_uint = new_id();
         spv_push(&globals, (4u << 16) | OP_TYPE_POINTER);
         spv_push(&globals, p_priv_uint);
         spv_push(&globals, SC_PRIVATE);
         spv_push(&globals, t_uint);
         spv_push(&globals, (4u << 16) | OP_VARIABLE);
         spv_push(&globals, p_priv_v3);
         spv_push(&globals, nw_var);
         spv_push(&globals, SC_PRIVATE);
      }

      spv_push(&decos, (3u << 16) | OP_DECORATE);
      spv_push(&decos, t_struct);
      spv_push(&decos, DEC_BLOCK);
      spv_push(&decos, (5u << 16) | OP_MEMBER_DECORATE);
      spv_push(&decos, t_struct);
      spv_push(&decos, 0);
      spv_push(&decos, DEC_OFFSET);
      spv_push(&decos, 0);
      spv_push(&decos, (5u << 16) | OP_MEMBER_DECORATE);
      spv_push(&decos, t_struct);
      spv_push(&decos, 1);
      spv_push(&decos, DEC_OFFSET);
      spv_push(&decos, 128);
      spv_push(&decos, (4u << 16) | OP_DECORATE);
      spv_push(&decos, t_arr);
      spv_push(&decos, DEC_ARRAY_STRIDE);
      spv_push(&decos, 16);
      spv_push(&decos, (4u << 16) | OP_DECORATE);
      spv_push(&decos, var_cb);
      spv_push(&decos, DEC_DESCRIPTOR_SET);
      spv_push(&decos, 2);
      spv_push(&decos, (4u << 16) | OP_DECORATE);
      spv_push(&decos, var_cb);
      spv_push(&decos, DEC_BINDING);
      spv_push(&decos, 0);
   }

   /* The float arithmetic the optimiser is to leave as it is (the note
    * at the top): marked, and named where the mark is the shader's. */
   {
      static unsigned char precise[65536];
      for (i = 5; i < NW; i += wc_of(i))
         if (op_of(i) == OP_DECORATE && W[i + 2] == DEC_NO_CONTRACTION && W[i + 1] < 65536)
            precise[W[i + 1]] = 1;
      for (i = first_fn; i < NW; i += wc_of(i))
      {
         u32 op = op_of(i), id;
         if (op != OP_FNEGATE && op != OP_FADD && op != OP_FSUB && op != OP_FMUL &&
               op != OP_FDIV && op != OP_FREM && op != OP_FMOD && op != OP_VECTOR_TIMES_SCALAR)
            continue;
         id = W[i + 2];
         if (id < 65536 && precise[id])
         {
            u32 text[(sizeof(PRECISE_NAME) + 3) / 4];
            memset(text, 0, sizeof(text));
            memcpy(text, PRECISE_NAME, sizeof(PRECISE_NAME));
            spv_push(&names, ((u32)(2 + sizeof(text) / 4) << 16) | OP_NAME);
            spv_push(&names, id);
            spv_push_n(&names, text, sizeof(text) / 4);
            continue;
         }
         spv_push(&decos, (3u << 16) | OP_DECORATE);
         spv_push(&decos, id);
         spv_push(&decos, DEC_NO_CONTRACTION);
      }
   }

   /* The loads and the instructions spec constant ops stand for. */
   sf = fopen(argv[3], "w");
   if (!sf)
      spv_die("cannot write", argv[3]);
   for (i = 5; i < first_fn; i += wc_of(i))
   {
      u32 op = op_of(i), n = wc_of(i);
      if (op == OP_SPEC_CONSTANT || op == OP_SPEC_CONSTANT_TRUE ||
            op == OP_SPEC_CONSTANT_FALSE)
      {
         u32 type = W[i + 1], id = W[i + 2], sid = spec_ids[id];
         u32 def = op == OP_SPEC_CONSTANT ? W[i + 3] :
            (op == OP_SPEC_CONSTANT_TRUE ? 1u : 0u);
         u32 p = new_id(), v;
         size_t td = find_def(type);
         if (op == OP_SPEC_CONSTANT && n != 4)
            spv_die("spec constant wider than 32 bits", argv[1]);
         fprintf(sf, "%u 0x%08x\n", sid, def);
         spv_push(&entry, (7u << 16) | OP_ACCESS_CHAIN);
         spv_push(&entry, p_uint);
         spv_push(&entry, p);
         spv_push(&entry, var_cb);
         spv_push(&entry, c[0]);
         spv_push(&entry, c[sid >> 2]);
         spv_push(&entry, c[sid & 3]);
         if (type == t_uint)
         {
            spv_push(&entry, (4u << 16) | OP_LOAD);
            spv_push(&entry, t_uint);
            spv_push(&entry, id);
            spv_push(&entry, p);
            continue;
         }
         v = new_id();
         spv_push(&entry, (4u << 16) | OP_LOAD);
         spv_push(&entry, t_uint);
         spv_push(&entry, v);
         spv_push(&entry, p);
         if (op_of(td) == OP_TYPE_BOOL)
         {
            spv_push(&entry, (5u << 16) | OP_INOTEQUAL);
            spv_push(&entry, type);
            spv_push(&entry, id);
            spv_push(&entry, v);
            spv_push(&entry, c[0]);
         }
         else
         {
            spv_push(&entry, (4u << 16) | OP_BITCAST);
            spv_push(&entry, type);
            spv_push(&entry, id);
            spv_push(&entry, v);
         }
      }
      else if (op == OP_SPEC_CONSTANT_COMPOSITE)
      {
         spv_push(&entry, (n << 16) | OP_COMPOSITE_CONSTRUCT);
         spv_push_n(&entry, &W[i + 1], n - 1);
      }
      else if (op == OP_SPEC_CONSTANT_OP)
      {
         /* type id opcode operands... -> opcode type id operands... */
         spv_push(&entry, ((n - 1) << 16) | W[i + 3]);
         spv_push(&entry, W[i + 1]);
         spv_push(&entry, W[i + 2]);
         spv_push_n(&entry, &W[i + 4], n - 4);
      }
   }
   fclose(sf);
   (void)t_bool;
   if (nw_var)
   {
      u32 p = new_id(), v4 = new_id(), v3 = new_id();
      spv_push(&entry, (5u << 16) | OP_ACCESS_CHAIN);
      spv_push(&entry, p_v4);
      spv_push(&entry, p);
      spv_push(&entry, var_cb);
      spv_push(&entry, c[1]);
      spv_push(&entry, (4u << 16) | OP_LOAD);
      spv_push(&entry, t_v4);
      spv_push(&entry, v4);
      spv_push(&entry, p);
      spv_push(&entry, (8u << 16) | OP_VECTOR_SHUFFLE);
      spv_push(&entry, t_v3);
      spv_push(&entry, v3);
      spv_push(&entry, v4);
      spv_push(&entry, v4);
      spv_push(&entry, 0);
      spv_push(&entry, 1);
      spv_push(&entry, 2);
      spv_push(&entry, (3u << 16) | OP_STORE);
      spv_push(&entry, nw_var);
      spv_push(&entry, v3);
   }

   /* Where the entry code goes: after the entry function's label and
    * its leading variables. */
   {
      int in_entry = 0, seen_label = 0;
      for (i = first_fn; i < NW; i += wc_of(i))
      {
         u32 op = op_of(i);
         if (op == OP_FUNCTION)
            in_entry = W[i + 2] == entry_fn;
         if (!in_entry)
            continue;
         if (op == OP_LABEL && !seen_label)
         {
            seen_label = 1;
            continue;
         }
         if (seen_label && op != OP_VARIABLE)
         {
            entry_insert = i;
            break;
         }
      }
      if (!entry_insert)
         spv_die("no entry block", argv[1]);
   }
   if (!last_anno)
   {
      /* No annotations: they go before the first type. */
      for (i = 5; i < NW; i += wc_of(i))
         if (op_of(i) >= OP_TYPE_BOOL - 1 && op_of(i) <= 39)
            break;
      last_anno = i;
   }
   if (!first_anno)
      first_anno = last_anno;

   /* Write. */
   spv_push_n(&out, W, 5);
   for (i = 5; i < NW; i += wc_of(i))
   {
      u32 op = op_of(i), n = wc_of(i);
      if (i == first_anno)
         spv_push_n(&out, names.w, names.n);
      if (i == last_anno)
         spv_push_n(&out, decos.w, decos.n);
      if (i == first_fn)
         spv_push_n(&out, globals.w, globals.n);
      if (i == entry_insert)
         spv_push_n(&out, entry.w, entry.n);
      if (op >= OP_SPEC_CONSTANT_TRUE && op <= OP_SPEC_CONSTANT_OP)
         continue;
      if (op == OP_DECORATE && (spec_ids[W[i + 1]] != 0xffffffffu &&
               W[i + 2] == DEC_SPEC_ID))
         continue;
      if (nw_var && op == OP_DECORATE && W[i + 1] == nw_var)
         continue;
      if (nw_var && op == OP_ENTRY_POINT)
      {
         /* Drop the variable from the interface list. */
         u32 j, keep = 0, tmp[256];
         /* Interface ids follow the name string. */
         u32 name_words = 0;
         const char *s = (const char *)&W[i + 3];
         name_words = (u32)(strlen(s) / 4 + 1);
         for (j = 3 + name_words; j < n; j++)
            if (W[i + j] != nw_var)
               tmp[keep++] = W[i + j];
         spv_push(&out, ((3 + name_words + keep) << 16) | OP_ENTRY_POINT);
         spv_push_n(&out, &W[i + 1], 2 + name_words);
         spv_push_n(&out, tmp, keep);
         continue;
      }
      if (nw_var && op == OP_VARIABLE && W[i + 2] == nw_var)
         continue;
      if (nw_var && (op == OP_ACCESS_CHAIN || op == OP_IN_BOUNDS_ACCESS_CHAIN) &&
            W[i + 3] == nw_var)
      {
         spv_push(&out, W[i]);
         spv_push(&out, p_priv_uint);
         spv_push_n(&out, &W[i + 2], n - 2);
         continue;
      }
      spv_push_n(&out, &W[i], n);
   }
   out.w[3] = bound;
   spv_write(argv[2], out.w, out.n);
   (void)p_priv_uint;
   return 0;
}
