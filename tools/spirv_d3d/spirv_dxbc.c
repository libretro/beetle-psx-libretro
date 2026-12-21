/* spirv_dxbc: translates a SPIR-V module into a D3D11 Shader Model 5.0
 * DXBC container, with no HLSL and no Microsoft compiler involved.
 *
 * Input is what rebuild_shaders_d3d.sh makes of a prebuilt shader:
 * inlined, lowered by spv_lower (no specialization constants, no
 * NumWorkgroups) and optimised by spirv-opt -O, so one function in SSA
 * form with a structured control flow graph.
 *
 * Bindings (D3D11 has no descriptor sets):
 *   set 0 binding n: t#n / s#n / u#n, constant buffer cb#n
 *   set 1 binding n: constant buffer cb#(10 + n)
 *   set 2 binding 0: cb12 (spv_lower's spec constants / dispatch size)
 *   push constants:  cb13
 * Varyings are TEXCOORD<location> at register location + 1 (o0/v0 is
 * SV_Position); vertex inputs TEXCOORD<location> at v<location>; pixel
 * outputs SV_Target<location>. Clip space Y is flipped for D3D.
 *
 *   spirv_dxbc <in.spv> <out.dxbc> [<out.info.inc>]
 *
 * The info file is a C initialiser the D3D renderers read: the module's
 * stage, bindings and constant buffer sizes. C89. Build tool only. */

#include "spv_io.h"
#include "dxbc_tokens.h"
#include "dxbc_hash.h"

typedef unsigned char u8;

/* ---------------------------------------------------------------- */
/* SPIR-V                                                            */

#define SOP_EXT_INST 12
#define SOP_EXECUTION_MODE 16
#define SOP_ENTRY_POINT 15
#define SOP_TYPE_VOID 19
#define SOP_TYPE_BOOL 20
#define SOP_TYPE_INT 21
#define SOP_TYPE_FLOAT 22
#define SOP_TYPE_VECTOR 23
#define SOP_TYPE_MATRIX 24
#define SOP_TYPE_IMAGE 25
#define SOP_TYPE_SAMPLER 26
#define SOP_TYPE_SAMPLED_IMAGE 27
#define SOP_TYPE_ARRAY 28
#define SOP_TYPE_RUNTIME_ARRAY 29
#define SOP_TYPE_STRUCT 30
#define SOP_TYPE_POINTER 32
#define SOP_TYPE_FUNCTION 33
#define SOP_CONSTANT_TRUE 41
#define SOP_CONSTANT_FALSE 42
#define SOP_CONSTANT 43
#define SOP_CONSTANT_COMPOSITE 44
#define SOP_CONSTANT_NULL 46
#define SOP_FUNCTION 54
#define SOP_FUNCTION_END 56
#define SOP_VARIABLE 59
#define SOP_LOAD 61
#define SOP_STORE 62
#define SOP_ACCESS_CHAIN 65
#define SOP_IN_BOUNDS_ACCESS_CHAIN 66
#define SOP_DECORATE 71
#define SOP_MEMBER_DECORATE 72
#define SOP_VECTOR_SHUFFLE 79
#define SOP_COMPOSITE_CONSTRUCT 80
#define SOP_COMPOSITE_EXTRACT 81
#define SOP_COMPOSITE_INSERT 82
#define SOP_COPY_OBJECT 83
#define SOP_SAMPLED_IMAGE 86
#define SOP_IMAGE_SAMPLE_IMPLICIT_LOD 87
#define SOP_IMAGE_SAMPLE_EXPLICIT_LOD 88
#define SOP_IMAGE_FETCH 95
#define SOP_IMAGE_READ 98
#define SOP_IMAGE_WRITE 99
#define SOP_IMAGE 100
#define SOP_IMAGE_QUERY_SIZE_LOD 103
#define SOP_IMAGE_QUERY_SIZE 104
#define SOP_IMAGE_QUERY_LOD 105
#define SOP_IMAGE_QUERY_SAMPLES 107
#define SOP_CONVERT_F_TO_U 109
#define SOP_CONVERT_F_TO_S 110
#define SOP_CONVERT_S_TO_F 111
#define SOP_CONVERT_U_TO_F 112
#define SOP_BITCAST 124
#define SOP_SNEGATE 126
#define SOP_FNEGATE 127
#define SOP_IADD 128
#define SOP_FADD 129
#define SOP_ISUB 130
#define SOP_FSUB 131
#define SOP_IMUL 132
#define SOP_FMUL 133
#define SOP_UDIV 134
#define SOP_SDIV 135
#define SOP_FDIV 136
#define SOP_UMOD 137
#define SOP_FMOD 141
#define SOP_VECTOR_TIMES_SCALAR 142
#define SOP_MATRIX_TIMES_VECTOR 145
#define SOP_MATRIX_TIMES_MATRIX 146
#define SOP_DOT 148
#define SOP_ANY 154
#define SOP_ALL 155
#define SOP_ISNAN 156
#define SOP_LOGICAL_EQUAL 164
#define SOP_LOGICAL_NOT_EQUAL 165
#define SOP_LOGICAL_OR 166
#define SOP_LOGICAL_AND 167
#define SOP_LOGICAL_NOT 168
#define SOP_SELECT 169
#define SOP_IEQUAL 170
#define SOP_INOTEQUAL 171
#define SOP_UGREATER_THAN 172
#define SOP_SGREATER_THAN 173
#define SOP_UGREATER_THAN_EQUAL 174
#define SOP_SGREATER_THAN_EQUAL 175
#define SOP_ULESS_THAN 176
#define SOP_SLESS_THAN 177
#define SOP_ULESS_THAN_EQUAL 178
#define SOP_SLESS_THAN_EQUAL 179
#define SOP_FORD_EQUAL 180
#define SOP_FUNORD_EQUAL 181
#define SOP_FORD_NOT_EQUAL 182
#define SOP_FUNORD_NOT_EQUAL 183
#define SOP_FORD_LESS_THAN 184
#define SOP_FORD_GREATER_THAN 186
#define SOP_FORD_LESS_THAN_EQUAL 188
#define SOP_FORD_GREATER_THAN_EQUAL 190
#define SOP_SHIFT_RIGHT_LOGICAL 194
#define SOP_SHIFT_RIGHT_ARITHMETIC 195
#define SOP_SHIFT_LEFT_LOGICAL 196
#define SOP_BITWISE_OR 197
#define SOP_BITWISE_XOR 198
#define SOP_BITWISE_AND 199
#define SOP_NOT 200
#define SOP_CONTROL_BARRIER 224
#define SOP_MEMORY_BARRIER 225
#define SOP_PHI 245
#define SOP_LOOP_MERGE 246
#define SOP_SELECTION_MERGE 247
#define SOP_LABEL 248
#define SOP_BRANCH 249
#define SOP_BRANCH_CONDITIONAL 250
#define SOP_SWITCH 251
#define SOP_KILL 252
#define SOP_RETURN 253
#define SOP_RETURN_VALUE 254
#define SOP_UNREACHABLE 255
#define SOP_UNDEF 1

#define DEC_SPEC_ID 1
#define DEC_BLOCK 2
#define DEC_BUFFER_BLOCK 3
#define DEC_ROW_MAJOR 4
#define DEC_ARRAY_STRIDE 6
#define DEC_MATRIX_STRIDE 7
#define DEC_BUILTIN 11
#define DEC_NO_PERSPECTIVE 13
#define DEC_FLAT 14
#define DEC_CENTROID 16
#define DEC_SAMPLE 17
#define DEC_NON_WRITABLE 24
#define DEC_LOCATION 30
#define DEC_BINDING 33
#define DEC_DESCRIPTOR_SET 34
#define DEC_OFFSET 35
#define DEC_NO_CONTRACTION 42

#define BI_POSITION 0
#define BI_FRAG_COORD 15
#define BI_SAMPLE_ID 18
#define BI_NUM_WORKGROUPS 24
#define BI_WORKGROUP_ID 26
#define BI_LOCAL_INVOCATION_ID 27
#define BI_GLOBAL_INVOCATION_ID 28
#define BI_LOCAL_INVOCATION_INDEX 29

#define SC_UNIFORM_CONSTANT 0
#define SC_INPUT 1
#define SC_UNIFORM 2
#define SC_OUTPUT 3
#define SC_WORKGROUP 4
#define SC_PRIVATE 6
#define SC_FUNCTION 7
#define SC_PUSH_CONSTANT 9
#define SC_STORAGE_BUFFER 12

/* GLSL.std.450 */
#define G_ROUND 1
#define G_ROUND_EVEN 2
#define G_TRUNC 3
#define G_FABS 4
#define G_SABS 5
#define G_FSIGN 6
#define G_SSIGN 7
#define G_FLOOR 8
#define G_CEIL 9
#define G_FRACT 10
#define G_RADIANS 11
#define G_DEGREES 12
#define G_SIN 13
#define G_COS 14
#define G_ATAN2 25
#define G_POW 26
#define G_EXP 27
#define G_LOG 28
#define G_EXP2 29
#define G_LOG2 30
#define G_SQRT 31
#define G_INVERSE_SQRT 32
#define G_MATRIX_INVERSE 34
#define G_FMIN 37
#define G_UMIN 38
#define G_SMIN 39
#define G_FMAX 40
#define G_UMAX 41
#define G_SMAX 42
#define G_FCLAMP 43
#define G_UCLAMP 44
#define G_SCLAMP 45
#define G_FMIX 46
#define G_STEP 48
#define G_SMOOTH_STEP 49
#define G_LENGTH 66
#define G_NORMALIZE 69

#define EXEC_VERTEX 0
#define EXEC_FRAGMENT 4
#define EXEC_GLCOMPUTE 5

static u32 *W;
static size_t NW;
static u32 BOUND;
static const char *SRC;

static void die(const char *m) { spv_die(m, SRC); }

static u32 OPC(size_t i) { return W[i] & 0xffffu; }
static u32 WC(size_t i) { return W[i] >> 16; }

/* ---------------------------------------------------------------- */
/* Types                                                             */

enum
{
   TK_NONE, TK_VOID, TK_BOOL, TK_INT, TK_FLOAT, TK_VEC, TK_MAT,
   TK_ARRAY, TK_RTARRAY, TK_STRUCT, TK_PTR, TK_IMAGE, TK_SAMPLER,
   TK_SIMAGE, TK_FUNC
};

typedef struct type_t
{
   u8 kind;
   u8 sign;
   u32 elem;     /* vec: scalar type; mat: column type; array: element;
                    ptr: pointee; simage: image type */
   u32 count;    /* vec/mat/array length; struct member count */
   u32 sc;       /* pointer storage class */
   size_t at;    /* defining instruction (struct members, image) */
   u32 nslots;
} type_t;

/* Decorations of an id (and of struct members, by member index). */
typedef struct deco_t
{
   u32 builtin;     /* +1 */
   u32 location;    /* +1 */
   u32 set, binding;/* +1 */
   u32 stride;      /* array stride */
   u8 flat, noperspective, centroid, sample, nocontraction, nonwritable;
   u8 block, bufferblock;
} deco_t;

#define MAX_MEMBERS 64
typedef struct member_deco_t
{
   u32 offset[MAX_MEMBERS];
   u32 builtin[MAX_MEMBERS];     /* +1 */
   u32 matrix_stride[MAX_MEMBERS];
} member_deco_t;

static type_t *T;
static deco_t *D;
static member_deco_t **MD;
static size_t *DEF;          /* id -> defining instruction */

static u32 member_type(u32 st, u32 m)
{
   return W[T[st].at + 2 + m];
}

static u32 type_nslots(u32 t)
{
   type_t *ty = &T[t];
   u32 i, n = 0;
   if (ty->nslots)
      return ty->nslots;
   switch (ty->kind)
   {
      case TK_BOOL: case TK_INT: case TK_FLOAT: case TK_VEC:
         n = 1;
         break;
      case TK_MAT:
         n = ty->count;
         break;
      case TK_ARRAY:
         n = ty->count * type_nslots(ty->elem);
         break;
      case TK_STRUCT:
         for (i = 0; i < ty->count; i++)
            n += type_nslots(member_type(t, i));
         break;
      default:
         n = 0;
   }
   ty->nslots = n;
   return n;
}

static u32 scalar_of(u32 t)
{
   while (T[t].kind == TK_VEC || T[t].kind == TK_MAT ||
         T[t].kind == TK_ARRAY)
      t = T[t].elem;
   return t;
}

static u32 type_ncomp(u32 t)
{
   if (T[t].kind == TK_VEC)
      return T[t].count;
   return 1;
}

/* 0 float, 1 int, 2 uint, 3 bool */
static int scalar_class(u32 t)
{
   t = scalar_of(t);
   if (T[t].kind == TK_FLOAT)
      return 0;
   if (T[t].kind == TK_BOOL)
      return 3;
   return T[t].sign ? 1 : 2;
}

static u32 const_u32(u32 id)
{
   size_t at = DEF[id];
   if (!at || OPC(at) != SOP_CONSTANT)
      die("index is not a constant");
   return W[at + 3];
}

static int is_const(u32 id)
{
   size_t at = DEF[id];
   return at && OPC(at) == SOP_CONSTANT;
}

/* ---------------------------------------------------------------- */
/* IR                                                                */

#define VK_NONE 0
#define VK_REG 1    /* virtual temp register */
#define VK_IMM 2
#define VK_SPECIAL 3 /* input register, thread id, cb row ... */

typedef struct view_t
{
   u8 kind;
   u8 n;            /* components */
   u8 swz[4];
   u8 optype;       /* VK_SPECIAL */
   u8 nidx;
   u32 reg;         /* VK_REG vreg; VK_SPECIAL index 0 */
   u32 idx1;        /* VK_SPECIAL index 1 */
   u32 imm[4];
} view_t;

typedef struct opnd_t
{
   u8 type;
   u8 ncomp;        /* 0, 1 or 4 */
   u8 mode;         /* 0 mask, 1 swizzle, 2 select 1 */
   u8 mask;
   u8 swz[4];
   u8 nidx;
   u8 mod;          /* 1 neg, 2 abs, 3 neg abs */
   u8 relc[3];
   int rel[3];      /* vreg used as relative index, -1 for none */
   u32 idx[3];
   u32 imm[4];
} opnd_t;

#define MAX_OPS 6
typedef struct inst_t
{
   u32 opc;
   u32 ctl;
   u8 nop;
   u8 ndst;
   u8 has_ext;
   u32 ext;
   opnd_t o[MAX_OPS];
} inst_t;

static inst_t *IR;
static size_t NIR, CAPIR;
static u32 NVREG;
static int SATURATE_NEXT;
static int PRECISE_NEXT;

static inst_t *emit(u32 opc, u8 ndst)
{
   inst_t *in;
   if (NIR == CAPIR)
   {
      CAPIR = CAPIR ? CAPIR * 2 : 4096;
      IR = (inst_t *)realloc(IR, CAPIR * sizeof(inst_t));
      if (!IR)
         die("out of memory");
   }
   in = &IR[NIR++];
   memset(in, 0, sizeof(*in));
   in->opc = opc;
   in->ndst = ndst;
   if (PRECISE_NEXT)
      in->ctl |= 0xfu << CTL_PRECISE_SHIFT;
   return in;
}

static u32 new_vreg(void) { return NVREG++; }

static view_t vreg_view(u32 r, unsigned n)
{
   view_t v;
   memset(&v, 0, sizeof(v));
   v.kind = VK_REG;
   v.reg = r;
   v.n = (u8)n;
   v.swz[0] = 0; v.swz[1] = 1; v.swz[2] = 2; v.swz[3] = 3;
   return v;
}

static view_t imm_view(const u32 *vals, unsigned n)
{
   view_t v;
   unsigned i;
   memset(&v, 0, sizeof(v));
   v.kind = VK_IMM;
   v.n = (u8)n;
   for (i = 0; i < n; i++)
      v.imm[i] = vals[i];
   return v;
}

static view_t imm1(u32 x) { return imm_view(&x, 1); }

static view_t view_comp(const view_t *v, unsigned c)
{
   view_t r = *v;
   r.n = 1;
   if (v->kind == VK_IMM)
      r.imm[0] = v->imm[c];
   else
      r.swz[0] = v->swz[c];
   return r;
}

/* Source operand from a view, its lanes laid over dst lanes 0..n-1. A
 * one-component view is broadcast. */
static opnd_t src_of(const view_t *v)
{
   opnd_t o;
   unsigned i;
   memset(&o, 0, sizeof(o));
   o.rel[0] = o.rel[1] = o.rel[2] = -1;
   switch (v->kind)
   {
      case VK_IMM:
         o.type = OT_IMM32;
         o.ncomp = 4;
         for (i = 0; i < 4; i++)
            o.imm[i] = v->imm[i < v->n ? i : (unsigned)v->n - 1u];
         /* One dword when every lane is the same: it is replicated. */
         if (o.imm[0] == o.imm[1] && o.imm[0] == o.imm[2] &&
               o.imm[0] == o.imm[3])
            o.ncomp = 1;
         break;
      case VK_REG:
         o.type = OT_TEMP;
         o.ncomp = 4;
         o.mode = 1;
         o.nidx = 1;
         o.idx[0] = v->reg;
         for (i = 0; i < 4; i++)
            o.swz[i] = v->swz[i < v->n ? i : (unsigned)v->n - 1u];
         break;
      case VK_SPECIAL:
         o.type = v->optype;
         o.ncomp = 4;
         o.mode = 1;
         o.nidx = v->nidx;
         o.idx[0] = v->reg;
         o.idx[1] = v->idx1;
         for (i = 0; i < 4; i++)
            o.swz[i] = v->swz[i < v->n ? i : (unsigned)v->n - 1u];
         if (v->optype == OT_THREAD_ID_IN_GROUP_FLAT)
         {
            o.ncomp = 1;
            o.mode = 0;
         }
         break;
      default:
         die("use of an undefined value");
   }
   return o;
}

/* Negated source. A modifier does nothing on an immediate: the constant
 * itself is negated, as a float (src_neg) or an integer (src_ineg). */
static opnd_t src_neg(const view_t *v)
{
   opnd_t o = src_of(v);
   unsigned i;
   if (o.type == OT_IMM32)
      for (i = 0; i < 4; i++)
         o.imm[i] ^= 0x80000000u;
   else
      o.mod = 1;
   return o;
}

static opnd_t src_ineg(const view_t *v)
{
   opnd_t o = src_of(v);
   unsigned i;
   if (o.type == OT_IMM32)
      for (i = 0; i < 4; i++)
         o.imm[i] = 0u - o.imm[i];
   else
      o.mod = 1;
   return o;
}

static opnd_t src_abs(const view_t *v)
{
   opnd_t o = src_of(v);
   unsigned i;
   if (o.type == OT_IMM32)
      for (i = 0; i < 4; i++)
         o.imm[i] &= 0x7fffffffu;
   else
      o.mod = 2;
   return o;
}

/* Scalar component c of a view, as a select-1 operand. */
static opnd_t src_sel(const view_t *v, unsigned c)
{
   view_t s = view_comp(v, c);
   opnd_t o = src_of(&s);
   if (o.type == OT_IMM32)
   {
      o.ncomp = 1;
      return o;
   }
   if (o.ncomp == 4)
   {
      o.mode = 2;
      o.swz[0] = s.swz[0];
   }
   return o;
}

static opnd_t dst_reg(u32 r, unsigned mask)
{
   opnd_t o;
   memset(&o, 0, sizeof(o));
   o.rel[0] = o.rel[1] = o.rel[2] = -1;
   o.type = OT_TEMP;
   o.ncomp = 4;
   o.mode = 0;
   o.mask = (u8)mask;
   o.nidx = 1;
   o.idx[0] = r;
   return o;
}

static opnd_t dst_null(void)
{
   opnd_t o;
   memset(&o, 0, sizeof(o));
   o.rel[0] = o.rel[1] = o.rel[2] = -1;
   o.type = OT_NULL;
   o.ncomp = 0;
   return o;
}

static opnd_t opnd_special(u8 type, u8 ncomp, u8 nidx, u32 i0, u32 i1)
{
   opnd_t o;
   memset(&o, 0, sizeof(o));
   o.rel[0] = o.rel[1] = o.rel[2] = -1;
   o.type = type;
   o.ncomp = ncomp;
   o.nidx = nidx;
   o.idx[0] = i0;
   o.idx[1] = i1;
   o.mode = 1;
   o.swz[0] = 0; o.swz[1] = 1; o.swz[2] = 2; o.swz[3] = 3;
   return o;
}

static unsigned lanes(unsigned n) { return (1u << n) - 1u; }

/* dst.lanes(n) = op(srcs) */
static view_t alu(u32 opc, unsigned n, unsigned nsrc, const opnd_t *srcs)
{
   u32 r = new_vreg();
   inst_t *in = emit(opc, 1);
   unsigned i;
   in->o[0] = dst_reg(r, lanes(n));
   for (i = 0; i < nsrc; i++)
      in->o[1 + i] = srcs[i];
   in->nop = (u8)(1 + nsrc);
   if (SATURATE_NEXT)
      in->ctl |= CTL_SATURATE;
   return vreg_view(r, n);
}

static view_t alu1(u32 opc, unsigned n, opnd_t a)
{
   return alu(opc, n, 1, &a);
}

static view_t alu2(u32 opc, unsigned n, opnd_t a, opnd_t b)
{
   opnd_t s[2];
   s[0] = a; s[1] = b;
   return alu(opc, n, 2, s);
}

static view_t alu3(u32 opc, unsigned n, opnd_t a, opnd_t b, opnd_t c)
{
   opnd_t s[3];
   s[0] = a; s[1] = b; s[2] = c;
   return alu(opc, n, 3, s);
}

static void mov_to(u32 r, unsigned mask, opnd_t s)
{
   inst_t *in = emit(OPC_MOV, 1);
   in->o[0] = dst_reg(r, mask);
   in->o[1] = s;
   in->nop = 2;
}

/* A source laid over dst lanes [first, first + n): shift its swizzle. */
static opnd_t shifted(opnd_t s, unsigned first)
{
   unsigned i;
   u8 sw[4];
   if (s.type == OT_IMM32 && s.ncomp == 1)
      return s;
   if (s.type == OT_IMM32)
   {
      u32 im[4];
      for (i = 0; i < 4; i++)
         im[i] = s.imm[i < first ? 0 : i - first];
      memcpy(s.imm, im, sizeof(im));
      return s;
   }
   if (s.ncomp != 4 || s.mode != 1)
      return s;
   for (i = 0; i < 4; i++)
      sw[i] = s.swz[i < first ? 0 : i - first];
   memcpy(s.swz, sw, 4);
   return s;
}

/* Copies a view into lanes [first, first + v->n) of register r. */
static void put_lanes(u32 r, unsigned first, const view_t *v)
{
   mov_to(r, lanes(v->n) << first, shifted(src_of(v), first));
}

/* ---------------------------------------------------------------- */
/* Values                                                            */

typedef struct res_t
{
   u8 kind;       /* RK_* */
   u32 type;      /* image type id */
   u32 slot;      /* t# / u# */
   u32 sampler;   /* s#, +1 */
} res_t;

#define RK_TEX 1
#define RK_UAV 2
#define RK_SUBPASS 3

typedef struct ptr_t
{
   u32 var;
   u32 type;       /* pointee */
   u32 slot;       /* register slot (register-backed) */
   u32 comp;       /* component within slot */
   u32 bytes;      /* byte offset (memory-backed) */
   int has_dyn;
   view_t dyn;
   u32 dyn_stride; /* slots or bytes per index */
   int comp_valid; /* points into a vector component */
} ptr_t;

#define VAR_NONE 0
#define VAR_REGS 1   /* temps, one per slot */
#define VAR_X 2      /* indexable temp */
#define VAR_IN 3
#define VAR_OUT 4
#define VAR_CB 5
#define VAR_TGSM 6
#define VAR_RES 7
#define VAR_RAW 8    /* raw UAV */
#define VAR_DROP 9   /* writes discarded (unused builtins) */

typedef struct var_t
{
   u8 kind;
   u32 sc;
   u32 type;        /* pointee */
   u32 base;        /* first vreg / x# / register / cb slot / g# / u# */
   u32 *slotreg;    /* VAR_IN/VAR_OUT: register per slot */
   u8 *slotspecial; /* VAR_IN: operand type per slot (0 = v#) */
   u32 builtin;     /* +1 */
   u32 struct_builtins; /* output block with builtin members */
} var_t;

static view_t *VIEWS;      /* per id: first slot */
static u32 *VFIRST, *VN;   /* id -> index into SLOTPOOL, count */
static view_t *SLOTPOOL;
static size_t NSLOT, CAPSLOT;
static res_t *RES;
static ptr_t *PTR;
static var_t *VAR;
static u8 *HAS_VAL;

static u32 alloc_slots(u32 n)
{
   u32 first = (u32)NSLOT;
   while (NSLOT + n > CAPSLOT)
   {
      CAPSLOT = CAPSLOT ? CAPSLOT * 2 : 65536;
      SLOTPOOL = (view_t *)realloc(SLOTPOOL, CAPSLOT * sizeof(view_t));
      if (!SLOTPOOL)
         die("out of memory");
   }
   memset(&SLOTPOOL[NSLOT], 0, n * sizeof(view_t));
   NSLOT += n;
   return first;
}

static void set_value(u32 id, const view_t *slots, u32 n)
{
   u32 f = alloc_slots(n);
   memcpy(&SLOTPOOL[f], slots, n * sizeof(view_t));
   VFIRST[id] = f;
   VN[id] = n;
   HAS_VAL[id] = 1;
}

static void set_value1(u32 id, view_t v) { set_value(id, &v, 1); }

static void make_constant(u32 id);

static view_t *value_of(u32 id)
{
   if (!HAS_VAL[id] && DEF[id])
   {
      u32 op = W[DEF[id]] & 0xffffu;
      if (op == 41 || op == 42 || op == 43 || op == 44 || op == 46 || op == 1)
         make_constant(id);
   }
   if (!HAS_VAL[id])
   {
      fprintf(stderr, "id %u\n", id);
      die("value not defined");
   }
   return &SLOTPOOL[VFIRST[id]];
}

static view_t val1(u32 id) { return value_of(id)[0]; }

/* Constants. */
static void make_constant(u32 id)
{
   size_t at = DEF[id];
   u32 op = OPC(at), type = W[at + 1];
   u32 n = type_nslots(type);
   view_t buf[256];
   u32 i;
   if (n > 256)
      die("constant too large");
   if (op == SOP_CONSTANT)
   {
      buf[0] = imm1(W[at + 3]);
      set_value(id, buf, 1);
   }
   else if (op == SOP_CONSTANT_TRUE || op == SOP_CONSTANT_FALSE)
   {
      buf[0] = imm1(op == SOP_CONSTANT_TRUE ? 0xffffffffu : 0u);
      set_value(id, buf, 1);
   }
   else if (op == SOP_CONSTANT_NULL || op == SOP_UNDEF)
   {
      for (i = 0; i < n; i++)
      {
         u32 z[4] = { 0, 0, 0, 0 };
         buf[i] = imm_view(z, 4);
      }
      set_value(id, buf, n);
   }
   else if (op == SOP_CONSTANT_COMPOSITE)
   {
      if (T[type].kind == TK_VEC)
      {
         u32 vals[4];
         for (i = 0; i < T[type].count; i++)
         {
            u32 c = W[at + 3 + i];
            if (!HAS_VAL[c])
               make_constant(c);
            vals[i] = value_of(c)->imm[0];
         }
         buf[0] = imm_view(vals, T[type].count);
         set_value(id, buf, 1);
      }
      else
      {
         u32 k = 0, nc = WC(at) - 3;
         for (i = 0; i < nc; i++)
         {
            u32 c = W[at + 3 + i], j;
            if (!HAS_VAL[c])
               make_constant(c);
            for (j = 0; j < VN[c]; j++)
               buf[k++] = value_of(c)[j];
         }
         set_value(id, buf, k);
      }
   }
   if (HAS_VAL[id] && T[type].kind == TK_VEC)
      SLOTPOOL[VFIRST[id]].n = (u8)T[type].count;
}

/* ---------------------------------------------------------------- */
/* Module state                                                      */

static u32 EXEC;
static u32 ENTRY_FN;
static u32 LOCAL_SIZE[3] = { 1, 1, 1 };
static u32 GLSL_SET;
static int USE_FLAGS_UAV_LOAD_EXT;
static int NO_DXBC;
static int NEED_PS_POS, NEED_PS_SAMPLE;
static u32 NUM_X;                /* indexable temps */
static u32 X_SIZE[64];
static u32 NUM_TGSM;
static u32 TGSM_STRIDE[16], TGSM_COUNT[16];

/* Interface records, for declarations and signatures. */
typedef struct sig_t
{
   u32 reg;
   u32 mask;
   u32 semantic;   /* 0 TEXCOORD, 1 SV_Position, 2 SV_Target, 3 SV_SampleIndex */
   u32 index;
   u32 comptype;   /* 1 uint, 2 sint, 3 float */
   u32 interp;
} sig_t;

static sig_t SIG_IN[40], SIG_OUT[40];
static unsigned NSIG_IN, NSIG_OUT;
static u32 CB_SIZE[14];          /* vec4 rows, 0 = unused */
static u8 CB_DYN[14];
static u32 TEX_DIM[128], TEX_RT[128], TEX_MS[128];
static u8 TEX_USED[128];
static u8 SAMP_USED[16];
static u32 UAV_DIM[64], UAV_RT[64];
static u8 UAV_USED[64], UAV_RAW[64];
static u32 CS_INPUTS;            /* bit per OT_THREAD_* */

/* Binding information for the info file. */
typedef struct bind_t
{
   u32 set, binding, kind, slot;
} bind_t;
#define BK_TEX 1
#define BK_SAMPLER 2
#define BK_UAV 3
#define BK_CB 4
#define BK_SUBPASS 5
#define BK_PUSH 6
#define BK_SPEC 7
static bind_t BINDS[64];
static unsigned NBINDS;

static void add_bind(u32 set, u32 binding, u32 kind, u32 slot)
{
   unsigned i;
   for (i = 0; i < NBINDS; i++)
      if (BINDS[i].set == set && BINDS[i].binding == binding &&
            BINDS[i].kind == kind)
         return;
   if (NBINDS < 64)
   {
      BINDS[NBINDS].set = set;
      BINDS[NBINDS].binding = binding;
      BINDS[NBINDS].kind = kind;
      BINDS[NBINDS].slot = slot;
      NBINDS++;
   }
}

static u32 cb_slot_for(u32 set, u32 binding)
{
   if (set == 0 && binding < 10)
      return binding;
   if (set == 1 && binding < 2)
      return 10 + binding;
   if (set == 2 && binding == 0)
      return 12;
   die("uniform buffer binding without a D3D11 slot");
   return 0;
}

static u32 rt_of_scalar(u32 t)
{
   int c = scalar_class(t);
   return c == 0 ? RT_FLOAT : (c == 1 ? RT_SINT : RT_UINT);
}

static u32 comptype_of(u32 t)
{
   int c = scalar_class(t);
   return c == 0 ? 3 : (c == 1 ? 2 : 1);
}

/* Byte layout of a memory-backed type, per slot. */
typedef struct mslot_t
{
   u32 bytes;
   u32 n;
} mslot_t;

static void mem_layout(u32 t, u32 base, mslot_t *out, u32 *k, u32 mstride)
{
   type_t *ty = &T[t];
   u32 i;
   switch (ty->kind)
   {
      case TK_BOOL: case TK_INT: case TK_FLOAT:
         out[*k].bytes = base; out[*k].n = 1; (*k)++;
         break;
      case TK_VEC:
         out[*k].bytes = base; out[*k].n = ty->count; (*k)++;
         break;
      case TK_MAT:
         for (i = 0; i < ty->count; i++)
         {
            out[*k].bytes = base + i * (mstride ? mstride : 16);
            out[*k].n = T[ty->elem].count;
            (*k)++;
         }
         break;
      case TK_ARRAY:
      {
         u32 stride = D[t].stride;
         if (!stride)
            die("array without ArrayStride in a buffer");
         for (i = 0; i < ty->count; i++)
            mem_layout(ty->elem, base + i * stride, out, k, mstride);
         break;
      }
      case TK_STRUCT:
         for (i = 0; i < ty->count; i++)
         {
            u32 off = MD[t] ? MD[t]->offset[i] : 0;
            u32 ms = MD[t] ? MD[t]->matrix_stride[i] : 0;
            mem_layout(member_type(t, i), base + off, out, k, ms);
         }
         break;
      default:
         die("type not allowed in a buffer");
   }
}

/* Bytes a memory-backed type spans. */
static u32 mem_extent(u32 t, u32 mstride)
{
   type_t *ty = &T[t];
   u32 i, e = 0;
   switch (ty->kind)
   {
      case TK_BOOL: case TK_INT: case TK_FLOAT:
         return 4;
      case TK_VEC:
         return 4 * ty->count;
      case TK_MAT:
         return (ty->count - 1) * (mstride ? mstride : 16) + 4 * T[ty->elem].count;
      case TK_ARRAY:
         if (!D[t].stride)
            die("array without ArrayStride in a buffer");
         return (ty->count - 1) * D[t].stride + mem_extent(ty->elem, mstride);
      case TK_STRUCT:
         for (i = 0; i < ty->count; i++)
         {
            u32 off = MD[t] ? MD[t]->offset[i] : 0;
            u32 ms = MD[t] ? MD[t]->matrix_stride[i] : 0;
            u32 mt = member_type(t, i);
            if (T[mt].kind == TK_RTARRAY)
               continue;
            if (off + mem_extent(mt, ms) > e)
               e = off + mem_extent(mt, ms);
         }
         return e;
      default:
         die("type not allowed in a buffer");
   }
   return 0;
}

static u32 OUT_VARS[64];
static unsigned NOUT_VARS;

/* ---------------------------------------------------------------- */
/* Variables                                                         */

static u32 next_reg_of_class[4];

static void setup_variable(u32 id)
{
   size_t at = DEF[id];
   u32 ptype = W[at + 1], sc = W[at + 3];
   u32 type = T[ptype].elem, n = type_nslots(type), i;
   var_t *v = &VAR[id];
   v->sc = sc;
   v->type = type;
   v->builtin = D[id].builtin;
   switch (sc)
   {
      case SC_FUNCTION:
      case SC_PRIVATE:
         v->kind = VAR_REGS;
         v->base = NVREG;
         NVREG += n ? n : 1;
         break;   /* an initialiser is stored by init_variables() */
      case SC_INPUT:
      {
         u32 bi = D[id].builtin;
         v->kind = VAR_IN;
         v->slotreg = (u32 *)calloc(n ? n : 1, sizeof(u32));
         v->slotspecial = (u8 *)calloc(n ? n : 1, 1);
         if (bi)
         {
            bi--;
            if (bi == BI_FRAG_COORD)
            {
               NEED_PS_POS = 1;
               v->slotspecial[0] = OT_INPUT;
               v->slotreg[0] = 0;
            }
            else if (bi == BI_SAMPLE_ID)
            {
               NEED_PS_SAMPLE = 1;
               v->slotspecial[0] = OT_INPUT;
               v->slotreg[0] = 31;
            }
            else if (bi == BI_GLOBAL_INVOCATION_ID)
               v->slotspecial[0] = OT_THREAD_ID;
            else if (bi == BI_WORKGROUP_ID)
               v->slotspecial[0] = OT_THREAD_GROUP_ID;
            else if (bi == BI_LOCAL_INVOCATION_ID)
               v->slotspecial[0] = OT_THREAD_ID_IN_GROUP;
            else if (bi == BI_LOCAL_INVOCATION_INDEX)
               v->slotspecial[0] = OT_THREAD_ID_IN_GROUP_FLAT;
            else
               die("unsupported input builtin");
            if (v->slotspecial[0] != OT_INPUT)
               CS_INPUTS |= 1u << (v->slotspecial[0] - OT_THREAD_ID);
         }
         else
         {
            u32 loc;
            if (!D[id].location)
               die("input without location");
            loc = D[id].location - 1;
            for (i = 0; i < n; i++)
            {
               sig_t *s = &SIG_IN[NSIG_IN++];
               u32 et = type;
               while (T[et].kind == TK_ARRAY || T[et].kind == TK_MAT)
                  et = T[et].elem;
               v->slotspecial[i] = OT_INPUT;
               v->slotreg[i] = (EXEC == EXEC_VERTEX) ? loc + i : loc + i + 1;
               s->reg = v->slotreg[i];
               s->mask = lanes(type_ncomp(et));
               s->semantic = 0;
               s->index = loc + i;
               s->comptype = comptype_of(et);
               if (D[id].flat || s->comptype != 3)
                  s->interp = IM_CONSTANT;
               else if (D[id].noperspective)
                  s->interp = D[id].sample ? IM_NOPERSPECTIVE_SAMPLE :
                     (D[id].centroid ? IM_NOPERSPECTIVE_CENTROID : IM_NOPERSPECTIVE);
               else
                  s->interp = D[id].sample ? IM_LINEAR_SAMPLE :
                     (D[id].centroid ? IM_LINEAR_CENTROID : IM_LINEAR);
            }
         }
         break;
      }
      case SC_OUTPUT:
      {
         v->kind = VAR_OUT;
         v->base = NVREG;
         NVREG += n ? n : 1;
         if (NOUT_VARS == 64)
            die("too many outputs");
         OUT_VARS[NOUT_VARS++] = id;
         v->slotreg = (u32 *)calloc(n ? n : 1, sizeof(u32));
         if (T[type].kind == TK_STRUCT && MD[type])
         {
            /* gl_PerVertex: only Position is kept. */
            u32 slot = 0;
            v->struct_builtins = 1;
            for (i = 0; i < T[type].count; i++)
            {
               u32 mt = member_type(type, i), ms = type_nslots(mt), j;
               for (j = 0; j < ms; j++)
                  v->slotreg[slot + j] =
                     (MD[type]->builtin[i] == BI_POSITION + 1) ? 0 : 0xffffffffu;
               slot += ms;
            }
            {
               sig_t *s = &SIG_OUT[NSIG_OUT++];
               s->reg = 0; s->mask = 0xf; s->semantic = 1; s->index = 0;
               s->comptype = 3;
            }
         }
         else if (D[id].builtin)
         {
            if (D[id].builtin - 1 != BI_POSITION)
            {
               v->kind = VAR_DROP;
               break;
            }
            v->slotreg[0] = 0;
            {
               sig_t *s = &SIG_OUT[NSIG_OUT++];
               s->reg = 0; s->mask = 0xf; s->semantic = 1; s->index = 0;
               s->comptype = 3;
            }
         }
         else
         {
            u32 loc;
            if (!D[id].location)
               die("output without location");
            loc = D[id].location - 1;
            for (i = 0; i < n; i++)
            {
               sig_t *s = &SIG_OUT[NSIG_OUT++];
               u32 et = type;
               while (T[et].kind == TK_ARRAY || T[et].kind == TK_MAT)
                  et = T[et].elem;
               v->slotreg[i] = (EXEC == EXEC_VERTEX) ? loc + i + 1 : loc + i;
               s->reg = v->slotreg[i];
               s->mask = lanes(type_ncomp(et));
               s->semantic = (EXEC == EXEC_FRAGMENT) ? 2 : 0;
               s->index = loc + i;
               s->comptype = comptype_of(et);
            }
         }
         break;
      }
      case SC_UNIFORM:
      case SC_PUSH_CONSTANT:
      case SC_STORAGE_BUFFER:
      {
         mslot_t ms[1024];
         u32 k = 0, rows = 0;
         if (sc == SC_STORAGE_BUFFER || D[type].bufferblock)
         {
            u32 slot;
            if (D[id].set != 1)
               die("storage buffer outside set 0");
            slot = D[id].binding - 1;
            v->kind = VAR_RAW;
            v->base = slot;
            UAV_USED[slot] = 1;
            UAV_RAW[slot] = 1;
            add_bind(0, slot, BK_UAV, slot);
            break;
         }
         rows = (mem_extent(type, 0) + 15) / 16;
         (void)ms; (void)k;
         v->kind = VAR_CB;
         if (sc == SC_PUSH_CONSTANT)
         {
            v->base = 13;
            add_bind(0xffffffffu, 0, BK_PUSH, 13);
         }
         else
         {
            v->base = cb_slot_for(D[id].set - 1, D[id].binding - 1);
            add_bind(D[id].set - 1, D[id].binding - 1,
                  v->base == 12 ? BK_SPEC : BK_CB, v->base);
         }
         if (rows > CB_SIZE[v->base])
            CB_SIZE[v->base] = rows;
         break;
      }
      case SC_WORKGROUP:
      {
         u32 stride, count = 1;
         mslot_t ms[1];
         u32 et = type;
         (void)ms;
         if (T[type].kind == TK_ARRAY)
         {
            count = T[type].count;
            et = T[type].elem;
         }
         if (T[et].kind == TK_VEC)
            stride = 4 * T[et].count;
         else if (T[et].kind == TK_INT || T[et].kind == TK_FLOAT ||
               T[et].kind == TK_BOOL)
            stride = 4;
         else
         {
            die("shared variable of an unsupported type");
            stride = 0;
         }
         v->kind = VAR_TGSM;
         v->base = NUM_TGSM;
         TGSM_STRIDE[NUM_TGSM] = stride;
         TGSM_COUNT[NUM_TGSM] = count;
         NUM_TGSM++;
         break;
      }
      case SC_UNIFORM_CONSTANT:
      {
         u32 it = type, set, binding;
         v->kind = VAR_RES;
         if (!D[id].set || !D[id].binding)
            die("resource without set/binding");
         set = D[id].set - 1;
         binding = D[id].binding - 1;
         if (set != 0)
            die("resource outside set 0");
         if (T[it].kind == TK_SIMAGE)
            it = T[it].elem;
         if (T[it].kind != TK_IMAGE)
            die("unsupported resource type");
         {
            size_t ia = T[it].at;
            u32 dim = W[ia + 3], ms = W[ia + 6], sampled = W[ia + 7];
            u32 rd = dim == 1 ? (ms ? RD_TEXTURE2DMS : RD_TEXTURE2D) :
               dim == 2 ? RD_TEXTURE3D : dim == 5 ? RD_BUFFER :
               dim == 6 ? (ms ? RD_TEXTURE2DMS : RD_TEXTURE2D) : 0;
            if (!rd)
               die("unsupported image dimension");
            v->base = binding;
            if (sampled == 2 && dim != 6)
            {
               if (ms)
                  NO_DXBC = 1;   /* no D3D11 equivalent: info only */
               UAV_USED[binding] = 1;
               UAV_DIM[binding] = rd;
               UAV_RT[binding] = rt_of_scalar(W[ia + 2]);
               add_bind(set, binding, BK_UAV, binding);
               if (W[ia + 8] != 33 /* R32ui */ && W[ia + 8] != 21 /* R32i */
                     && W[ia + 8] != 3 /* R32f */)
                  v->builtin = 0x80000000u | W[ia + 8]; /* format, for loads */
            }
            else
            {
               TEX_USED[binding] = 1;
               TEX_DIM[binding] = rd;
               TEX_MS[binding] = ms;
               TEX_RT[binding] = rt_of_scalar(W[ia + 2]);
               add_bind(set, binding, dim == 6 ? BK_SUBPASS : BK_TEX, binding);
               if (T[type].kind == TK_SIMAGE)
               {
                  SAMP_USED[binding] = 1;
                  add_bind(set, binding, BK_SAMPLER, binding);
               }
               if (dim == 6)
               {
                  NEED_PS_POS = 1;
                  if (ms)
                     NEED_PS_SAMPLE = 1;
               }
            }
         }
         break;
      }
      default:
         die("unsupported storage class");
   }
   (void)next_reg_of_class;
}

/* Switches a register-backed variable to an indexable temp once a
 * dynamic index into it is seen (first pass over the function). */
static void make_indexable(u32 id)
{
   var_t *v = &VAR[id];
   if (v->kind == VAR_X)
      return;
   if (v->kind != VAR_REGS)
      die("dynamic index into a non-function variable");
   v->kind = VAR_X;
   v->base = NUM_X;
   X_SIZE[NUM_X] = type_nslots(v->type);
   NUM_X++;
}

/* ---------------------------------------------------------------- */
/* Pointers                                                          */

static void access_chain(size_t at)
{
   u32 rtype = W[at + 1], id = W[at + 2], base = W[at + 3];
   u32 nidx = WC(at) - 4, i;
   ptr_t p;
   u32 t;
   var_t *v;
   int membase;
   if (DEF[base] && OPC(DEF[base]) == SOP_VARIABLE)
   {
      memset(&p, 0, sizeof(p));
      p.var = base;
      p.type = VAR[base].type;
   }
   else
      p = PTR[base];
   v = &VAR[p.var];
   membase = v->kind == VAR_CB || v->kind == VAR_TGSM || v->kind == VAR_RAW;
   t = p.type;
   for (i = 0; i < nidx; i++)
   {
      u32 ix = W[at + 4 + i];
      type_t *ty = &T[t];
      if (ty->kind == TK_STRUCT)
      {
         u32 m = const_u32(ix), j;
         if (membase)
            p.bytes += MD[t] ? MD[t]->offset[m] : 0;
         else
            for (j = 0; j < m; j++)
               p.slot += type_nslots(member_type(t, j));
         t = member_type(t, m);
      }
      else if (ty->kind == TK_ARRAY || ty->kind == TK_RTARRAY ||
            ty->kind == TK_MAT)
      {
         u32 stride;
         int tgsm = v->kind == VAR_TGSM;
         if (membase && !tgsm)
            stride = ty->kind == TK_MAT ? 16 : D[t].stride;
         else if (tgsm)
            stride = 1;
         else
            stride = type_nslots(ty->elem);
         if (is_const(ix))
         {
            if (membase && !tgsm)
               p.bytes += const_u32(ix) * stride;
            else
               p.slot += const_u32(ix) * stride;
         }
         else
         {
            if (p.has_dyn)
               die("two dynamic indices in one access chain");
            p.has_dyn = 1;
            p.dyn = val1(ix);
            p.dyn_stride = stride;
         }
         t = ty->elem;
      }
      else if (ty->kind == TK_VEC)
      {
         if (!is_const(ix))
            die("dynamic vector component index");
         if (membase)
            p.bytes += 4 * const_u32(ix);
         else
            p.comp = const_u32(ix);
         p.comp_valid = 1;
         t = ty->elem;
      }
      else
         die("bad access chain");
   }
   p.type = t;
   (void)rtype;
   PTR[id] = p;
}

static ptr_t ptr_of(u32 id)
{
   ptr_t p;
   if (DEF[id] && OPC(DEF[id]) == SOP_VARIABLE)
   {
      memset(&p, 0, sizeof(p));
      p.var = id;
      p.type = VAR[id].type;
      return p;
   }
   return PTR[id];
}

/* Index times stride, as a scalar view. */
static view_t scaled_index(const view_t *idx, u32 stride)
{
   view_t s;
   if (idx->kind == VK_IMM)
      return imm1(idx->imm[0] * stride);
   if (stride == 1)
      return view_comp(idx, 0);
   if (!(stride & (stride - 1)))
   {
      u32 sh = 0;
      while ((1u << sh) < stride)
         sh++;
      s = imm1(sh);
      return alu2(OPC_ISHL, 1, src_sel(idx, 0), src_sel(&s, 0));
   }
   s = imm1(stride);
   {
      u32 r = new_vreg();
      inst_t *in = emit(OPC_IMUL, 2);
      in->o[0] = dst_null();
      in->o[1] = dst_reg(r, 1);
      in->o[2] = src_sel(idx, 0);
      in->o[3] = src_sel(&s, 0);
      in->nop = 4;
      return vreg_view(r, 1);
   }
}

/* A scalar view as a temp register component, for relative indexing. */
static void as_rel(const view_t *v, int *reg, u8 *comp)
{
   view_t s = view_comp(v, 0);
   if (s.kind != VK_REG)
   {
      u32 r = new_vreg();
      mov_to(r, 1, src_of(&s));
      s = vreg_view(r, 1);
   }
   *reg = (int)s.reg;
   *comp = s.swz[0];
}

static opnd_t x_opnd(u32 x, u32 slot, int rel, u8 relc)
{
   opnd_t o = opnd_special(OT_INDEXABLE_TEMP, 4, 2, x, slot);
   o.rel[1] = rel;
   o.relc[1] = relc;
   return o;
}

static u32 tgsm_slot_bytes(const ptr_t *p) { return p->bytes; }

/* Loads one value of type t through p into n slots. */
static void load_ptr(const ptr_t *pp, u32 t, view_t *out, u32 *nout)
{
   ptr_t p = *pp;
   var_t *v = &VAR[p.var];
   u32 n = type_nslots(t), i;
   *nout = n;
   switch (v->kind)
   {
      case VAR_REGS:
      case VAR_OUT:
         if (p.has_dyn)
            die("dynamic index into a register variable");
         for (i = 0; i < n; i++)
         {
            u32 nc;
            view_t src = vreg_view(v->base + p.slot + i, 4);
            u32 r = new_vreg();
            if (T[t].kind == TK_VEC || T[t].kind == TK_BOOL ||
                  T[t].kind == TK_INT || T[t].kind == TK_FLOAT)
               nc = type_ncomp(t);
            else
               nc = 4; /* aggregate: each slot as wide as a register */
            if (p.comp_valid)
            {
               src.swz[0] = (u8)p.comp;
               src.n = 1;
               nc = 1;
            }
            src.n = (u8)nc;
            mov_to(r, lanes(nc), src_of(&src));
            out[i] = vreg_view(r, nc);
         }
         break;
      case VAR_X:
      {
         int rel = -1;
         u8 relc = 0;
         if (p.has_dyn)
         {
            view_t si = scaled_index(&p.dyn, p.dyn_stride);
            as_rel(&si, &rel, &relc);
         }
         for (i = 0; i < n; i++)
         {
            u32 nc = (T[t].kind == TK_VEC) ? T[t].count : 4;
            u32 r = new_vreg();
            opnd_t s = x_opnd(v->base, p.slot + i, rel, relc);
            if (T[t].kind == TK_BOOL || T[t].kind == TK_INT ||
                  T[t].kind == TK_FLOAT)
               nc = 1;
            if (p.comp_valid)
            {
               s.swz[0] = s.swz[1] = s.swz[2] = s.swz[3] = (u8)p.comp;
               nc = 1;
            }
            mov_to(r, lanes(nc), s);
            out[i] = vreg_view(r, nc);
         }
         break;
      }
      case VAR_IN:
         if (p.has_dyn)
            die("dynamic index into an input");
         for (i = 0; i < n; i++)
         {
            view_t s;
            u32 nc = T[t].kind == TK_VEC ? T[t].count : 1;
            u8 ot = v->slotspecial[p.slot + i];
            memset(&s, 0, sizeof(s));
            s.kind = VK_SPECIAL;
            s.optype = ot;
            s.nidx = (ot == OT_INPUT) ? 1 : 0;
            s.reg = v->slotreg[p.slot + i];
            s.n = (u8)nc;
            s.swz[0] = 0; s.swz[1] = 1; s.swz[2] = 2; s.swz[3] = 3;
            if (p.comp_valid)
            {
               s.swz[0] = (u8)p.comp;
               s.n = 1;
            }
            if (ot == OT_INPUT && v->builtin == BI_FRAG_COORD + 1 &&
                  (p.comp_valid ? p.comp == 3 : nc == 4))
            {
               /* gl_FragCoord.w is 1/w; SV_Position.w is w. */
               u32 r = new_vreg();
               view_t one = imm1(0x3f800000u), wv = s;
               if (!p.comp_valid)
                  put_lanes(r, 0, &s);
               wv.swz[0] = 3;
               wv.n = 1;
               {
                  inst_t *in = emit(OPC_DIV, 1);
                  in->o[0] = dst_reg(r, p.comp_valid ? 1 : 8);
                  in->o[1] = src_sel(&one, 0);
                  in->o[2] = src_sel(&wv, 0);
                  in->nop = 3;
               }
               s = vreg_view(r, p.comp_valid ? 1 : 4);
            }
            if (ot == OT_THREAD_ID_IN_GROUP_FLAT)
            {
               s.n = 1;
               s.swz[0] = 0;
            }
            out[i] = s;
         }
         break;
      case VAR_CB:
      {
         mslot_t *ms = (mslot_t *)malloc((type_nslots(t) + 1) * sizeof(mslot_t));
         u32 k = 0;
         int rel = -1;
         u8 relc = 0;
         int comp_dyn = 0;
         view_t compv;
         mem_layout(t, 0, ms, &k, 0);
         if (p.has_dyn)
         {
            if ((p.dyn_stride & 15) == 0)
            {
               view_t si = scaled_index(&p.dyn, p.dyn_stride / 16);
               as_rel(&si, &rel, &relc);
            }
            else
            {
               /* Byte offset -> row and component. */
               view_t bo = scaled_index(&p.dyn, p.dyn_stride), c4, sh;
               if ((p.bytes & 3) || k != 1 || ms[0].n != 1)
                  die("dynamic sub-row buffer index on a vector");
               {
                  view_t off = imm1(p.bytes);
                  bo = alu2(OPC_IADD, 1, src_sel(&bo, 0), src_sel(&off, 0));
               }
               sh = imm1(4);
               {
                  view_t row = alu2(OPC_USHR, 1, src_sel(&bo, 0), src_sel(&sh, 0));
                  as_rel(&row, &rel, &relc);
               }
               c4 = imm1(12);
               compv = alu2(OPC_AND, 1, src_sel(&bo, 0), src_sel(&c4, 0));
               comp_dyn = 1;
               p.bytes = 0;
            }
            CB_DYN[v->base] = 1;
         }
         for (i = 0; i < k; i++)
         {
            u32 b = p.bytes + ms[i].bytes, row = b >> 4, c = (b & 15) >> 2;
            u32 rows_needed = ((b + ms[i].n * 4) + 15) >> 4;
            if (rows_needed > CB_SIZE[v->base] && !p.has_dyn)
               CB_SIZE[v->base] = rows_needed;
            if (comp_dyn)
            {
               /* Pick the component the byte offset names. */
               u32 r = new_vreg(), j;
               opnd_t rowo = opnd_special(OT_CB, 4, 2, v->base, 0);
               view_t rv = vreg_view(r, 4);
               rowo.rel[1] = rel;
               rowo.relc[1] = relc;
               mov_to(r, 0xf, rowo);
               {
                  view_t res = view_comp(&rv, 3);
                  for (j = 0; j < 3; j++)
                  {
                     view_t cj = imm1(j * 4), eqv, cc;
                     eqv = alu2(OPC_IEQ, 1, src_sel(&compv, 0), src_sel(&cj, 0));
                     cc = view_comp(&rv, j);
                     res = alu3(OPC_MOVC, 1, src_sel(&eqv, 0), src_sel(&cc, 0),
                           src_sel(&res, 0));
                  }
                  out[i] = res;
               }
               continue;
            }
            if (c + ms[i].n > 4)
               die("buffer vector crosses a 16-byte row");
            if (rel >= 0)
            {
               u32 r = new_vreg(), j;
               opnd_t so = opnd_special(OT_CB, 4, 2, v->base, row);
               so.rel[1] = rel;
               so.relc[1] = relc;
               for (j = 0; j < 4; j++)
                  so.swz[j] = (u8)(c + (j < ms[i].n ? j : ms[i].n - 1));
               mov_to(r, lanes(ms[i].n), so);
               out[i] = vreg_view(r, ms[i].n);
            }
            else
            {
               view_t s;
               u32 j;
               memset(&s, 0, sizeof(s));
               s.kind = VK_SPECIAL;
               s.optype = OT_CB;
               s.nidx = 2;
               s.reg = v->base;
               s.idx1 = row;
               s.n = (u8)ms[i].n;
               for (j = 0; j < 4; j++)
                  s.swz[j] = (u8)(c + (j < ms[i].n ? j : ms[i].n - 1));
               out[i] = s;
            }
         }
         *nout = k;
         free(ms);
         break;
      }
      case VAR_TGSM:
      {
         view_t idx;
         u32 nc = T[t].kind == TK_VEC ? T[t].count : 1, r = new_vreg();
         inst_t *in;
         if (n != 1)
            die("aggregate load from shared memory");
         if (p.has_dyn)
         {
            view_t base = imm1(p.slot);
            idx = p.slot ? alu2(OPC_IADD, 1, src_sel(&p.dyn, 0), src_sel(&base, 0))
               : view_comp(&p.dyn, 0);
         }
         else
            idx = imm1(p.slot);
         {
            view_t bo = imm1(tgsm_slot_bytes(&p));
            in = emit(OPC_LD_STRUCTURED, 1);
            in->o[0] = dst_reg(r, lanes(nc));
            in->o[1] = src_sel(&idx, 0);
            in->o[2] = src_sel(&bo, 0);
            in->o[3] = opnd_special(OT_TGSM, 4, 1, v->base, 0);
            in->nop = 4;
         }
         out[0] = vreg_view(r, nc);
         break;
      }
      case VAR_RAW:
      {
         view_t bo = imm1(p.bytes);
         u32 nc = T[t].kind == TK_VEC ? T[t].count : 1, r = new_vreg();
         inst_t *in;
         if (n != 1)
            die("aggregate load from a storage buffer");
         if (p.has_dyn)
         {
            view_t d = scaled_index(&p.dyn, p.dyn_stride);
            bo = alu2(OPC_IADD, 1, src_sel(&d, 0), src_sel(&bo, 0));
         }
         in = emit(OPC_LD_RAW, 1);
         in->o[0] = dst_reg(r, lanes(nc));
         in->o[1] = src_sel(&bo, 0);
         in->o[2] = opnd_special(OT_UAV, 4, 1, v->base, 0);
         in->nop = 3;
         out[0] = vreg_view(r, nc);
         break;
      }
      default:
         die("load from an unsupported variable");
   }
}

static void store_ptr(const ptr_t *pp, const view_t *val, u32 nval)
{
   ptr_t p = *pp;
   var_t *v = &VAR[p.var];
   u32 i;
   switch (v->kind)
   {
      case VAR_DROP:
         return;
      case VAR_REGS:
      case VAR_OUT:
         if (p.has_dyn)
            die("dynamic index into a register variable");
         for (i = 0; i < nval; i++)
         {
            if (p.comp_valid)
               mov_to(v->base + p.slot + i, 1u << p.comp,
                     shifted(src_of(&val[i]), p.comp));
            else
               put_lanes(v->base + p.slot + i, 0, &val[i]);
         }
         return;
      case VAR_X:
      {
         int rel = -1;
         u8 relc = 0;
         if (p.has_dyn)
         {
            view_t si = scaled_index(&p.dyn, p.dyn_stride);
            as_rel(&si, &rel, &relc);
         }
         for (i = 0; i < nval; i++)
         {
            inst_t *in = emit(OPC_MOV, 0);
            in->o[0] = x_opnd(v->base, p.slot + i, rel, relc);
            in->o[0].mode = 0;
            if (p.comp_valid)
            {
               in->o[0].mask = (u8)(1u << p.comp);
               in->o[1] = shifted(src_of(&val[i]), p.comp);
            }
            else
            {
               in->o[0].mask = (u8)lanes(val[i].n);
               in->o[1] = src_of(&val[i]);
            }
            in->nop = 2;
         }
         return;
      }
      case VAR_TGSM:
      {
         view_t idx, bo = imm1(p.bytes);
         inst_t *in;
         if (nval != 1)
            die("aggregate store to shared memory");
         if (p.has_dyn)
         {
            view_t base = imm1(p.slot);
            idx = p.slot ? alu2(OPC_IADD, 1, src_sel(&p.dyn, 0), src_sel(&base, 0))
               : view_comp(&p.dyn, 0);
         }
         else
            idx = imm1(p.slot);
         in = emit(OPC_STORE_STRUCTURED, 0);
         in->o[0] = opnd_special(OT_TGSM, 4, 1, v->base, 0);
         in->o[0].mode = 0;
         in->o[0].mask = (u8)lanes(val[0].n);
         in->o[1] = src_sel(&idx, 0);
         in->o[2] = src_sel(&bo, 0);
         in->o[3] = src_of(&val[0]);
         in->nop = 4;
         return;
      }
      case VAR_RAW:
      {
         view_t bo = imm1(p.bytes);
         inst_t *in;
         if (nval != 1)
            die("aggregate store to a storage buffer");
         if (p.has_dyn)
         {
            view_t d = scaled_index(&p.dyn, p.dyn_stride);
            bo = alu2(OPC_IADD, 1, src_sel(&d, 0), src_sel(&bo, 0));
         }
         in = emit(OPC_STORE_RAW, 0);
         in->o[0] = opnd_special(OT_UAV, 4, 1, v->base, 0);
         in->o[0].mode = 0;
         in->o[0].mask = (u8)lanes(val[0].n);
         in->o[1] = src_sel(&bo, 0);
         in->o[2] = src_of(&val[0]);
         in->nop = 3;
         return;
      }
      default:
         die("store to an unsupported variable");
   }
}

/* ---------------------------------------------------------------- */
/* Instructions                                                      */

static view_t V(u32 id) { return val1(id); }

static unsigned NCt(u32 type) { return T[type].kind == TK_VEC ? T[type].count : 1; }

static view_t bin(u32 opc, u32 type, u32 a, u32 b)
{
   view_t va = V(a), vb = V(b);
   return alu2(opc, NCt(type), src_of(&va), src_of(&vb));
}

static view_t bin_swapped(u32 opc, u32 type, u32 a, u32 b)
{
   return bin(opc, type, b, a);
}

static view_t un(u32 opc, u32 type, u32 a)
{
   view_t va = V(a);
   return alu1(opc, NCt(type), src_of(&va));
}

static view_t fconst(float f, unsigned n)
{
   u32 b[4];
   unsigned i;
   memcpy(&b[0], &f, 4);
   for (i = 1; i < 4; i++)
      b[i] = b[0];
   return imm_view(b, n);
}

static view_t uconst(u32 u, unsigned n)
{
   u32 b[4];
   b[0] = b[1] = b[2] = b[3] = u;
   return imm_view(b, n);
}

/* Reduce lanes with an op (any/all). */
static view_t reduce(u32 opc, const view_t *v)
{
   view_t acc = view_comp(v, 0);
   unsigned i;
   for (i = 1; i < v->n; i++)
   {
      view_t c = view_comp(v, i);
      acc = alu2(opc, 1, src_sel(&acc, 0), src_sel(&c, 0));
   }
   return acc;
}

static view_t f_mad(unsigned n, const view_t *a, const view_t *b, const view_t *c)
{
   return alu3(OPC_MAD, n, src_of(a), src_of(b), src_of(c));
}

/* atan2(y, x): Mesa's polynomial on [0, 1] (what its Vulkan drivers
 * compute), then the octant put back. */
static view_t f_atan2(unsigned n, const view_t *y, const view_t *x)
{
   view_t ax, ay, mn, mx, t, t2, p, c0, c1, c2, c3, c4, swap, pi2, pi, zero, r, ltx, lty;
   ax = alu1(OPC_MOV, n, src_abs(x));
   ay = alu1(OPC_MOV, n, src_abs(y));
   mn = alu2(OPC_MIN, n, src_of(&ax), src_of(&ay));
   mx = alu2(OPC_MAX, n, src_of(&ax), src_of(&ay));
   t = alu2(OPC_DIV, n, src_of(&mn), src_of(&mx));
   t2 = alu2(OPC_MUL, n, src_of(&t), src_of(&t));
   c0 = fconst(-0.0121323213f, n);
   c1 = fconst(0.0536813784f, n);
   c2 = fconst(-0.1173503195f, n);
   c3 = fconst(0.1938924977f, n);
   c4 = fconst(-0.3326756418f, n);
   p = f_mad(n, &t2, &c0, &c1);
   p = f_mad(n, &p, &t2, &c2);
   p = f_mad(n, &p, &t2, &c3);
   p = f_mad(n, &p, &t2, &c4);
   {
      view_t one = fconst(0.9999793128f, n);
      p = f_mad(n, &p, &t2, &one);
   }
   r = alu2(OPC_MUL, n, src_of(&p), src_of(&t));
   pi2 = fconst(1.5707963268f, n);
   pi = fconst(3.1415926536f, n);
   zero = fconst(0.0f, n);
   swap = alu2(OPC_LT, n, src_of(&ax), src_of(&ay));
   {
      view_t alt = alu2(OPC_ADD, n, src_of(&pi2), src_neg(&r));
      r = alu3(OPC_MOVC, n, src_of(&swap), src_of(&alt), src_of(&r));
   }
   ltx = alu2(OPC_LT, n, src_of(x), src_of(&zero));
   {
      view_t alt = alu2(OPC_ADD, n, src_of(&pi), src_neg(&r));
      r = alu3(OPC_MOVC, n, src_of(&ltx), src_of(&alt), src_of(&r));
   }
   lty = alu2(OPC_LT, n, src_of(y), src_of(&zero));
   {
      view_t alt = alu1(OPC_MOV, n, src_neg(&r));
      r = alu3(OPC_MOVC, n, src_of(&lty), src_of(&alt), src_of(&r));
   }
   return r;
}

static view_t f_dot(unsigned n, const view_t *a, const view_t *b)
{
   u32 opc = n == 2 ? OPC_DP2 : (n == 3 ? OPC_DP3 : OPC_DP4);
   if (n == 1)
      return alu2(OPC_MUL, 1, src_of(a), src_of(b));
   return alu2(opc, 1, src_of(a), src_of(b));
}

/* Matrix inverse of a constant-shaped 2x2/3x3/4x4 (columns). */
static void mat_inverse(const view_t *m, unsigned n, view_t *out)
{
   unsigned i, j;
   float c[4][4];
   (void)c;
   if (n == 2)
   {
      view_t a = view_comp(&m[0], 0), b = view_comp(&m[0], 1);
      view_t cc = view_comp(&m[1], 0), d = view_comp(&m[1], 1);
      view_t det = alu2(OPC_MUL, 1, src_sel(&a, 0), src_sel(&d, 0)), inv, r0, r1;
      det = alu3(OPC_MAD, 1, src_neg(&b), src_sel(&cc, 0), src_sel(&det, 0));
      {
         view_t one = fconst(1.0f, 1);
         inv = alu2(OPC_DIV, 1, src_sel(&one, 0), src_sel(&det, 0));
      }
      r0 = vreg_view(new_vreg(), 2);
      r1 = vreg_view(new_vreg(), 2);
      mov_to(r0.reg, 1, src_sel(&d, 0));
      mov_to(r0.reg, 2, shifted(src_neg(&b), 1));
      mov_to(r1.reg, 1, src_neg(&cc));
      mov_to(r1.reg, 2, shifted(src_sel(&a, 0), 1));
      out[0] = alu2(OPC_MUL, 2, src_of(&r0), src_sel(&inv, 0));
      out[1] = alu2(OPC_MUL, 2, src_of(&r1), src_sel(&inv, 0));
      return;
   }
   if (n == 3)
   {
      /* inverse = adjugate / det; adj columns from cross products of rows.
       * With columns c0 c1 c2: rows of the inverse are cross(c1,c2),
       * cross(c2,c0), cross(c0,c1), divided by det = dot(c0, cross(c1,c2)). */
      view_t r[3], det, inv, one = fconst(1.0f, 1);
      for (i = 0; i < 3; i++)
      {
         const view_t *a = &m[(i + 1) % 3], *b = &m[(i + 2) % 3];
         view_t ayzx = *a, bzxy = *b, azxy = *a, byzx = *b, t;
         if (a->kind == VK_IMM || b->kind == VK_IMM)
         {
            /* Copy constants to registers so they can be swizzled. */
            u32 ra = new_vreg(), rb = new_vreg();
            put_lanes(ra, 0, a);
            put_lanes(rb, 0, b);
            ayzx = vreg_view(ra, 3); azxy = ayzx;
            bzxy = vreg_view(rb, 3); byzx = bzxy;
         }
         ayzx.swz[0] = azxy.swz[1]; /* placeholders, fixed below */
         {
            u8 sa[3], sb[3];
            for (j = 0; j < 3; j++)
            {
               sa[j] = (ayzx.kind == VK_REG || ayzx.kind == VK_SPECIAL) ? azxy.swz[j] : (u8)j;
               sb[j] = (bzxy.kind == VK_REG || bzxy.kind == VK_SPECIAL) ? byzx.swz[j] : (u8)j;
            }
            ayzx.swz[0] = sa[1]; ayzx.swz[1] = sa[2]; ayzx.swz[2] = sa[0];
            bzxy.swz[0] = sb[2]; bzxy.swz[1] = sb[0]; bzxy.swz[2] = sb[1];
            azxy.swz[0] = sa[2]; azxy.swz[1] = sa[0]; azxy.swz[2] = sa[1];
            byzx.swz[0] = sb[1]; byzx.swz[1] = sb[2]; byzx.swz[2] = sb[0];
         }
         t = alu2(OPC_MUL, 3, src_of(&azxy), src_of(&byzx));
         r[i] = alu3(OPC_MAD, 3, src_of(&ayzx), src_of(&bzxy), src_neg(&t));
      }
      det = f_dot(3, &m[0], &r[0]);
      inv = alu2(OPC_DIV, 1, src_sel(&one, 0), src_sel(&det, 0));
      for (i = 0; i < 3; i++)
         r[i] = alu2(OPC_MUL, 3, src_of(&r[i]), src_sel(&inv, 0));
      /* r[i] are the rows of the inverse; transpose into columns. */
      for (j = 0; j < 3; j++)
      {
         u32 col = new_vreg();
         for (i = 0; i < 3; i++)
            mov_to(col, 1u << i, shifted(src_sel(&r[i], j), i));
         out[j] = vreg_view(col, 3);
      }
      return;
   }
   die("matrix inverse of this size");
}

static void ext_inst(size_t at)
{
   u32 type = W[at + 1], id = W[at + 2], inst = W[at + 4];
   const u32 *a = &W[at + 5];
   unsigned n = NCt(type);
   view_t r, x, y, z;
   if (inst == G_MATRIX_INVERSE)
   {
      view_t out[4];
      mat_inverse(value_of(a[0]), T[type].count, out);
      set_value(id, out, T[type].count);
      return;
   }
   x = V(a[0]);
   switch (inst)
   {
      case G_ROUND: case G_ROUND_EVEN: r = alu1(OPC_ROUND_NE, n, src_of(&x)); break;
      case G_TRUNC: r = alu1(OPC_ROUND_Z, n, src_of(&x)); break;
      case G_FLOOR: r = alu1(OPC_ROUND_NI, n, src_of(&x)); break;
      case G_CEIL: r = alu1(OPC_ROUND_PI, n, src_of(&x)); break;
      case G_FRACT: r = alu1(OPC_FRC, n, src_of(&x)); break;
      case G_FABS: r = alu1(OPC_MOV, n, src_abs(&x)); break;
      case G_SABS: r = alu2(OPC_IMAX, n, src_of(&x), src_ineg(&x)); break;
      case G_FSIGN:
      {
         view_t zero = fconst(0.0f, n), pos, neg, one = fconst(1.0f, n),
                mone = fconst(-1.0f, n);
         pos = alu2(OPC_LT, n, src_of(&zero), src_of(&x));
         neg = alu2(OPC_LT, n, src_of(&x), src_of(&zero));
         r = alu3(OPC_MOVC, n, src_of(&neg), src_of(&mone), src_of(&zero));
         r = alu3(OPC_MOVC, n, src_of(&pos), src_of(&one), src_of(&r));
         break;
      }
      case G_SSIGN:
      {
         view_t zero = uconst(0, n), pos, neg, one = uconst(1, n),
                mone = uconst(0xffffffffu, n);
         pos = alu2(OPC_ILT, n, src_of(&zero), src_of(&x));
         neg = alu2(OPC_ILT, n, src_of(&x), src_of(&zero));
         r = alu3(OPC_MOVC, n, src_of(&neg), src_of(&mone), src_of(&zero));
         r = alu3(OPC_MOVC, n, src_of(&pos), src_of(&one), src_of(&r));
         break;
      }
      case G_RADIANS: { view_t k = fconst(0.01745329252f, n); r = alu2(OPC_MUL, n, src_of(&x), src_of(&k)); break; }
      case G_DEGREES: { view_t k = fconst(57.29577951f, n); r = alu2(OPC_MUL, n, src_of(&x), src_of(&k)); break; }
      case G_SIN: case G_COS:
      {
         u32 rr = new_vreg();
         inst_t *in = emit(OPC_SINCOS, 2);
         in->o[0] = inst == G_SIN ? dst_reg(rr, lanes(n)) : dst_null();
         in->o[1] = inst == G_COS ? dst_reg(rr, lanes(n)) : dst_null();
         in->o[2] = src_of(&x);
         in->nop = 3;
         r = vreg_view(rr, n);
         break;
      }
      case G_ATAN2: y = V(a[1]); r = f_atan2(n, &x, &y); break;
      case G_POW:
         y = V(a[1]);
         r = alu1(OPC_LOG, n, src_of(&x));
         r = alu2(OPC_MUL, n, src_of(&r), src_of(&y));
         r = alu1(OPC_EXP, n, src_of(&r));
         break;
      case G_EXP:
      {
         view_t k = fconst(1.4426950409f, n);
         r = alu2(OPC_MUL, n, src_of(&x), src_of(&k));
         r = alu1(OPC_EXP, n, src_of(&r));
         break;
      }
      case G_LOG:
      {
         view_t k = fconst(0.6931471806f, n);
         r = alu1(OPC_LOG, n, src_of(&x));
         r = alu2(OPC_MUL, n, src_of(&r), src_of(&k));
         break;
      }
      case G_EXP2: r = alu1(OPC_EXP, n, src_of(&x)); break;
      case G_LOG2: r = alu1(OPC_LOG, n, src_of(&x)); break;
      case G_SQRT: r = alu1(OPC_SQRT, n, src_of(&x)); break;
      case G_INVERSE_SQRT: r = alu1(OPC_RSQ, n, src_of(&x)); break;
      case G_FMIN: y = V(a[1]); r = alu2(OPC_MIN, n, src_of(&x), src_of(&y)); break;
      case G_FMAX: y = V(a[1]); r = alu2(OPC_MAX, n, src_of(&x), src_of(&y)); break;
      case G_UMIN: y = V(a[1]); r = alu2(OPC_UMIN, n, src_of(&x), src_of(&y)); break;
      case G_UMAX: y = V(a[1]); r = alu2(OPC_UMAX, n, src_of(&x), src_of(&y)); break;
      case G_SMIN: y = V(a[1]); r = alu2(OPC_IMIN, n, src_of(&x), src_of(&y)); break;
      case G_SMAX: y = V(a[1]); r = alu2(OPC_IMAX, n, src_of(&x), src_of(&y)); break;
      case G_FCLAMP:
         y = V(a[1]); z = V(a[2]);
         r = alu2(OPC_MAX, n, src_of(&x), src_of(&y));
         r = alu2(OPC_MIN, n, src_of(&r), src_of(&z));
         break;
      case G_UCLAMP:
         y = V(a[1]); z = V(a[2]);
         r = alu2(OPC_UMAX, n, src_of(&x), src_of(&y));
         r = alu2(OPC_UMIN, n, src_of(&r), src_of(&z));
         break;
      case G_SCLAMP:
         y = V(a[1]); z = V(a[2]);
         r = alu2(OPC_IMAX, n, src_of(&x), src_of(&y));
         r = alu2(OPC_IMIN, n, src_of(&r), src_of(&z));
         break;
      case G_FMIX:
      {
         view_t d;
         y = V(a[1]); z = V(a[2]);
         d = alu2(OPC_ADD, n, src_of(&y), src_neg(&x));
         r = alu3(OPC_MAD, n, src_of(&d), src_of(&z), src_of(&x));
         break;
      }
      case G_STEP:
      {
         view_t one = fconst(1.0f, n);
         y = V(a[1]);
         r = alu2(OPC_GE, n, src_of(&y), src_of(&x));
         r = alu2(OPC_AND, n, src_of(&r), src_of(&one));
         break;
      }
      case G_SMOOTH_STEP:
      {
         view_t d, t, k3 = fconst(3.0f, n), km2 = fconst(-2.0f, n), u;
         y = V(a[1]); z = V(a[2]);
         d = alu2(OPC_ADD, n, src_of(&y), src_neg(&x));
         t = alu2(OPC_ADD, n, src_of(&z), src_neg(&x));
         SATURATE_NEXT = 1;
         t = alu2(OPC_DIV, n, src_of(&t), src_of(&d));
         SATURATE_NEXT = 0;
         u = alu3(OPC_MAD, n, src_of(&t), src_of(&km2), src_of(&k3));
         r = alu2(OPC_MUL, n, src_of(&t), src_of(&t));
         r = alu2(OPC_MUL, n, src_of(&r), src_of(&u));
         break;
      }
      case G_LENGTH:
      {
         unsigned xn = x.n;
         r = f_dot(xn, &x, &x);
         r = alu1(OPC_SQRT, 1, src_sel(&r, 0));
         break;
      }
      case G_NORMALIZE:
      {
         view_t d = f_dot(n, &x, &x);
         d = alu1(OPC_RSQ, 1, src_sel(&d, 0));
         r = alu2(OPC_MUL, n, src_of(&x), src_sel(&d, 0));
         break;
      }
      default:
         fprintf(stderr, "GLSL.std.450 %u\n", inst);
         die("unsupported extended instruction");
         return;
   }
   set_value1(id, r);
}

/* Signed division: |a| / |b| with the sign of a ^ b. */
static view_t sdiv(unsigned n, const view_t *a, const view_t *b)
{
   view_t aa = alu2(OPC_IMAX, n, src_of(a), src_ineg(a));
   view_t ab = alu2(OPC_IMAX, n, src_of(b), src_ineg(b));
   view_t q, s, zero = uconst(0, n), nq;
   u32 r = new_vreg();
   inst_t *in = emit(OPC_UDIV, 2);
   in->o[0] = dst_reg(r, lanes(n));
   in->o[1] = dst_null();
   in->o[2] = src_of(&aa);
   in->o[3] = src_of(&ab);
   in->nop = 4;
   q = vreg_view(r, n);
   s = alu2(OPC_XOR, n, src_of(a), src_of(b));
   s = alu2(OPC_ILT, n, src_of(&s), src_of(&zero));
   nq = alu1(OPC_INEG, n, src_of(&q));
   return alu3(OPC_MOVC, n, src_of(&s), src_of(&nq), src_of(&q));
}

static void res_from(u32 id, u32 var)
{
   var_t *v = &VAR[var];
   size_t at = DEF[var];
   u32 type = T[W[at + 1]].elem;
   RES[id].kind = (v->builtin & 0x80000000u) || UAV_USED[v->base] ? RK_UAV : RK_TEX;
   if (T[type].kind == TK_SIMAGE)
   {
      RES[id].sampler = v->base + 1;
      type = T[type].elem;
   }
   if (W[T[type].at + 3] == 6)
      RES[id].kind = RK_SUBPASS;
   else if (W[T[type].at + 7] == 2)
      RES[id].kind = RK_UAV;
   else
      RES[id].kind = RK_TEX;
   RES[id].type = type;
   RES[id].slot = v->base;
}

static opnd_t res_opnd(const res_t *r)
{
   if (r->kind == RK_UAV)
      return opnd_special(OT_UAV, 4, 1, r->slot, 0);
   return opnd_special(OT_RESOURCE, 4, 1, r->slot, 0);
}

static opnd_t samp_opnd(const res_t *r)
{
   opnd_t o = opnd_special(OT_SAMPLER, 0, 1, r->sampler - 1, 0);
   return o;
}

/* int4 coordinate with lane 3 = lod (or 0). */
static view_t coord4(const view_t *c, const view_t *lod)
{
   u32 r = new_vreg();
   view_t z = uconst(0, 1);
   put_lanes(r, 0, c);
   if (c->n < 3)
      mov_to(r, lanes(3) & ~lanes(c->n), src_sel(&z, 0));
   mov_to(r, 8, shifted(src_sel(lod ? lod : &z, 0), 3));
   return vreg_view(r, 4);
}

static u32 sample_offsets(u32 mask, const u32 *ops, unsigned *k)
{
   /* ImageOperands: Bias 1, Lod 2, Grad 4, ConstOffset 8, Offset 16,
    * ConstOffsets 32, Sample 64. The ext token takes ConstOffset. */
   (void)mask; (void)ops; (void)k;
   return 0;
}

static void image_op(size_t at)
{
   u32 op = OPC(at), n = WC(at);
   u32 type = W[at + 1], id = W[at + 2];
   unsigned nres = NCt(type);
   res_t *rs = &RES[W[at + 3]];
   view_t coord, lod, sample, ddx, ddy, bias;
   u32 mask = 0, k = 5, offs = 0;
   int have_lod = 0, have_sample = 0, have_grad = 0, have_bias = 0, have_off = 0;
   u32 r = new_vreg(), res_rt;
   inst_t *in;

   if (op == SOP_IMAGE_QUERY_SAMPLES)
   {
      in = emit(OPC_SAMPLE_INFO, 1);
      in->ctl = 1u << 11;
      in->o[0] = dst_reg(r, 1);
      in->o[1] = res_opnd(rs);
      in->o[1].mode = 2;
      in->o[1].swz[0] = 0;
      in->nop = 2;
      set_value1(id, vreg_view(r, 1));
      return;
   }
   if (op == SOP_IMAGE_QUERY_SIZE || op == SOP_IMAGE_QUERY_SIZE_LOD)
   {
      view_t l = op == SOP_IMAGE_QUERY_SIZE_LOD ? V(W[at + 4]) : uconst(0, 1);
      in = emit(OPC_RESINFO, 1);
      in->ctl = 2u << 11;   /* uint */
      in->o[0] = dst_reg(r, lanes(nres));
      in->o[1] = src_sel(&l, 0);
      in->o[2] = res_opnd(rs);
      in->nop = 3;
      set_value1(id, vreg_view(r, nres));
      return;
   }
   if (op == SOP_IMAGE_QUERY_LOD)
   {
      coord = V(W[at + 4]);
      in = emit(OPC_LOD, 1);
      in->o[0] = dst_reg(r, 3);
      in->o[1] = src_of(&coord);
      in->o[2] = res_opnd(rs);
      in->o[3] = samp_opnd(rs);
      in->nop = 4;
      set_value1(id, vreg_view(r, 2));
      return;
   }
   if (op == SOP_IMAGE_WRITE)
   {
      view_t c = V(W[at + 2]), val = V(W[at + 3]);
      rs = &RES[W[at + 1]];
      if (rs->kind != RK_UAV)
         die("image write to a texture");
      {
         view_t c4 = coord4(&c, NULL);
         view_t v4;
         if (val.n != 4)
         {
            u32 rv = new_vreg();
            put_lanes(rv, 0, &val);
            v4 = vreg_view(rv, 4);
         }
         else
            v4 = val;
         in = emit(OPC_STORE_UAV_TYPED, 0);
         in->o[0] = res_opnd(rs);
         in->o[0].mode = 0;
         in->o[0].mask = 0xf;
         in->o[1] = src_of(&c4);
         in->o[2] = src_of(&v4);
         in->nop = 3;
      }
      return;
   }

   coord = V(W[at + 4]);
   if (n > 5)
   {
      mask = W[at + 5];
      k = 6;
      if (mask & 1) { bias = V(W[at + k++]); have_bias = 1; }
      if (mask & 2) { lod = V(W[at + k++]); have_lod = 1; }
      if (mask & 4) { ddx = V(W[at + k++]); ddy = V(W[at + k++]); have_grad = 1; }
      if (mask & 8)
      {
         view_t o = V(W[at + k++]);
         unsigned i;
         if (o.kind != VK_IMM)
            die("ConstOffset not constant");
         for (i = 0; i < o.n; i++)
            offs |= (o.imm[i] & 0xfu) << (9 + 4 * i);
         have_off = 1;
      }
      if (mask & 16)
         die("non-constant texel offset");
      if (mask & 64) { sample = V(W[at + k++]); have_sample = 1; }
      if (mask & ~(1u | 2u | 4u | 8u | 64u))
         die("unsupported image operand");
   }
   (void)sample_offsets;
   (void)have_bias;
   res_rt = 0;

   switch (op)
   {
      case SOP_IMAGE_FETCH:
      case SOP_IMAGE_READ:
         if (rs->kind == RK_SUBPASS)
         {
            /* subpassLoad: the texel under this pixel (and sample). */
            view_t pos, ip, c4;
            int ms = W[T[rs->type].at + 6] != 0;
            memset(&pos, 0, sizeof(pos));
            pos.kind = VK_SPECIAL; pos.optype = OT_INPUT; pos.nidx = 1;
            pos.reg = 0; pos.n = 2; pos.swz[0] = 0; pos.swz[1] = 1;
            ip = alu1(OPC_FTOI, 2, src_of(&pos));
            c4 = coord4(&ip, NULL);
            if (ms)
            {
               view_t si;
               memset(&si, 0, sizeof(si));
               si.kind = VK_SPECIAL; si.optype = OT_INPUT; si.nidx = 1;
               si.reg = 31; si.n = 1;
               in = emit(OPC_LD_MS, 1);
               in->o[0] = dst_reg(r, lanes(nres));
               in->o[1] = src_of(&c4);
               in->o[2] = res_opnd(rs);
               in->o[3] = src_sel(&si, 0);
               in->nop = 4;
            }
            else
            {
               in = emit(OPC_LD, 1);
               in->o[0] = dst_reg(r, lanes(nres));
               in->o[1] = src_of(&c4);
               in->o[2] = res_opnd(rs);
               in->nop = 3;
            }
            break;
         }
         if (rs->kind == RK_UAV)
         {
            view_t c4 = coord4(&coord, NULL);
            in = emit(OPC_LD_UAV_TYPED, 1);
            in->o[0] = dst_reg(r, lanes(nres));
            in->o[1] = src_of(&c4);
            in->o[2] = res_opnd(rs);
            in->nop = 3;
            if (UAV_RT[rs->slot])
            {
               /* Loads other than R32 need the extended format set. */
               size_t ia = T[rs->type].at;
               u32 fmt = W[ia + 8];
               if (fmt != 33 && fmt != 21 && fmt != 3)
                  USE_FLAGS_UAV_LOAD_EXT = 1;
            }
            break;
         }
         {
            u32 dim = W[T[rs->type].at + 3];
            int ms = W[T[rs->type].at + 6] != 0;
            view_t c4;
            if (dim == 5)
            {
               in = emit(OPC_LD, 1);
               in->o[0] = dst_reg(r, lanes(nres));
               in->o[1] = src_sel(&coord, 0);
               in->o[2] = res_opnd(rs);
               in->nop = 3;
               break;
            }
            c4 = coord4(&coord, (have_lod && !ms) ? &lod : NULL);
            in = emit(ms ? OPC_LD_MS : OPC_LD, 1);
            in->o[0] = dst_reg(r, lanes(nres));
            in->o[1] = src_of(&c4);
            in->o[2] = res_opnd(rs);
            if (ms)
            {
               if (!have_sample)
                  die("multisampled fetch without a sample");
               in->o[3] = src_sel(&sample, 0);
               in->nop = 4;
            }
            else
               in->nop = 3;
            if (have_off)
            {
               in->has_ext = 1;
               in->ext = 1 | offs;
            }
         }
         break;
      case SOP_IMAGE_SAMPLE_EXPLICIT_LOD:
         if (have_grad)
         {
            in = emit(OPC_SAMPLE_D, 1);
            in->o[0] = dst_reg(r, lanes(nres));
            in->o[1] = src_of(&coord);
            in->o[2] = res_opnd(rs);
            in->o[3] = samp_opnd(rs);
            in->o[4] = src_of(&ddx);
            in->o[5] = src_of(&ddy);
            in->nop = 6;
         }
         else
         {
            in = emit(OPC_SAMPLE_L, 1);
            in->o[0] = dst_reg(r, lanes(nres));
            in->o[1] = src_of(&coord);
            in->o[2] = res_opnd(rs);
            in->o[3] = samp_opnd(rs);
            in->o[4] = src_sel(&lod, 0);
            in->nop = 5;
         }
         if (have_off)
         {
            in->has_ext = 1;
            in->ext = 1 | offs;
         }
         break;
      case SOP_IMAGE_SAMPLE_IMPLICIT_LOD:
         if (have_bias)
         {
            in = emit(OPC_SAMPLE_B, 1);
            in->o[4] = src_sel(&bias, 0);
            in->nop = 5;
         }
         else
         {
            in = emit(OPC_SAMPLE, 1);
            in->nop = 4;
         }
         in->o[0] = dst_reg(r, lanes(nres));
         in->o[1] = src_of(&coord);
         in->o[2] = res_opnd(rs);
         in->o[3] = samp_opnd(rs);
         if (have_off)
         {
            in->has_ext = 1;
            in->ext = 1 | offs;
         }
         break;
      default:
         die("unsupported image instruction");
   }
   (void)res_rt;
   set_value1(id, vreg_view(r, nres));
}

/* Vector shuffle / construct helpers: build a vector from component
 * views, as an alias when they are all lanes of one register. */
static view_t gather(const view_t *comps, unsigned n)
{
   unsigned i;
   int alias = 1, allimm = 1;
   view_t r;
   for (i = 0; i < n; i++)
   {
      if (comps[i].kind != VK_IMM)
         allimm = 0;
      if (comps[i].kind == VK_IMM || comps[i].kind != comps[0].kind ||
            comps[i].reg != comps[0].reg || comps[i].optype != comps[0].optype ||
            comps[i].idx1 != comps[0].idx1 || comps[i].nidx != comps[0].nidx)
         alias = 0;
   }
   if (allimm)
   {
      u32 v[4];
      for (i = 0; i < n; i++)
         v[i] = comps[i].imm[0];
      return imm_view(v, n);
   }
   if (alias && (comps[0].kind == VK_REG || comps[0].kind == VK_SPECIAL) &&
         comps[0].optype != OT_THREAD_ID_IN_GROUP_FLAT)
   {
      r = comps[0];
      r.n = (u8)n;
      for (i = 0; i < n; i++)
         r.swz[i] = comps[i].swz[0];
      return r;
   }
   {
      u32 reg = new_vreg();
      for (i = 0; i < n; i++)
         mov_to(reg, 1u << i, shifted(src_sel(&comps[i], 0), i));
      return vreg_view(reg, n);
   }
}

static void translate(size_t at)
{
   u32 op = OPC(at), n = WC(at);
   u32 type = n > 1 ? W[at + 1] : 0, id = n > 2 ? W[at + 2] : 0;
   view_t r;
   switch (op)
   {
      case SOP_UNDEF:
         make_constant(id);
         return;
      case SOP_VARIABLE:
         return;   /* set up before the function */
      case SOP_LOAD:
      {
         u32 p = W[at + 3];
         view_t out[1024];
         u32 nout;
         ptr_t pp;
         if (DEF[p] && OPC(DEF[p]) == SOP_VARIABLE &&
               VAR[p].kind == VAR_RES)
         {
            res_from(id, p);
            return;
         }
         pp = ptr_of(p);
         if (type_nslots(type) > 1024)
            die("load too large");
         load_ptr(&pp, type, out, &nout);
         set_value(id, out, nout);
         return;
      }
      case SOP_STORE:
      {
         ptr_t pp = ptr_of(W[at + 1]);
         store_ptr(&pp, value_of(W[at + 2]), VN[W[at + 2]]);
         return;
      }
      case SOP_ACCESS_CHAIN:
      case SOP_IN_BOUNDS_ACCESS_CHAIN:
         access_chain(at);
         return;
      case SOP_IMAGE:
         RES[id] = RES[W[at + 3]];
         RES[id].sampler = 0;
         return;
      case SOP_SAMPLED_IMAGE:
         RES[id] = RES[W[at + 3]];
         RES[id].sampler = RES[W[at + 4]].slot + 1;
         return;
      case SOP_IMAGE_FETCH: case SOP_IMAGE_READ: case SOP_IMAGE_WRITE:
      case SOP_IMAGE_SAMPLE_EXPLICIT_LOD: case SOP_IMAGE_SAMPLE_IMPLICIT_LOD:
      case SOP_IMAGE_QUERY_SIZE: case SOP_IMAGE_QUERY_SIZE_LOD:
      case SOP_IMAGE_QUERY_LOD: case SOP_IMAGE_QUERY_SAMPLES:
         image_op(at);
         return;
      case SOP_EXT_INST:
         if (W[at + 3] != GLSL_SET)
            die("unknown extended instruction set");
         ext_inst(at);
         return;
      case SOP_COPY_OBJECT:
      case SOP_BITCAST:
         set_value(id, value_of(W[at + 3]), VN[W[at + 3]]);
         if (T[type].kind == TK_VEC || type_nslots(type) == 1)
            SLOTPOOL[VFIRST[id]].n = (u8)NCt(type);
         return;
      case SOP_FADD: r = bin(OPC_ADD, type, W[at + 3], W[at + 4]); break;
      case SOP_FSUB:
      {
         view_t a = V(W[at + 3]), b = V(W[at + 4]);
         r = alu2(OPC_ADD, NCt(type), src_of(&a), src_neg(&b));
         break;
      }
      case SOP_FMUL: r = bin(OPC_MUL, type, W[at + 3], W[at + 4]); break;
      case SOP_FDIV: r = bin(OPC_DIV, type, W[at + 3], W[at + 4]); break;
      case SOP_FNEGATE:
      {
         view_t a = V(W[at + 3]);
         r = alu1(OPC_MOV, NCt(type), src_neg(&a));
         break;
      }
      case SOP_FMOD:
      {
         view_t a = V(W[at + 3]), b = V(W[at + 4]), q;
         unsigned nc = NCt(type);
         q = alu2(OPC_DIV, nc, src_of(&a), src_of(&b));
         q = alu1(OPC_ROUND_NI, nc, src_of(&q));
         r = alu3(OPC_MAD, nc, src_neg(&b), src_of(&q), src_of(&a));
         break;
      }
      case SOP_IADD: r = bin(OPC_IADD, type, W[at + 3], W[at + 4]); break;
      case SOP_ISUB:
      {
         view_t a = V(W[at + 3]), b = V(W[at + 4]);
         r = alu2(OPC_IADD, NCt(type), src_of(&a), src_ineg(&b));
         break;
      }
      case SOP_IMUL:
      {
         view_t a = V(W[at + 3]), b = V(W[at + 4]);
         u32 rr = new_vreg();
         inst_t *in = emit(OPC_IMUL, 2);
         in->o[0] = dst_null();
         in->o[1] = dst_reg(rr, lanes(NCt(type)));
         in->o[2] = src_of(&a);
         in->o[3] = src_of(&b);
         in->nop = 4;
         r = vreg_view(rr, NCt(type));
         break;
      }
      case SOP_UDIV:
      case SOP_UMOD:
      {
         view_t a = V(W[at + 3]), b = V(W[at + 4]);
         u32 rr = new_vreg();
         inst_t *in = emit(OPC_UDIV, 2);
         in->o[0] = op == SOP_UDIV ? dst_reg(rr, lanes(NCt(type))) : dst_null();
         in->o[1] = op == SOP_UMOD ? dst_reg(rr, lanes(NCt(type))) : dst_null();
         in->o[2] = src_of(&a);
         in->o[3] = src_of(&b);
         in->nop = 4;
         r = vreg_view(rr, NCt(type));
         break;
      }
      case SOP_SDIV:
      {
         view_t a = V(W[at + 3]), b = V(W[at + 4]);
         r = sdiv(NCt(type), &a, &b);
         break;
      }
      case SOP_SNEGATE: r = un(OPC_INEG, type, W[at + 3]); break;
      case SOP_NOT: r = un(OPC_NOT, type, W[at + 3]); break;
      case SOP_LOGICAL_NOT: r = un(OPC_NOT, type, W[at + 3]); break;
      case SOP_BITWISE_AND: case SOP_LOGICAL_AND:
         r = bin(OPC_AND, type, W[at + 3], W[at + 4]); break;
      case SOP_BITWISE_OR: case SOP_LOGICAL_OR:
         r = bin(OPC_OR, type, W[at + 3], W[at + 4]); break;
      case SOP_BITWISE_XOR: r = bin(OPC_XOR, type, W[at + 3], W[at + 4]); break;
      case SOP_SHIFT_LEFT_LOGICAL: r = bin(OPC_ISHL, type, W[at + 3], W[at + 4]); break;
      case SOP_SHIFT_RIGHT_LOGICAL: r = bin(OPC_USHR, type, W[at + 3], W[at + 4]); break;
      case SOP_SHIFT_RIGHT_ARITHMETIC: r = bin(OPC_ISHR, type, W[at + 3], W[at + 4]); break;
      case SOP_CONVERT_F_TO_U: r = un(OPC_FTOU, type, W[at + 3]); break;
      case SOP_CONVERT_F_TO_S: r = un(OPC_FTOI, type, W[at + 3]); break;
      case SOP_CONVERT_S_TO_F: r = un(OPC_ITOF, type, W[at + 3]); break;
      case SOP_CONVERT_U_TO_F: r = un(OPC_UTOF, type, W[at + 3]); break;
      case SOP_IEQUAL: case SOP_LOGICAL_EQUAL:
         r = bin(OPC_IEQ, type, W[at + 3], W[at + 4]); break;
      case SOP_INOTEQUAL: case SOP_LOGICAL_NOT_EQUAL:
         r = bin(OPC_INE, type, W[at + 3], W[at + 4]); break;
      case SOP_ULESS_THAN: r = bin(OPC_ULT, type, W[at + 3], W[at + 4]); break;
      case SOP_UGREATER_THAN_EQUAL: r = bin(OPC_UGE, type, W[at + 3], W[at + 4]); break;
      case SOP_UGREATER_THAN: r = bin_swapped(OPC_ULT, type, W[at + 3], W[at + 4]); break;
      case SOP_ULESS_THAN_EQUAL: r = bin_swapped(OPC_UGE, type, W[at + 3], W[at + 4]); break;
      case SOP_SLESS_THAN: r = bin(OPC_ILT, type, W[at + 3], W[at + 4]); break;
      case SOP_SGREATER_THAN_EQUAL: r = bin(OPC_IGE, type, W[at + 3], W[at + 4]); break;
      case SOP_SGREATER_THAN: r = bin_swapped(OPC_ILT, type, W[at + 3], W[at + 4]); break;
      case SOP_SLESS_THAN_EQUAL: r = bin_swapped(OPC_IGE, type, W[at + 3], W[at + 4]); break;
      case SOP_FORD_EQUAL: r = bin(OPC_EQ, type, W[at + 3], W[at + 4]); break;
      case SOP_FUNORD_NOT_EQUAL: r = bin(OPC_NE, type, W[at + 3], W[at + 4]); break;
      case SOP_FORD_NOT_EQUAL:
      {
         view_t a = V(W[at + 3]), b = V(W[at + 4]), ne, oa, ob;
         unsigned nc = NCt(type);
         ne = alu2(OPC_NE, nc, src_of(&a), src_of(&b));
         oa = alu2(OPC_EQ, nc, src_of(&a), src_of(&a));
         ob = alu2(OPC_EQ, nc, src_of(&b), src_of(&b));
         oa = alu2(OPC_AND, nc, src_of(&oa), src_of(&ob));
         r = alu2(OPC_AND, nc, src_of(&ne), src_of(&oa));
         break;
      }
      case SOP_FUNORD_EQUAL:
      {
         view_t a = V(W[at + 3]), b = V(W[at + 4]), eq, na, nb;
         unsigned nc = NCt(type);
         eq = alu2(OPC_EQ, nc, src_of(&a), src_of(&b));
         na = alu2(OPC_NE, nc, src_of(&a), src_of(&a));
         nb = alu2(OPC_NE, nc, src_of(&b), src_of(&b));
         na = alu2(OPC_OR, nc, src_of(&na), src_of(&nb));
         r = alu2(OPC_OR, nc, src_of(&eq), src_of(&na));
         break;
      }
      case SOP_FORD_LESS_THAN: r = bin(OPC_LT, type, W[at + 3], W[at + 4]); break;
      case SOP_FORD_GREATER_THAN: r = bin_swapped(OPC_LT, type, W[at + 3], W[at + 4]); break;
      case SOP_FORD_LESS_THAN_EQUAL: r = bin_swapped(OPC_GE, type, W[at + 3], W[at + 4]); break;
      case SOP_FORD_GREATER_THAN_EQUAL: r = bin(OPC_GE, type, W[at + 3], W[at + 4]); break;
      case SOP_ISNAN:
      {
         view_t a = V(W[at + 3]);
         r = alu2(OPC_NE, NCt(type), src_of(&a), src_of(&a));
         break;
      }
      case SOP_ANY: { view_t a = V(W[at + 3]); r = reduce(OPC_OR, &a); break; }
      case SOP_ALL: { view_t a = V(W[at + 3]); r = reduce(OPC_AND, &a); break; }
      case SOP_SELECT:
      {
         u32 ns = type_nslots(type), i;
         view_t c = V(W[at + 3]);
         view_t *a = value_of(W[at + 4]), *b = value_of(W[at + 5]);
         view_t out[64];
         if (ns > 64)
            die("select too large");
         if (c.kind == VK_IMM)
         {
            /* Folded by spirv-opt mostly; copy the chosen value. */
            set_value(id, c.imm[0] ? a : b, ns);
            return;
         }
         for (i = 0; i < ns; i++)
         {
            unsigned nc = a[i].n;
            out[i] = alu3(OPC_MOVC, nc, c.n == 1 ? src_sel(&c, 0) : src_of(&c),
                  src_of(&a[i]), src_of(&b[i]));
         }
         set_value(id, out, ns);
         return;
      }
      case SOP_DOT:
      {
         view_t a = V(W[at + 3]), b = V(W[at + 4]);
         r = f_dot(a.n, &a, &b);
         break;
      }
      case SOP_VECTOR_TIMES_SCALAR:
      {
         view_t a = V(W[at + 3]), b = V(W[at + 4]);
         r = alu2(OPC_MUL, NCt(type), src_of(&a), src_sel(&b, 0));
         break;
      }
      case SOP_MATRIX_TIMES_VECTOR:
      {
         view_t *m = value_of(W[at + 3]);
         view_t v = V(W[at + 4]);
         u32 cols = VN[W[at + 3]], i;
         unsigned nc = NCt(type);
         r = alu2(OPC_MUL, nc, src_of(&m[0]), src_sel(&v, 0));
         for (i = 1; i < cols; i++)
            r = alu3(OPC_MAD, nc, src_of(&m[i]), src_sel(&v, i), src_of(&r));
         break;
      }
      case SOP_MATRIX_TIMES_MATRIX:
      {
         view_t *a = value_of(W[at + 3]);
         view_t *b = value_of(W[at + 4]);
         u32 acols = VN[W[at + 3]], bcols = VN[W[at + 4]], i, j;
         view_t out[4];
         unsigned nc = NCt(T[type].elem);
         for (j = 0; j < bcols; j++)
         {
            view_t c = alu2(OPC_MUL, nc, src_of(&a[0]), src_sel(&b[j], 0));
            for (i = 1; i < acols; i++)
               c = alu3(OPC_MAD, nc, src_of(&a[i]), src_sel(&b[j], i), src_of(&c));
            out[j] = c;
         }
         set_value(id, out, bcols);
         return;
      }
      case SOP_VECTOR_SHUFFLE:
      {
         view_t a = V(W[at + 3]), b = V(W[at + 4]), comps[4];
         u32 i, nc = n - 5;
         for (i = 0; i < nc; i++)
         {
            u32 s = W[at + 5 + i];
            if (s == 0xffffffffu)
               comps[i] = uconst(0, 1);
            else
               comps[i] = s < a.n ? view_comp(&a, s) : view_comp(&b, s - a.n);
         }
         r = gather(comps, nc);
         break;
      }
      case SOP_COMPOSITE_CONSTRUCT:
      {
         u32 i, nc = n - 3;
         if (T[type].kind == TK_VEC)
         {
            view_t comps[4];
            u32 k = 0;
            for (i = 0; i < nc; i++)
            {
               view_t p = V(W[at + 3 + i]);
               u32 j;
               for (j = 0; j < p.n && k < 4; j++)
                  comps[k++] = view_comp(&p, j);
            }
            r = gather(comps, k);
            break;
         }
         {
            view_t out[1024];
            u32 k = 0;
            for (i = 0; i < nc; i++)
            {
               u32 c = W[at + 3 + i], j;
               for (j = 0; j < VN[c]; j++)
                  out[k++] = value_of(c)[j];
            }
            set_value(id, out, k);
            return;
         }
      }
      case SOP_COMPOSITE_EXTRACT:
      {
         u32 c = W[at + 3], t = W[DEF[c] ? DEF[c] + 1 : 0], i, slot = 0;
         view_t *vals = value_of(c);
         /* Walk the type of the composite. */
         t = 0;
         {
            /* The composite's type: from its defining instruction. */
            u32 cid = c;
            size_t d = DEF[cid];
            t = d ? W[d + 1] : 0;
         }
         for (i = 0; i < n - 4; i++)
         {
            u32 ix = W[at + 4 + i];
            type_t *ty = &T[t];
            if (ty->kind == TK_STRUCT)
            {
               u32 j;
               for (j = 0; j < ix; j++)
                  slot += type_nslots(member_type(t, j));
               t = member_type(t, ix);
            }
            else if (ty->kind == TK_ARRAY || ty->kind == TK_MAT)
            {
               slot += ix * type_nslots(ty->elem);
               t = ty->elem;
            }
            else if (ty->kind == TK_VEC)
            {
               set_value1(id, view_comp(&vals[slot], ix));
               return;
            }
            else
               die("bad composite extract");
         }
         set_value(id, &vals[slot], type_nslots(t));
         return;
      }
      case SOP_COMPOSITE_INSERT:
      {
         u32 obj = W[at + 3], c = W[at + 4], t = type, i, slot = 0;
         view_t out[1024];
         u32 ns = VN[c];
         memcpy(out, value_of(c), ns * sizeof(view_t));
         for (i = 0; i < n - 5; i++)
         {
            u32 ix = W[at + 5 + i];
            type_t *ty = &T[t];
            if (ty->kind == TK_STRUCT)
            {
               u32 j;
               for (j = 0; j < ix; j++)
                  slot += type_nslots(member_type(t, j));
               t = member_type(t, ix);
            }
            else if (ty->kind == TK_ARRAY || ty->kind == TK_MAT)
            {
               slot += ix * type_nslots(ty->elem);
               t = ty->elem;
            }
            else if (ty->kind == TK_VEC)
            {
               view_t comps[4], src = out[slot], o = V(obj);
               u32 j;
               for (j = 0; j < src.n; j++)
                  comps[j] = j == ix ? view_comp(&o, 0) : view_comp(&src, j);
               out[slot] = gather(comps, src.n);
               set_value(id, out, ns);
               return;
            }
         }
         memcpy(&out[slot], value_of(obj), type_nslots(t) * sizeof(view_t));
         set_value(id, out, ns);
         return;
      }
      case SOP_CONTROL_BARRIER:
      case SOP_MEMORY_BARRIER:
      {
         u32 sem = const_u32(W[at + (op == SOP_CONTROL_BARRIER ? 3 : 2)]);
         u32 scope = const_u32(W[at + (op == SOP_CONTROL_BARRIER ? 2 : 1)]);
         inst_t *in = emit(OPC_SYNC, 0);
         in->ctl = op == SOP_CONTROL_BARRIER ? SYNC_THREADS : 0;
         if (sem & 0x100)
            in->ctl |= SYNC_TGSM;
         if (sem & (0x40 | 0x800))
            in->ctl |= scope <= 1 ? SYNC_UAV_GLOBAL : SYNC_UAV_GROUP;
         if (!(in->ctl & ~SYNC_THREADS) && op == SOP_MEMORY_BARRIER)
            in->ctl |= SYNC_TGSM;
         in->nop = 0;
         return;
      }
      default:
         fprintf(stderr, "opcode %u\n", op);
         die("unsupported instruction");
         return;
   }
   set_value1(id, r);
}

/* Initialisers, once every variable has its final form. */
static void init_variables(void)
{
   size_t i;
   for (i = 5; i < NW; i += WC(i))
      if (OPC(i) == SOP_VARIABLE && WC(i) > 4 &&
            (W[i + 3] == SC_FUNCTION || W[i + 3] == SC_PRIVATE))
      {
         ptr_t p = ptr_of(W[i + 2]);
         view_t *v = value_of(W[i + 4]);
         store_ptr(&p, v, VN[W[i + 4]]);
      }
}

/* ---------------------------------------------------------------- */
/* Control flow                                                      */

typedef struct block_t
{
   size_t label;       /* OpLabel */
   size_t body;        /* first instruction after the phis */
   size_t merge;       /* OpSelectionMerge / OpLoopMerge, 0 if none */
   size_t term;        /* terminator */
} block_t;

static block_t *BLK;   /* indexed by label id */

typedef struct construct_t
{
   int loop;            /* 1 loop, 0 switch */
   u32 header, merge, cont;
} construct_t;

static construct_t CS[64];
static int NCS;

static void emit0(u32 opc)
{
   inst_t *in = emit(opc, 0);
   in->nop = 0;
}

/* Outputs live in temps until the shader returns. */
static void flush_outputs(void)
{
   unsigned k;
   for (k = 0; k < NOUT_VARS; k++)
   {
      var_t *v = &VAR[OUT_VARS[k]];
      u32 n = type_nslots(v->type), i;
      if (v->kind != VAR_OUT)
         continue;
      for (i = 0; i < n; i++)
      {
         u32 reg = v->slotreg[i], mask = 0xf, j;
         inst_t *in;
         int pos;
         view_t src;
         if (reg == 0xffffffffu)
            continue;
         for (j = 0; j < NSIG_OUT; j++)
            if (SIG_OUT[j].reg == reg)
               mask = SIG_OUT[j].mask;
         pos = EXEC == EXEC_VERTEX && reg == 0 &&
            (v->struct_builtins || v->builtin == BI_POSITION + 1);
         src = vreg_view(v->base + i, 4);
         in = emit(OPC_MOV, 0);
         in->o[0] = opnd_special(OT_OUTPUT, 4, 1, reg, 0);
         in->o[0].mode = 0;
         in->o[0].mask = (u8)mask;
         in->o[1] = src_of(&src);
         in->nop = 2;
         if (pos)
         {
            /* Vulkan clip space Y points down. */
            in = emit(OPC_MOV, 0);
            in->o[0] = opnd_special(OT_OUTPUT, 4, 1, reg, 0);
            in->o[0].mode = 0;
            in->o[0].mask = 2;
            in->o[1] = src_of(&src);
            in->o[1].mod = 1;
            in->nop = 2;
         }
      }
   }
}

static void emit_cond(u32 opc, const view_t *c, int nonzero)
{
   inst_t *in = emit(opc, 0);
   in->ctl = nonzero ? CTL_TEST_NONZERO : 0;
   in->o[0] = src_sel(c, 0);
   in->nop = 1;
}

/* Phi copies along the edge from -> to. */
static void edge_copies(u32 from, u32 to)
{
   size_t i;
   u32 phis[256], nph = 0, k;
   view_t vals[256][4];
   u32 nslots[256];
   int conflict = 0;
   for (i = BLK[to].label + WC(BLK[to].label); OPC(i) == SOP_PHI; i += WC(i))
   {
      u32 j, found = 0;
      for (j = 3; j + 1 < WC(i); j += 2)
         if (W[i + j + 1] == from)
         {
            u32 v = W[i + j], s;
            if (!HAS_VAL[v])
               make_constant(v);
            nslots[nph] = VN[v];
            if (VN[v] > 4)
               die("phi of a large aggregate");
            for (s = 0; s < VN[v]; s++)
               vals[nph][s] = value_of(v)[s];
            found = 1;
            break;
         }
      if (!found)
         die("phi without the incoming edge");
      phis[nph++] = W[i + 2];
      if (nph == 256)
         die("too many phis");
   }
   if (!nph)
      return;
   /* A source that is one of these phis would be overwritten first. */
   for (k = 0; k < nph && !conflict; k++)
   {
      u32 s, m;
      for (s = 0; s < nslots[k]; s++)
         for (m = 0; m < nph; m++)
         {
            u32 q;
            for (q = 0; q < VN[phis[m]]; q++)
               if (vals[k][s].kind == VK_REG &&
                     vals[k][s].reg == value_of(phis[m])[q].reg)
                  conflict = 1;
         }
   }
   if (conflict)
   {
      for (k = 0; k < nph; k++)
      {
         u32 s;
         for (s = 0; s < nslots[k]; s++)
         {
            u32 r = new_vreg();
            put_lanes(r, 0, &vals[k][s]);
            vals[k][s] = vreg_view(r, vals[k][s].n);
         }
      }
   }
   for (k = 0; k < nph; k++)
   {
      u32 s;
      for (s = 0; s < nslots[k]; s++)
         put_lanes(value_of(phis[k])[s].reg, 0, &vals[k][s]);
   }
}

static void emit_region(u32 label, u32 stop);

static void emit_continue_construct(const construct_t *c)
{
   /* The continue construct, emitted where a continue happens. */
   emit_region(c->cont, c->header);
}

/* Takes the edge from -> to. Returns the block to go on with, or 0. */
static u32 branch(u32 from, u32 to, u32 stop)
{
   int i;
   edge_copies(from, to);
   if (to == stop)
      return 0;
   for (i = NCS - 1; i >= 0; i--)
   {
      construct_t *c = &CS[i];
      if (to == c->merge)
      {
         if (i != NCS - 1)
            die("break out of more than one construct");
         emit0(OPC_BREAK);
         return 0;
      }
      if (c->loop && to == c->header)
      {
         emit0(OPC_CONTINUE);
         return 0;
      }
      if (c->loop && to == c->cont)
      {
         emit_continue_construct(c);
         emit0(OPC_CONTINUE);
         return 0;
      }
      if (c->loop)
         break;   /* only the innermost loop's targets */
   }
   return to;
}

static void translate_block_body(u32 label)
{
   size_t i;
   for (i = BLK[label].body; i < BLK[label].term; i += WC(i))
   {
      u32 op = OPC(i);
      if (op == SOP_SELECTION_MERGE || op == SOP_LOOP_MERGE)
         continue;
      if (op == SOP_PHI)
         continue;
      PRECISE_NEXT = WC(i) > 2 && D[W[i + 2]].nocontraction;
      translate(i);
      PRECISE_NEXT = 0;
   }
}

static void emit_arm(u32 from, u32 to, u32 stop)
{
   u32 next = branch(from, to, stop);
   if (next)
      emit_region(next, stop);
}

/* Emits block `label`; returns the next block of the region or 0. */
static u32 emit_block(u32 label, u32 stop)
{
   block_t *b = &BLK[label];
   size_t t = b->term;
   u32 op = OPC(t);
   size_t m = b->merge;

   if (m && OPC(m) == SOP_LOOP_MERGE)
   {
      construct_t *c = &CS[NCS++];
      u32 merge = W[m + 1], cont = W[m + 2], next;
      c->loop = 1;
      c->header = label;
      c->merge = merge;
      c->cont = cont;
      emit0(OPC_LOOP);
      translate_block_body(label);
      next = 0;
      if (op == SOP_BRANCH)
         next = branch(label, W[t + 1], cont);
      else if (op == SOP_BRANCH_CONDITIONAL)
      {
         view_t cnd = V(W[t + 1]);
         emit_cond(OPC_IF, &cnd, 1);
         emit_arm(label, W[t + 2], cont);
         emit0(OPC_ELSE);
         emit_arm(label, W[t + 3], cont);
         emit0(OPC_ENDIF);
      }
      else
         die("loop header without a branch");
      if (next)
         emit_region(next, cont);
      if (cont != label)
         emit_region(cont, label);
      emit0(OPC_ENDLOOP);
      NCS--;
      return merge == stop ? 0 : merge;
   }

   translate_block_body(label);
   switch (op)
   {
      case SOP_BRANCH:
         return branch(label, W[t + 1], stop);
      case SOP_BRANCH_CONDITIONAL:
      {
         view_t cnd = V(W[t + 1]);
         u32 tt = W[t + 2], ff = W[t + 3];
         if (m)
         {
            u32 merge = W[m + 1];
            emit_cond(OPC_IF, &cnd, 1);
            emit_arm(label, tt, merge);
            if (ff != merge || BLK[merge].label + WC(BLK[merge].label) < BLK[merge].body)
            {
               emit0(OPC_ELSE);
               emit_arm(label, ff, merge);
            }
            emit0(OPC_ENDIF);
            return merge == stop ? 0 : merge;
         }
         /* No merge: one arm leaves the construct; the rest of the
          * region goes in the other. */
         emit_cond(OPC_IF, &cnd, 1);
         emit_arm(label, tt, stop);
         emit0(OPC_ELSE);
         emit_arm(label, ff, stop);
         emit0(OPC_ENDIF);
         return 0;
      }
      case SOP_SWITCH:
      {
         u32 merge, sel = W[t + 1], def = W[t + 2], i, j, ncase = (WC(t) - 3) / 2;
         view_t s = V(sel);
         construct_t *c;
         u32 targets[128], nt = 0;
         if (!m)
            die("switch without a merge");
         merge = W[m + 1];
         c = &CS[NCS++];
         c->loop = 0;
         c->header = label;
         c->merge = merge;
         c->cont = 0;
         emit_cond(OPC_SWITCH, &s, 0);
         IR[NIR - 1].ctl = 0;
         targets[nt++] = def;
         for (i = 0; i < ncase; i++)
         {
            u32 tg = W[t + 4 + 2 * i];
            for (j = 0; j < nt; j++)
               if (targets[j] == tg)
                  break;
            if (j == nt)
               targets[nt++] = tg;
         }
         for (j = 0; j < nt; j++)
         {
            u32 tg = targets[j];
            if (tg == def)
               emit0(OPC_DEFAULT);
            for (i = 0; i < ncase; i++)
               if (W[t + 4 + 2 * i] == tg)
               {
                  inst_t *in = emit(OPC_CASE, 0);
                  view_t lit = imm1(W[t + 3 + 2 * i]);
                  in->o[0] = src_sel(&lit, 0);
                  in->nop = 1;
               }
            if (tg == merge)
            {
               edge_copies(label, tg);
               emit0(OPC_BREAK);
               continue;
            }
            emit_arm(label, tg, merge);
            emit0(OPC_BREAK);
         }
         emit0(OPC_ENDSWITCH);
         NCS--;
         return merge == stop ? 0 : merge;
      }
      case SOP_KILL:
      {
         view_t all = uconst(0xffffffffu, 1);
         emit_cond(OPC_DISCARD, &all, 1);
         emit0(OPC_RET);
         return 0;
      }
      case SOP_RETURN:
         flush_outputs();
         emit0(OPC_RET);
         return 0;
      case SOP_UNREACHABLE:
         return 0;
      default:
         die("unsupported terminator");
   }
   return 0;
}

static void emit_region(u32 label, u32 stop)
{
   while (label && label != stop)
      label = emit_block(label, stop);
}

/* ---------------------------------------------------------------- */
/* Register allocation                                               */

static u32 *PHYS;
static u32 *ALIAS;
static u32 NTEMPS;
static u32 PINNED_LO, PINNED_HI;   /* variable registers: whole function */

typedef struct ival_t
{
   u32 vreg;
   size_t first, last;
} ival_t;

static int cmp_ival(const void *a, const void *b)
{
   const ival_t *x = (const ival_t *)a, *y = (const ival_t *)b;
   if (x->first != y->first)
      return x->first < y->first ? -1 : 1;
   return x->vreg < y->vreg ? -1 : (x->vreg > y->vreg);
}

static void touch(size_t *first, size_t *last, u8 *seen, u32 r, size_t pos)
{
   if (!seen[r])
   {
      seen[r] = 1;
      first[r] = pos;
      last[r] = pos;
   }
   if (pos < first[r])
      first[r] = pos;
   if (pos > last[r])
      last[r] = pos;
}

static void regalloc(void)
{
   size_t *first = (size_t *)calloc(NVREG + 1, sizeof(size_t));
   size_t *last = (size_t *)calloc(NVREG + 1, sizeof(size_t));
   u8 *seen = (u8 *)calloc(NVREG + 1, 1);
   size_t *lstart = NULL, *lend = NULL, nloops = 0, cap = 0, *stack, sp = 0;
   size_t i;
   ival_t *iv;
   u32 niv = 0, *active_end_reg;
   u32 *freelist, nfree = 0, k;
   size_t *active_last;
   u32 *active_phys, nactive = 0;
   int changed;

   stack = (size_t *)malloc((NIR + 1) * sizeof(size_t));
   for (i = 0; i < NIR; i++)
   {
      inst_t *in = &IR[i];
      unsigned o, x;
      if (in->opc == OPC_LOOP)
         stack[sp++] = i;
      else if (in->opc == OPC_ENDLOOP)
      {
         if (nloops == cap)
         {
            cap = cap ? cap * 2 : 64;
            lstart = (size_t *)realloc(lstart, cap * sizeof(size_t));
            lend = (size_t *)realloc(lend, cap * sizeof(size_t));
         }
         lstart[nloops] = stack[--sp];
         lend[nloops] = i;
         nloops++;
      }
      for (o = 0; o < in->nop; o++)
      {
         opnd_t *op = &in->o[o];
         if (op->type == OT_TEMP)
            touch(first, last, seen, op->idx[0], i);
         for (x = 0; x < 3; x++)
            if (op->rel[x] >= 0)
               touch(first, last, seen, (u32)op->rel[x], i);
      }
   }
   /* Live into a loop from before it: live to its end. */
   do
   {
      changed = 0;
      for (k = 0; k < nloops; k++)
      {
         size_t s = lstart[k], e = lend[k];
         u32 r;
         for (r = 0; r < NVREG; r++)
            if (seen[r] && first[r] < s && last[r] > s && last[r] < e)
            {
               last[r] = e;
               changed = 1;
            }
      }
   } while (changed);
   for (k = PINNED_LO; k < PINNED_HI; k++)
      if (seen[k])
      {
         first[k] = 0;
         last[k] = NIR;
      }

   /* Coalesce copies: a register moved into another that is first
    * written by that move, the source dying there, becomes the same
    * register and the move disappears. */
   {
      u32 *parent = (u32 *)malloc((NVREG + 1) * sizeof(u32));
      for (k = 0; k < NVREG; k++)
         parent[k] = k;
      for (i = 0; i < NIR; i++)
      {
         inst_t *in = &IR[i];
         u32 d, sr, rd, rs, l;
         int ident = 1;
         if (in->opc != OPC_MOV || in->ctl || in->nop != 2 ||
               in->o[0].type != OT_TEMP || in->o[1].type != OT_TEMP ||
               in->o[1].mod || in->o[1].rel[0] >= 0 || in->o[1].mode != 1)
            continue;
         for (l = 0; l < 4; l++)
            if ((in->o[0].mask & (1u << l)) && in->o[1].swz[l] != l)
               ident = 0;
         if (!ident)
            continue;
         d = in->o[0].idx[0];
         sr = in->o[1].idx[0];
         rd = d; while (parent[rd] != rd) rd = parent[rd];
         rs = sr; while (parent[rs] != rs) rs = parent[rs];
         if (rd == rs)
            continue;
         if ((rd >= PINNED_LO && rd < PINNED_HI) || (rs >= PINNED_LO && rs < PINNED_HI))
            continue;
         if (last[rs] <= i && first[rd] >= i)
         {
            parent[rd] = rs;
            if (last[rd] > last[rs])
               last[rs] = last[rd];
         }
      }
      for (k = 0; k < NVREG; k++)
      {
         u32 r = k;
         while (parent[r] != r)
            r = parent[r];
         parent[k] = r;
      }
      ALIAS = parent;
      for (k = 0; k < NVREG; k++)
         if (ALIAS[k] != k && seen[k])
            seen[k] = 0;
   }

   iv = (ival_t *)malloc((NVREG + 1) * sizeof(ival_t));
   for (k = 0; k < NVREG; k++)
      if (seen[k])
      {
         iv[niv].vreg = k;
         iv[niv].first = first[k];
         iv[niv].last = last[k];
         niv++;
      }
   qsort(iv, niv, sizeof(ival_t), cmp_ival);
   PHYS = (u32 *)calloc(NVREG + 1, sizeof(u32));
   freelist = (u32 *)malloc((niv + 1) * sizeof(u32));
   active_last = (size_t *)malloc((niv + 1) * sizeof(size_t));
   active_phys = (u32 *)malloc((niv + 1) * sizeof(u32));
   active_end_reg = NULL;
   NTEMPS = 0;
   for (k = 0; k < niv; k++)
   {
      u32 a, p;
      /* Expire intervals ending before this one starts. */
      for (a = 0; a < nactive;)
      {
         if (active_last[a] < iv[k].first)
         {
            freelist[nfree++] = active_phys[a];
            active_last[a] = active_last[nactive - 1];
            active_phys[a] = active_phys[nactive - 1];
            nactive--;
         }
         else
            a++;
      }
      if (nfree)
      {
         /* Lowest free register, for stable output. */
         u32 best = 0, b;
         for (b = 1; b < nfree; b++)
            if (freelist[b] < freelist[best])
               best = b;
         p = freelist[best];
         freelist[best] = freelist[--nfree];
      }
      else
         p = NTEMPS++;
      PHYS[iv[k].vreg] = p;
      active_last[nactive] = iv[k].last;
      active_phys[nactive] = p;
      nactive++;
   }
   (void)active_end_reg;
   for (k = 0; k < NVREG; k++)
      PHYS[k] = PHYS[ALIAS[k]];
   free(first); free(last); free(seen); free(lstart); free(lend);
   free(stack); free(iv); free(freelist); free(active_last); free(active_phys);
}

/* ---------------------------------------------------------------- */
/* Encoding                                                          */

static spv_buf SHEX;

static void enc_opnd(spv_buf *b, const opnd_t *o);

static u32 opnd_token(const opnd_t *o)
{
   u32 tok = 0, i;
   tok |= o->ncomp == 0 ? 0 : (o->ncomp == 1 ? 1u : 2u);
   if (o->ncomp == 4)
   {
      tok |= (u32)o->mode << 2;
      if (o->mode == 0)
         tok |= (u32)o->mask << 4;
      else if (o->mode == 1)
         tok |= ((u32)o->swz[0] | ((u32)o->swz[1] << 2) |
               ((u32)o->swz[2] << 4) | ((u32)o->swz[3] << 6)) << 4;
      else
         tok |= (u32)o->swz[0] << 4;
   }
   tok |= (u32)o->type << 12;
   tok |= (u32)o->nidx << 20;
   for (i = 0; i < o->nidx; i++)
      tok |= (o->rel[i] >= 0 ? 3u : 0u) << (22 + 3 * i);
   if (o->mod)
      tok |= 1u << 31;
   return tok;
}

static void enc_opnd(spv_buf *b, const opnd_t *o)
{
   u32 i;
   spv_push(b, opnd_token(o));
   if (o->mod)
      spv_push(b, 1u | ((u32)o->mod << 6));
   if (o->type == OT_IMM32)
   {
      for (i = 0; i < (o->ncomp == 4 ? 4u : 1u); i++)
         spv_push(b, o->imm[i]);
      return;
   }
   for (i = 0; i < o->nidx; i++)
   {
      u32 idx = o->idx[i];
      if (i == 0 && o->type == OT_TEMP)
         idx = PHYS[idx];
      spv_push(b, idx);
      if (o->rel[i] >= 0)
      {
         opnd_t r;
         memset(&r, 0, sizeof(r));
         r.rel[0] = r.rel[1] = r.rel[2] = -1;
         r.type = OT_TEMP;
         r.ncomp = 4;
         r.mode = 2;
         r.swz[0] = o->relc[i];
         r.nidx = 1;
         r.idx[0] = (u32)o->rel[i];
         enc_opnd(b, &r);
      }
   }
}

static void enc_inst(spv_buf *b, const inst_t *in)
{
   size_t start = b->n;
   u32 i, tok;
   for (i = 0; i < in->ndst; i++)
      if (in->o[i].type == OT_TEMP && in->o[i].mode == 0 && !in->o[i].mask)
      {
         fprintf(stderr, "opcode %u\n", in->opc);
         die("instruction writes no component");
      }
   spv_push(b, 0);
   if (in->has_ext)
      spv_push(b, in->ext);
   for (i = 0; i < in->nop; i++)
      enc_opnd(b, &in->o[i]);
   tok = in->opc | in->ctl | ((u32)(b->n - start) << 24);
   if (in->has_ext)
      tok |= 1u << 31;
   b->w[start] = tok;
}

static void enc_raw(spv_buf *b, u32 opc, u32 ctl, const u32 *extra, u32 n)
{
   spv_push(b, opc | ctl | ((1 + n) << 24));
   spv_push_n(b, extra, n);
}

/* A declaration with one operand and trailing dwords. */
static void enc_decl(spv_buf *b, u32 opc, u32 ctl, const opnd_t *o,
      const u32 *extra, u32 n)
{
   size_t start = b->n;
   spv_push(b, 0);
   enc_opnd(b, o);
   spv_push_n(b, extra, n);
   b->w[start] = opc | ctl | ((u32)(b->n - start) << 24);
}

static void emit_shex(void)
{
   spv_buf *b = &SHEX;
   u32 i, prog = EXEC == EXEC_VERTEX ? SM_VS : (EXEC == EXEC_FRAGMENT ? SM_PS : SM_CS);
   memset(b, 0, sizeof(*b));
   spv_push(b, (prog << 16) | (5 << 4) | 0);
   spv_push(b, 0);
   enc_raw(b, OPC_DCL_GLOBAL_FLAGS, GF_REFACTORING_ALLOWED, NULL, 0);

   for (i = 0; i < 14; i++)
      if (CB_SIZE[i] || (i == 12 && CB_DYN[i]))
      {
         opnd_t o = opnd_special(OT_CB, 4, 2, i, CB_SIZE[i] ? CB_SIZE[i] : 1);
         if (CB_DYN[i] && CB_SIZE[i] < 4096 && i != 13)
            o.idx[1] = CB_SIZE[i];
         enc_decl(b, OPC_DCL_CONSTANT_BUFFER, CB_DYN[i] ? (1u << 11) : 0, &o, NULL, 0);
      }
   for (i = 0; i < 16; i++)
      if (SAMP_USED[i])
      {
         opnd_t o = opnd_special(OT_SAMPLER, 0, 1, i, 0);
         enc_decl(b, OPC_DCL_SAMPLER, 0, &o, NULL, 0);
      }
   for (i = 0; i < 128; i++)
      if (TEX_USED[i])
      {
         opnd_t o = opnd_special(OT_RESOURCE, 0, 1, i, 0);
         u32 rt = TEX_RT[i] | (TEX_RT[i] << 4) | (TEX_RT[i] << 8) | (TEX_RT[i] << 12);
         u32 ctl = TEX_DIM[i] << 11;
         if (TEX_MS[i])
            ctl = (RD_TEXTURE2DMS << 11);
         enc_decl(b, OPC_DCL_RESOURCE, ctl, &o, &rt, 1);
      }
   for (i = 0; i < 64; i++)
      if (UAV_USED[i])
      {
         opnd_t o = opnd_special(OT_UAV, 0, 1, i, 0);
         if (UAV_RAW[i])
            enc_decl(b, OPC_DCL_UAV_RAW, 0, &o, NULL, 0);
         else
         {
            u32 rt = UAV_RT[i] | (UAV_RT[i] << 4) | (UAV_RT[i] << 8) | (UAV_RT[i] << 12);
            enc_decl(b, OPC_DCL_UAV_TYPED, UAV_DIM[i] << 11, &o, &rt, 1);
         }
      }
   if (EXEC == EXEC_GLCOMPUTE)
   {
      static const u8 types[4] = { OT_THREAD_ID, OT_THREAD_GROUP_ID,
         OT_THREAD_ID_IN_GROUP, 0 };
      for (i = 0; i < 3; i++)
         if (CS_INPUTS & (1u << (types[i] - OT_THREAD_ID)))
         {
            opnd_t o = opnd_special(types[i], 4, 0, 0, 0);
            o.mode = 0;
            o.mask = 7;
            enc_decl(b, OPC_DCL_INPUT, 0, &o, NULL, 0);
         }
      if (CS_INPUTS & (1u << (OT_THREAD_ID_IN_GROUP_FLAT - OT_THREAD_ID)))
      {
         opnd_t o = opnd_special(OT_THREAD_ID_IN_GROUP_FLAT, 1, 0, 0, 0);
         enc_decl(b, OPC_DCL_INPUT, 0, &o, NULL, 0);
      }
   }
   for (i = 0; i < NSIG_IN; i++)
   {
      sig_t *s = &SIG_IN[i];
      opnd_t o = opnd_special(OT_INPUT, 4, 1, s->reg, 0);
      o.mode = 0;
      o.mask = (u8)s->mask;
      if (EXEC == EXEC_FRAGMENT)
      {
         if (s->semantic == 1)
         {
            u32 name = SN_POSITION;
            enc_decl(b, OPC_DCL_INPUT_PS_SIV, (u32)IM_NOPERSPECTIVE << 11, &o, &name, 1);
         }
         else if (s->semantic == 3)
         {
            u32 name = SN_SAMPLE_INDEX;
            enc_decl(b, OPC_DCL_INPUT_PS_SGV, (u32)IM_CONSTANT << 11, &o, &name, 1);
         }
         else
            enc_decl(b, OPC_DCL_INPUT_PS, s->interp << 11, &o, NULL, 0);
      }
      else
         enc_decl(b, OPC_DCL_INPUT, 0, &o, NULL, 0);
   }
   for (i = 0; i < NSIG_OUT; i++)
   {
      sig_t *s = &SIG_OUT[i];
      opnd_t o = opnd_special(OT_OUTPUT, 4, 1, s->reg, 0);
      o.mode = 0;
      o.mask = (u8)s->mask;
      if (s->semantic == 1)
      {
         u32 name = SN_POSITION;
         enc_decl(b, OPC_DCL_OUTPUT_SIV, 0, &o, &name, 1);
      }
      else
         enc_decl(b, OPC_DCL_OUTPUT, 0, &o, NULL, 0);
   }
   if (NTEMPS)
      enc_raw(b, OPC_DCL_TEMPS, 0, &NTEMPS, 1);
   for (i = 0; i < NUM_X; i++)
   {
      u32 x[3];
      x[0] = i; x[1] = X_SIZE[i]; x[2] = 4;
      enc_raw(b, OPC_DCL_INDEXABLE_TEMP, 0, x, 3);
   }
   for (i = 0; i < NUM_TGSM; i++)
   {
      opnd_t o = opnd_special(OT_TGSM, 0, 1, i, 0);
      u32 x[2];
      x[0] = TGSM_STRIDE[i];
      x[1] = TGSM_COUNT[i];
      enc_decl(b, OPC_DCL_TGSM_STRUCTURED, 0, &o, x, 2);
   }
   if (EXEC == EXEC_GLCOMPUTE)
      enc_raw(b, OPC_DCL_THREAD_GROUP, 0, LOCAL_SIZE, 3);

   for (i = 0; i < NIR; i++)
   {
      inst_t *in = &IR[i];
      if (in->opc == OPC_MOV && !in->ctl && in->o[0].type == OT_TEMP &&
            in->o[1].type == OT_TEMP && !in->o[1].mod && in->o[1].rel[0] < 0 &&
            PHYS[in->o[0].idx[0]] == PHYS[in->o[1].idx[0]] && in->o[1].mode == 1)
      {
         u32 l;
         int ident = 1;
         for (l = 0; l < 4; l++)
            if ((in->o[0].mask & (1u << l)) && in->o[1].swz[l] != l)
               ident = 0;
         if (ident)
            continue;
      }
      enc_inst(b, in);
   }
   b->w[1] = (u32)b->n;
}

/* Signature chunk. */
static void emit_sig(spv_buf *chunk, const sig_t *sigs, unsigned n, int output)
{
   static const char *names[4] = { "TEXCOORD", "SV_Position", "SV_Target",
      "SV_SampleIndex" };
   unsigned char buf[4096];
   size_t len, name_at[4];
   unsigned i;
   int used[4] = { 0, 0, 0, 0 };
   memset(buf, 0, sizeof(buf));
   for (i = 0; i < n; i++)
      used[sigs[i].semantic] = 1;
   len = 8 + 24 * n;
   for (i = 0; i < 4; i++)
      if (used[i])
      {
         name_at[i] = len;
         memcpy(buf + len, names[i], strlen(names[i]) + 1);
         len += strlen(names[i]) + 1;
      }
   len = (len + 3) & ~(size_t)3;
   dxh_put32(buf, n);
   dxh_put32(buf + 4, 8);
   for (i = 0; i < n; i++)
   {
      unsigned char *e = buf + 8 + 24 * i;
      u32 sv = sigs[i].semantic == 1 ? 1 : (sigs[i].semantic == 3 ? 10 : 0);
      dxh_put32(e, (u32)name_at[sigs[i].semantic]);
      dxh_put32(e + 4, sigs[i].semantic == 1 || sigs[i].semantic == 3 ? 0 : sigs[i].index);
      dxh_put32(e + 8, sv);
      dxh_put32(e + 12, sigs[i].comptype);
      dxh_put32(e + 16, sigs[i].reg);
      e[20] = (unsigned char)sigs[i].mask;
      e[21] = output ? 0 : (unsigned char)sigs[i].mask;
   }
   memset(chunk, 0, sizeof(*chunk));
   for (i = 0; i < len; i += 4)
      spv_push(chunk, dxh_le32(buf + i));
}

static int cmp_sig(const void *a, const void *b)
{
   const sig_t *x = (const sig_t *)a, *y = (const sig_t *)b;
   return x->reg < y->reg ? -1 : (x->reg > y->reg);
}

static void write_container(const char *path)
{
   spv_buf isgn, osgn;
   u32 fourcc[4], nchunks = 3, i;
   spv_buf *chunks[4];
   size_t total, off;
   unsigned char *out;
   FILE *f;
   u32 sfi0[2];
   spv_buf sfi;

   qsort(SIG_IN, NSIG_IN, sizeof(sig_t), cmp_sig);
   qsort(SIG_OUT, NSIG_OUT, sizeof(sig_t), cmp_sig);
   emit_sig(&isgn, SIG_IN, NSIG_IN, 0);
   emit_sig(&osgn, SIG_OUT, NSIG_OUT, 1);
   chunks[0] = &isgn; fourcc[0] = 0x4e475349u; /* ISGN */
   chunks[1] = &osgn; fourcc[1] = 0x4e47534fu; /* OSGN */
   chunks[2] = &SHEX; fourcc[2] = 0x58454853u; /* SHEX */
   memset(&sfi, 0, sizeof(sfi));
   if (USE_FLAGS_UAV_LOAD_EXT)
   {
      sfi0[0] = 0x800; /* typed UAV loads of additional formats */
      sfi0[1] = 0;
      spv_push_n(&sfi, sfi0, 2);
      chunks[3] = &sfi;
      fourcc[3] = 0x30494653u; /* SFI0 */
      nchunks = 4;
   }
   total = 32 + 4 * nchunks;
   for (i = 0; i < nchunks; i++)
      total += 8 + chunks[i]->n * 4;
   out = (unsigned char *)calloc(1, total);
   memcpy(out, "DXBC", 4);
   dxh_put32(out + 20, 1);
   dxh_put32(out + 24, (u32)total);
   dxh_put32(out + 28, nchunks);
   off = 32 + 4 * nchunks;
   for (i = 0; i < nchunks; i++)
   {
      size_t j;
      dxh_put32(out + 32 + 4 * i, (u32)off);
      dxh_put32(out + off, fourcc[i]);
      dxh_put32(out + off + 4, (u32)(chunks[i]->n * 4));
      for (j = 0; j < chunks[i]->n; j++)
         dxh_put32(out + off + 8 + 4 * j, chunks[i]->w[j]);
      off += 8 + chunks[i]->n * 4;
   }
   dxbc_sign(out, (unsigned)total);
   f = fopen(path, "wb");
   if (!f)
      die("cannot write output");
   fwrite(out, 1, total, f);
   fclose(f);
   free(out);
}

static void write_info(const char *path)
{
   FILE *f = fopen(path, "w");
   unsigned i;
   const char *stage = EXEC == EXEC_VERTEX ? "RHI_D3D_STAGE_VS" :
      (EXEC == EXEC_FRAGMENT ? "RHI_D3D_STAGE_PS" : "RHI_D3D_STAGE_CS");
   if (!f)
      die("cannot write info");
   fprintf(f, "/* written by tools/spirv_d3d/spirv_dxbc, do not edit.\n"
         " * rhi_d3d_shader_info: stage, thread group, constant buffer rows\n"
         " * (cb0..cb13), vertex input mask, then bindings\n"
         " * {set, binding, kind, D3D11 slot}. */\n");
   fprintf(f, "{ %s, { %uu, %uu, %uu }, {", stage, LOCAL_SIZE[0], LOCAL_SIZE[1],
         LOCAL_SIZE[2]);
   for (i = 0; i < 14; i++)
      fprintf(f, " %uu%s", CB_SIZE[i], i == 13 ? "" : ",");
   {
      u32 inmask = 0;
      if (EXEC == EXEC_VERTEX)
         for (i = 0; i < NSIG_IN; i++)
            inmask |= 1u << SIG_IN[i].index;
      fprintf(f, " }, 0x%xu, %uu, {", inmask, NBINDS);
   }
   for (i = 0; i < NBINDS; i++)
      fprintf(f, "%s{ %uu, %uu, %uu, %uu }", i ? ", " : " ",
            BINDS[i].set == 0xffffffffu ? 255u : BINDS[i].set,
            BINDS[i].binding, BINDS[i].kind, BINDS[i].slot);
   fprintf(f, "%s} }\n", NBINDS ? " " : "");
   fclose(f);
}

/* ---------------------------------------------------------------- */
/* Driver                                                            */

static void parse_module(void)
{
   size_t i;
   T = (type_t *)calloc(BOUND, sizeof(type_t));
   D = (deco_t *)calloc(BOUND, sizeof(deco_t));
   MD = (member_deco_t **)calloc(BOUND, sizeof(member_deco_t *));
   DEF = (size_t *)calloc(BOUND, sizeof(size_t));
   VFIRST = (u32 *)calloc(BOUND, sizeof(u32));
   VN = (u32 *)calloc(BOUND, sizeof(u32));
   HAS_VAL = (u8 *)calloc(BOUND, 1);
   RES = (res_t *)calloc(BOUND, sizeof(res_t));
   PTR = (ptr_t *)calloc(BOUND, sizeof(ptr_t));
   VAR = (var_t *)calloc(BOUND, sizeof(var_t));
   BLK = (block_t *)calloc(BOUND, sizeof(block_t));
   (void)VIEWS;
   for (i = 5; i < NW; i += WC(i))
   {
      u32 op = OPC(i);
      if (!WC(i))
         die("bad instruction");
      switch (op)
      {
         case 11: /* OpExtInstImport */
            if (!strcmp((const char *)&W[i + 2], "GLSL.std.450"))
               GLSL_SET = W[i + 1];
            DEF[W[i + 1]] = i;
            break;
         case SOP_ENTRY_POINT:
            EXEC = W[i + 1];
            ENTRY_FN = W[i + 2];
            break;
         case SOP_EXECUTION_MODE:
            if (W[i + 2] == 17)  /* LocalSize */
            {
               LOCAL_SIZE[0] = W[i + 3];
               LOCAL_SIZE[1] = W[i + 4];
               LOCAL_SIZE[2] = W[i + 5];
            }
            break;
         case SOP_DECORATE:
         {
            deco_t *d = &D[W[i + 1]];
            u32 dec = W[i + 2];
            if (dec == DEC_BUILTIN) d->builtin = W[i + 3] + 1;
            else if (dec == DEC_LOCATION) d->location = W[i + 3] + 1;
            else if (dec == DEC_DESCRIPTOR_SET) d->set = W[i + 3] + 1;
            else if (dec == DEC_BINDING) d->binding = W[i + 3] + 1;
            else if (dec == DEC_ARRAY_STRIDE) d->stride = W[i + 3];
            else if (dec == DEC_FLAT) d->flat = 1;
            else if (dec == DEC_NO_PERSPECTIVE) d->noperspective = 1;
            else if (dec == DEC_CENTROID) d->centroid = 1;
            else if (dec == DEC_SAMPLE) d->sample = 1;
            else if (dec == DEC_NO_CONTRACTION) d->nocontraction = 1;
            else if (dec == DEC_NON_WRITABLE) d->nonwritable = 1;
            else if (dec == DEC_BLOCK) d->block = 1;
            else if (dec == DEC_BUFFER_BLOCK) d->bufferblock = 1;
            break;
         }
         case SOP_MEMBER_DECORATE:
         {
            u32 st = W[i + 1], m = W[i + 2], dec = W[i + 3];
            if (m >= MAX_MEMBERS)
               die("struct with too many members");
            if (!MD[st])
               MD[st] = (member_deco_t *)calloc(1, sizeof(member_deco_t));
            if (dec == DEC_OFFSET) MD[st]->offset[m] = W[i + 4];
            else if (dec == DEC_BUILTIN) MD[st]->builtin[m] = W[i + 4] + 1;
            else if (dec == DEC_MATRIX_STRIDE) MD[st]->matrix_stride[m] = W[i + 4];
            else if (dec == DEC_ROW_MAJOR) die("row-major matrix");
            break;
         }
         case SOP_TYPE_VOID: T[W[i + 1]].kind = TK_VOID; break;
         case SOP_TYPE_BOOL: T[W[i + 1]].kind = TK_BOOL; break;
         case SOP_TYPE_INT:
            if (W[i + 2] != 32)
               die("non-32-bit integer");
            T[W[i + 1]].kind = TK_INT;
            T[W[i + 1]].sign = (u8)W[i + 3];
            break;
         case SOP_TYPE_FLOAT:
            if (W[i + 2] != 32)
               die("non-32-bit float");
            T[W[i + 1]].kind = TK_FLOAT;
            break;
         case SOP_TYPE_VECTOR:
         case SOP_TYPE_MATRIX:
            T[W[i + 1]].kind = op == SOP_TYPE_VECTOR ? TK_VEC : TK_MAT;
            T[W[i + 1]].elem = W[i + 2];
            T[W[i + 1]].count = W[i + 3];
            break;
         case SOP_TYPE_ARRAY:
            T[W[i + 1]].kind = TK_ARRAY;
            T[W[i + 1]].elem = W[i + 2];
            T[W[i + 1]].count = const_u32(W[i + 3]);
            break;
         case SOP_TYPE_RUNTIME_ARRAY:
            T[W[i + 1]].kind = TK_RTARRAY;
            T[W[i + 1]].elem = W[i + 2];
            break;
         case SOP_TYPE_STRUCT:
            T[W[i + 1]].kind = TK_STRUCT;
            T[W[i + 1]].count = WC(i) - 2;
            T[W[i + 1]].at = i;
            break;
         case SOP_TYPE_POINTER:
            T[W[i + 1]].kind = TK_PTR;
            T[W[i + 1]].sc = W[i + 2];
            T[W[i + 1]].elem = W[i + 3];
            break;
         case SOP_TYPE_IMAGE:
            T[W[i + 1]].kind = TK_IMAGE;
            T[W[i + 1]].at = i;
            break;
         case SOP_TYPE_SAMPLER: T[W[i + 1]].kind = TK_SAMPLER; break;
         case SOP_TYPE_SAMPLED_IMAGE:
            T[W[i + 1]].kind = TK_SIMAGE;
            T[W[i + 1]].elem = W[i + 2];
            break;
         case SOP_TYPE_FUNCTION: T[W[i + 1]].kind = TK_FUNC; break;
         case SOP_CONSTANT: case SOP_CONSTANT_TRUE: case SOP_CONSTANT_FALSE:
         case SOP_CONSTANT_COMPOSITE: case SOP_CONSTANT_NULL: case SOP_UNDEF:
         case SOP_VARIABLE:
            DEF[W[i + 2]] = i;
            break;
         case 48: case 49: case 50: case 51: case 52:
            die("specialization constant left (run spv_lower)");
            break;
         case SOP_LABEL:
            BLK[W[i + 1]].label = i;
            break;
         default:
            if (WC(i) > 2 && op != SOP_STORE && op != SOP_DECORATE)
            {
               /* Result-bearing instructions in functions. */
               if (op >= 60 && op != SOP_LOOP_MERGE && op != SOP_SELECTION_MERGE &&
                     op != SOP_BRANCH && op != SOP_BRANCH_CONDITIONAL &&
                     op != SOP_SWITCH && op != SOP_IMAGE_WRITE &&
                     op != SOP_CONTROL_BARRIER && op != SOP_MEMORY_BARRIER &&
                     op != SOP_RETURN_VALUE)
                  DEF[W[i + 2]] = i;
               else if (op == SOP_EXT_INST || op == SOP_UNDEF)
                  DEF[W[i + 2]] = i;
            }
            break;
      }
   }
   /* Block layout. */
   for (i = 5; i < NW; i += WC(i))
      if (OPC(i) == SOP_LABEL)
      {
         u32 l = W[i + 1];
         size_t j = i + WC(i);
         while (OPC(j) == SOP_PHI)
            j += WC(j);
         BLK[l].body = j;
         for (; ; j += WC(j))
         {
            u32 o = OPC(j);
            if (o == SOP_SELECTION_MERGE || o == SOP_LOOP_MERGE)
               BLK[l].merge = j;
            if (o == SOP_BRANCH || o == SOP_BRANCH_CONDITIONAL || o == SOP_SWITCH ||
                  o == SOP_KILL || o == SOP_RETURN || o == SOP_RETURN_VALUE ||
                  o == SOP_UNREACHABLE)
            {
               BLK[l].term = j;
               break;
            }
         }
      }
}

int main(int argc, char **argv)
{
   spv_buf in;
   size_t i, fn = 0, entry_label = 0;
   u32 nfn = 0;
   if (argc != 3 && argc != 4)
   {
      fprintf(stderr, "usage: spirv_dxbc <in.spv> <out.dxbc> [<out.info.inc>]\n");
      return 1;
   }
   SRC = argv[1];
   spv_read(argv[1], &in);
   W = in.w;
   NW = in.n;
   BOUND = W[3];
   parse_module();

   /* Variables first: global ones, then the function's. */
   PINNED_LO = NVREG;
   for (i = 5; i < NW; i += WC(i))
   {
      if (OPC(i) == SOP_FUNCTION)
      {
         nfn++;
         fn = i;
      }
      if (OPC(i) == SOP_VARIABLE)
         setup_variable(W[i + 2]);
      if (OPC(i) == SOP_LABEL && !entry_label)
         entry_label = W[i + 1];
   }
   PINNED_HI = NVREG;
   if (nfn != 1)
      die("more than one function (inline first)");
   (void)fn;
   if (EXEC == EXEC_FRAGMENT)
   {
      if (NEED_PS_POS)
      {
         sig_t *s = &SIG_IN[NSIG_IN++];
         s->reg = 0; s->mask = 0xf; s->semantic = 1; s->comptype = 3;
         s->interp = IM_NOPERSPECTIVE;
      }
      if (NEED_PS_SAMPLE)
      {
         sig_t *s = &SIG_IN[NSIG_IN++];
         s->reg = 31; s->mask = 1; s->semantic = 3; s->comptype = 1;
         s->interp = IM_CONSTANT;
      }
   }

   /* Dynamic indices into function variables make them indexable. */
   for (i = 5; i < NW; i += WC(i))
      if (OPC(i) == SOP_ACCESS_CHAIN || OPC(i) == SOP_IN_BOUNDS_ACCESS_CHAIN)
      {
         u32 base = W[i + 3], j;
         if (DEF[base] && OPC(DEF[base]) == SOP_VARIABLE &&
               (VAR[base].kind == VAR_REGS))
            for (j = 4; j < WC(i); j++)
               if (!is_const(W[i + j]))
                  make_indexable(base);
      }

   /* Phis get their registers up front. */
   for (i = 5; i < NW; i += WC(i))
      if (OPC(i) == SOP_PHI)
      {
         u32 t = W[i + 1], n = type_nslots(t), s;
         view_t vv[64];
         if (n > 64)
            die("phi too large");
         for (s = 0; s < n; s++)
            vv[s] = vreg_view(new_vreg(), T[t].kind == TK_VEC ? T[t].count :
                  (T[t].kind == TK_MAT ? T[T[t].elem].count : 1));
         set_value(W[i + 2], vv, n);
      }

   if (NO_DXBC)
   {
      /* Multisampled storage images: D3D11 cannot write them. The info
       * still goes out (D3D12 has them in Shader Model 6.7). */
      remove(argv[2]);
      if (argc == 4)
         write_info(argv[3]);
      return 0;
   }
   /* Every constant, before anything asks for one's size. */
   for (i = 5; i < NW && OPC(i) != SOP_FUNCTION; i += WC(i))
   {
      u32 op = OPC(i);
      if ((op >= SOP_CONSTANT_TRUE && op <= SOP_CONSTANT_NULL && op != 45) ||
            op == SOP_UNDEF)
         if (!HAS_VAL[W[i + 2]])
            make_constant(W[i + 2]);
   }
   init_variables();
   emit_region((u32)entry_label, 0);
   if (!NIR || IR[NIR - 1].opc != OPC_RET)
   {
      flush_outputs();
      emit0(OPC_RET);
   }

   regalloc();
   emit_shex();
   write_container(argv[2]);
   if (argc == 4)
      write_info(argv[3]);
   return 0;
}
