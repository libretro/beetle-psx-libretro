/* d3d9_asm: assembles Direct3D 9 shader model 3 assembly (vs_3_0 and
 * ps_3_0, the text Microsoft's assembler and D3DAssemble take) into the
 * bytecode a device's CreateVertexShader / CreatePixelShader take, and
 * writes the Direct3D 9 renderer's shader table,
 * rhi/shaders_d3d9/prebuilt/d3d9_shaders.inc.
 *
 * The renderer's shaders are written in this assembly and nothing
 * compiles them: there is no HLSL and no shader compiler, at build time
 * or in play. tools/d3d9_asm/check.sh says whether the table in the tree
 * is the sources', and tools/d3dhost/shader9_test.c has wine's
 * D3DAssemble make the same words from the same text.
 *
 *   d3d9_asm OUT.inc NAME=FILE.asm[:DEFINE[,DEFINE...]] ...
 *   d3d9_asm -E NAME=FILE.asm[:DEFINE[,DEFINE...]]
 *
 * The second form writes the lines of that shader that are assembled, as
 * they stand in the file, for another assembler to take.
 *
 * A shader is one file; NAME is what the renderer knows it by. The same
 * file may be listed under several names with different DEFINEs: a line
 * of the form
 *     .if DEFINE     /    .if !DEFINE     /    .else     /    .endif
 * keeps or drops the lines up to its .else or .endif (they nest).
 *     .macro NAME [PARAMETER...]    /    .endmacro
 * keeps the lines between for
 *     .use NAME [TEXT...]
 * to put in its own place, any number of times, with each \PARAMETER in
 * them the TEXT given for it (what has no space in it); .if lines among
 * them are gone by there. A macro may use one that was there before it.
 *
 * What is taken: the version line; dcl_<usage><n> for inputs and vs
 * outputs, dcl_2d for samplers, dcl for vPos; def; and the instructions
 * in the table below, with _sat and _pp on the mnemonic, a write mask on
 * the destination, and on a source a swizzle, a leading - and _abs.
 * No relative addressing, loops or subroutines. The words are the ones
 * Microsoft's compiler would write, as Windows refuses some that wine and
 * DXVK take: every def comes before the first dcl, and a sub is an add of
 * the second source with its sign turned.
 * C89. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

typedef unsigned long u32;   /* (at least 32 bits; only 32 are used) */

#define MAX_WORDS  16384
#define MAX_LINE   512
#define MAX_DEFS   16
#define MAX_NEST   16

static const char *asm_file;
static int         asm_line;

static void fail(const char *what, const char *arg)
{
   fprintf(stderr, "%s:%d: %s%s%s\n", asm_file, asm_line, what, arg ? ": " : "", arg ? arg : "");
   exit(1);
}

enum
{
   REG_TEMP = 0, REG_INPUT = 1, REG_CONST = 2, REG_OUTPUT = 6, REG_CONSTINT = 7,
   REG_COLOROUT = 8, REG_DEPTHOUT = 9, REG_SAMPLER = 10, REG_CONSTBOOL = 14, REG_MISC = 17
};

static u32 reg_bits(unsigned type, unsigned number)
{
   return 0x80000000ul | ((u32)(type & 7) << 28) | ((u32)(type & 0x18) << 8) | (number & 0x7ff);
}

static int component(int c)
{
   switch (c)
   {
      case 'x': case 'r': return 0;
      case 'y': case 'g': return 1;
      case 'z': case 'b': return 2;
      case 'w': case 'a': return 3;
   }
   return -1;
}

/* "r3", "vPos", "oC0"...: the register's type and number, and where the
 * name ends. */
static const char *parse_register(const char *s, unsigned *type, unsigned *number)
{
   static const struct { const char *name; unsigned type; int numbered; unsigned number; } names[] = {
      { "vPos",   REG_MISC,      0, 0 }, { "vFace", REG_MISC,     0, 1 },
      { "oDepth", REG_DEPTHOUT,  0, 0 }, { "oC",    REG_COLOROUT, 1, 0 },
      { "r",      REG_TEMP,      1, 0 }, { "v",     REG_INPUT,    1, 0 },
      { "c",      REG_CONST,     1, 0 }, { "s",     REG_SAMPLER,  1, 0 },
      { "o",      REG_OUTPUT,    1, 0 }, { "b",     REG_CONSTBOOL, 1, 0 },
      { "i",      REG_CONSTINT,  1, 0 }
   };
   unsigned i;
   for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
   {
      const size_t n = strlen(names[i].name);
      if (strncmp(s, names[i].name, n))
         continue;
      if (!names[i].numbered)
      {
         *type   = names[i].type;
         *number = names[i].number;
         return s + n;
      }
      if (isdigit((unsigned char)s[n]))
      {
         *type   = names[i].type;
         *number = (unsigned)strtoul(s + n, (char **)&s, 10);
         return s;
      }
   }
   fail("not a register", s);
   return s;
}

static u32 parse_dest(const char *s, u32 modifier)
{
   unsigned type, number;
   u32 mask = 0;
   s = parse_register(s, &type, &number);
   if (*s == '.')
   {
      for (s++; *s; s++)
      {
         const int c = component(*s);
         if (c < 0)
            fail("bad write mask", s);
         mask |= 1ul << c;
      }
   }
   else if (*s)
      fail("bad destination", s);
   else
      mask = 0xf;
   return reg_bits(type, number) | (mask << 16) | (modifier << 20);
}

static u32 parse_source(const char *s)
{
   unsigned type, number, n = 0, last = 0, k;
   u32 swizzle = 0, modifier = 0;
   int negate = 0, absolute = 0;
   if (*s == '-')
   {
      negate = 1;
      s++;
   }
   s = parse_register(s, &type, &number);
   if (!strncmp(s, "_abs", 4))
   {
      absolute = 1;
      s += 4;
   }
   if (*s == '.')
   {
      for (s++; *s; s++)
      {
         const int c = component(*s);
         if (c < 0 || n == 4)
            fail("bad swizzle", s);
         swizzle |= (u32)c << (2 * n);
         last = (unsigned)c;
         n++;
      }
      if (!n)
         fail("empty swizzle", NULL);
      /* (the last component named fills the rest) */
      for (k = n; k < 4; k++)
         swizzle |= (u32)last << (2 * k);
   }
   else if (*s)
      fail("bad source", s);
   else
      swizzle = 0xe4;
   if (absolute)
      modifier = negate ? 0xc : 0xb;
   else if (negate)
      modifier = 0x1;
   return reg_bits(type, number) | (swizzle << 16) | (modifier << 24);
}

static const struct { const char *name; unsigned opcode; int has_dest; int sources; } ops[] = {
   { "nop", 0, 0, 0 },   { "mov", 1, 1, 1 },   { "add", 2, 1, 2 },   { "sub", 3, 1, 2 },
   { "mad", 4, 1, 3 },   { "mul", 5, 1, 2 },   { "rcp", 6, 1, 1 },   { "rsq", 7, 1, 1 },
   { "dp3", 8, 1, 2 },   { "dp4", 9, 1, 2 },   { "min", 10, 1, 2 },  { "max", 11, 1, 2 },
   { "slt", 12, 1, 2 },  { "sge", 13, 1, 2 },  { "exp", 14, 1, 1 },  { "log", 15, 1, 1 },
   { "lrp", 18, 1, 3 },  { "frc", 19, 1, 1 },  { "pow", 32, 1, 2 },  { "abs", 35, 1, 1 },
   { "nrm", 36, 1, 1 },  { "rep", 38, 0, 1 },  { "endrep", 39, 0, 0 },
   { "if", 40, 0, 1 },   { "else", 42, 0, 0 }, { "endif", 43, 0, 0 },
   { "texkill", 65, 1, 0 }, { "texld", 66, 1, 2 }, { "cmp", 88, 1, 3 }, { "dp2add", 90, 1, 3 },
   { "dsx", 91, 1, 1 },  { "dsy", 92, 1, 1 },  { "texldl", 95, 1, 2 }
};

static const struct { const char *name; unsigned usage; } usages[] = {
   { "position", 0 }, { "blendweight", 1 }, { "blendindices", 2 }, { "normal", 3 },
   { "psize", 4 },    { "texcoord", 5 },    { "tangent", 6 },      { "binormal", 7 },
   { "color", 10 },   { "fog", 11 },        { "depth", 12 }
};

static const struct { const char *name; unsigned code; } comparisons[] = {
   { "gt", 1 }, { "eq", 2 }, { "ge", 3 }, { "lt", 4 }, { "ne", 5 }, { "le", 6 }
};

static u32    words[MAX_WORDS];
static size_t n_words;
static size_t def_words;              /* where the defs end */

static void emit(u32 w)
{
   if (n_words == MAX_WORDS)
      fail("shader too long", NULL);
   words[n_words++] = w & 0xfffffffful;
}

static u32 float_bits(const char *s)
{
   union { float f; unsigned char b[4]; } u;
   char *end;
   u.f = (float)strtod(s, &end);
   if (end == s || *end)
      fail("not a number", s);
   /* (IEEE single, whichever way round this machine keeps it) */
   {
      const unsigned one = 1;
      if (*(const unsigned char *)&one)
         return (u32)u.b[0] | ((u32)u.b[1] << 8) | ((u32)u.b[2] << 16) | ((u32)u.b[3] << 24);
      return (u32)u.b[3] | ((u32)u.b[2] << 8) | ((u32)u.b[1] << 16) | ((u32)u.b[0] << 24);
   }
}

static char *trim(char *s)
{
   char *e;
   while (isspace((unsigned char)*s))
      s++;
   e = s + strlen(s);
   while (e > s && isspace((unsigned char)e[-1]))
      *--e = 0;
   return s;
}

/* One line, already without its comment: "mnemonic operand, operand..." */
/* (a rep's source is a whole number: i0, as it is)
 * What Windows holds an instruction to, and makes no shader that breaks:
 * wine and DXVK take it all the same, so it is told here. One constant
 * register read, and one input; a power, or a vector made of length 1, not
 * written to the register it is of; one component for what is of one. */
static void check_rules(const char *mnemonic, unsigned opcode, const u32 *w, int has_dest, int n)
{
   int      k, constant = -1, input = -1;
   if (opcode == 38 && ((w[0] >> 28) & 7) != REG_CONSTINT)
      fail("not repeated by a whole number", mnemonic);
   for (k = has_dest; k < n; k++)
   {
      const unsigned type = (unsigned)(((w[k] >> 28) & 7) | ((w[k] >> 8) & 0x18));
      const int      reg  = (int)(w[k] & 0x7ff);
      if (type == 2)
      {
         if (constant >= 0 && constant != reg)
            fail("two constant registers read by one instruction", mnemonic);
         constant = reg;
      }
      if (type == 1)
      {
         if (input >= 0 && input != reg)
            fail("two input registers read by one instruction", mnemonic);
         input = reg;
      }
      if (     (opcode == 6 || opcode == 7 || opcode == 14 || opcode == 15 || opcode == 32 || opcode == 40)
            && ((w[k] >> 16) & 0xff) != ((w[k] >> 16) & 3) * 0x55)
         fail("more than one component of what takes one", mnemonic);
      if (     type == 0 && ((opcode == 32 && k == 2) || opcode == 36)
            && !(((w[0] >> 28) & 7) | ((w[0] >> 8) & 0x18)) && (int)(w[0] & 0x7ff) == reg)
         fail("written to the register it reads", mnemonic);
   }
}

/* The def just read goes before the declarations, where Microsoft's
 * compiler has them all. */
static void constant_first(void)
{
   u32 def[6];
   size_t k;
   for (k = 0; k < 6; k++)
      def[k] = words[n_words - 6 + k];
   for (k = n_words - 1; k >= def_words + 6; k--)
      words[k] = words[k - 6];
   for (k = 0; k < 6; k++)
      words[def_words + k] = def[k];
   def_words += 6;
}

/* A source with its sign turned */
static u32 negated(u32 source)
{
   switch ((source >> 24) & 15)
   {
      case 0: case 1:   return source ^ (1ul << 24);        /* a, -a */
      case 11: case 12: return source ^ (7ul << 24);        /* |a|, -|a| */
   }
   fail("cannot be taken from anything", NULL);
   return source;
}

static void assemble_line(char *line)
{
   char *operands[5];
   int   n_operands = 0;
   char *mnemonic = line, *p = line;
   u32   modifier = 0;
   unsigned i;

   while (*p && !isspace((unsigned char)*p))
      p++;
   if (*p)
   {
      *p++ = 0;
      p = trim(p);
      while (*p)
      {
         char *comma = strchr(p, ',');
         if (n_operands == 5)
            fail("too many operands", NULL);
         if (comma)
            *comma = 0;
         operands[n_operands++] = trim(p);
         if (!comma)
            break;
         p = comma + 1;
      }
   }

   if (!strcmp(mnemonic, "vs_3_0") || !strcmp(mnemonic, "ps_3_0"))
   {
      if (n_words)
         fail("the version comes first", NULL);
      emit(mnemonic[0] == 'v' ? 0xfffe0300ul : 0xffff0300ul);
      return;
   }
   if (!n_words)
      fail("no vs_3_0 or ps_3_0 line", NULL);

   if (!strcmp(mnemonic, "def"))
   {
      if (n_operands != 5)
         fail("def takes a register and four numbers", NULL);
      emit(0x51ul | (5ul << 24));
      emit(parse_dest(operands[0], 0));
      for (i = 1; i < 5; i++)
         emit(float_bits(operands[i]));
      constant_first();
      return;
   }
   if (!strncmp(mnemonic, "dcl", 3) && (mnemonic[3] == 0 || mnemonic[3] == '_'))
   {
      u32 usage = 0x80000000ul;
      if (n_operands != 1)
         fail("dcl takes one register", NULL);
      if (!strcmp(mnemonic, "dcl_2d"))
         usage |= 2ul << 27;
      else if (mnemonic[3])
      {
         const char *u = mnemonic + 4;
         for (i = 0; i < sizeof(usages) / sizeof(usages[0]); i++)
         {
            const size_t n = strlen(usages[i].name);
            if (!strncmp(u, usages[i].name, n) && (u[n] == 0 || isdigit((unsigned char)u[n])))
            {
               usage |= usages[i].usage | ((u32)strtoul(u + n, NULL, 10) << 16);
               break;
            }
         }
         if (i == sizeof(usages) / sizeof(usages[0]))
            fail("not a usage", u);
      }
      emit(0x1ful | (2ul << 24));
      emit(usage);
      emit(parse_dest(operands[0], 0));
      return;
   }
   if (!strncmp(mnemonic, "if_", 3))
   {
      for (i = 0; i < sizeof(comparisons) / sizeof(comparisons[0]); i++)
         if (!strcmp(mnemonic + 3, comparisons[i].name))
            break;
      if (i == sizeof(comparisons) / sizeof(comparisons[0]) || n_operands != 2)
         fail("if_gt/eq/ge/lt/ne/le takes two sources", NULL);
      emit(41ul | (2ul << 24) | ((u32)comparisons[i].code << 16));
      emit(parse_source(operands[0]));
      emit(parse_source(operands[1]));
      return;
   }

   /* mnemonic[_sat][_pp] */
   for (;;)
   {
      char *u = strrchr(mnemonic, '_');
      if (u && !strcmp(u, "_sat"))
         modifier |= 1;
      else if (u && !strcmp(u, "_pp"))
         modifier |= 2;
      else
         break;
      *u = 0;
   }
   for (i = 0; i < sizeof(ops) / sizeof(ops[0]); i++)
      if (!strcmp(mnemonic, ops[i].name))
         break;
   if (i == sizeof(ops) / sizeof(ops[0]))
      fail("not an instruction", mnemonic);
   if (n_operands != ops[i].has_dest + ops[i].sources)
      fail("wrong number of operands for", mnemonic);
   if (modifier && !ops[i].has_dest)
      fail("a modifier needs a destination", mnemonic);
   emit(ops[i].opcode | ((u32)n_operands << 24));
   {
      int k = 0;
      if (ops[i].has_dest)
         emit(parse_dest(operands[k++], modifier));
      for (; k < n_operands; k++)
         emit(parse_source(operands[k]));
      /* Windows makes no shader with a sub in it, which Microsoft's own
       * assembler writes as an add too */
      if (ops[i].opcode == 3)
      {
         words[n_words - 4] = 2ul | (3ul << 24);
         words[n_words - 1] = negated(words[n_words - 1]);
      }
      check_rules(mnemonic, ops[i].opcode, words + n_words - n_operands, ops[i].has_dest, n_operands);
   }
}

static int defined(const char *name, char defs[MAX_DEFS][64], int n_defs)
{
   int i;
   for (i = 0; i < n_defs; i++)
      if (!strcmp(defs[i], name))
         return 1;
   return 0;
}

#define MAX_MACROS     32
#define MAX_PARAMETERS 20
#define MAX_USES       4
static struct { char name[64], text[16384], parameters[MAX_PARAMETERS][32]; int n_parameters; } macros[MAX_MACROS];
static int n_macros;

/* Where the .if lines have got to */
static int keep[MAX_NEST + 1];        /* is this level's text taken */
static int seen_else[MAX_NEST + 1];
static int depth;

/* The next word of *s, which it is taken off; NULL when there is none */
static char *next_word(char **s)
{
   char *word;
   while (isspace((unsigned char)**s))
      (*s)++;
   if (!**s)
      return NULL;
   for (word = *s; **s && !isspace((unsigned char)**s); (*s)++)
      ;
   if (**s)
      *(*s)++ = 0;
   return word;
}

/* A macro's line with what was given for its parameters */
static void fill_in(char *to, const char *from, size_t length, int macro, char *const *given)
{
   size_t n = 0;
   const char *end = from + length;
   while (from < end)
   {
      const char *put = from;
      size_t      len = 1;
      if (*from == '\\')
      {
         size_t name = 0;
         int    i;
         from++;
         while (from + name < end && (isalnum((unsigned char)from[name]) || from[name] == '_'))
            name++;
         for (i = 0; i < macros[macro].n_parameters; i++)
            if (strlen(macros[macro].parameters[i]) == name && !strncmp(macros[macro].parameters[i], from, name))
               break;
         if (i == macros[macro].n_parameters)
            fail("not a parameter of the macro", macros[macro].name);
         put   = given[i];
         len   = strlen(put);
         from += name;
      }
      else
         from++;
      if (n + len + 1 > MAX_LINE)
         fail("line too long", NULL);
      memcpy(to + n, put, len);
      n += len;
   }
   to[n] = 0;
}

static void assemble_text_line(const char *whole, char defs[MAX_DEFS][64], int n_defs, FILE *text, int uses)
{
   char line[MAX_LINE], *s, *c;
   strcpy(line, whole);
   if ((c = strchr(line, ';')))
      *c = 0;
   if ((c = strstr(line, "//")))
      *c = 0;
   s = trim(line);
   if (!*s)
      return;
   if (!strncmp(s, ".if", 3) && isspace((unsigned char)s[3]))
   {
      const char *name = trim(s + 3);
      int want = 1;
      if (depth == MAX_NEST)
         fail(".if nested too deep", NULL);
      if (*name == '!')
      {
         want = 0;
         name = trim((char *)name + 1);
      }
      depth++;
      keep[depth]      = keep[depth - 1] && defined(name, defs, n_defs) == want;
      seen_else[depth] = 0;
      return;
   }
   if (!strcmp(s, ".else"))
   {
      if (!depth || seen_else[depth])
         fail(".else without .if", NULL);
      seen_else[depth] = 1;
      keep[depth]      = keep[depth - 1] && !keep[depth];
      return;
   }
   if (!strcmp(s, ".endif"))
   {
      if (!depth)
         fail(".endif without .if", NULL);
      depth--;
      return;
   }
   if (!strncmp(s, ".use", 4) && isspace((unsigned char)s[4]))
   {
      const char *name, *at, *end;
      char *rest = s + 4, *given[MAX_PARAMETERS], *word;
      int i, n_given = 0, outside = depth;
      if (uses == MAX_USES)
         fail("a macro in a macro too deep", NULL);
      name = next_word(&rest);
      if (!name)
         fail(".use of what", NULL);
      while ((word = next_word(&rest)))
      {
         if (n_given == MAX_PARAMETERS)
            fail("too much for the macro", name);
         given[n_given++] = word;
      }
      for (i = 0; i < n_macros && strcmp(macros[i].name, name); i++)
         ;
      if (i == n_macros)
         fail("no macro", name);
      if (n_given != macros[i].n_parameters)
         fail("not as many as the macro has parameters", name);
      if (!keep[depth])
         return;
      for (at = macros[i].text; *at; at = end + 1)
      {
         char one[MAX_LINE];
         end = strchr(at, '\n');
         fill_in(one, at, (size_t)(end - at) + 1, i, given);
         assemble_text_line(one, defs, n_defs, text, uses + 1);
      }
      if (depth != outside)
         fail("an .if left open in the macro", name);
      return;
   }
   if (s[0] == '.')
      fail("not a directive", s);
   if (keep[depth])
   {
      if (text)
         fputs(whole, text);
      assemble_line(s);
   }
}

static void assemble_file(const char *path, char defs[MAX_DEFS][64], int n_defs, FILE *text)
{
   char  line[MAX_LINE], copy[MAX_LINE];
   int   recording = 0;
   FILE *f = fopen(path, "r");
   if (!f)
   {
      fprintf(stderr, "d3d9_asm: cannot read %s\n", path);
      exit(1);
   }
   asm_file = path;
   asm_line = 0;
   n_words  = 0;
   def_words = 1;
   n_macros = 0;
   depth    = 0;
   keep[0]  = 1;
   while (fgets(line, sizeof(line), f))
   {
      char *s;
      asm_line++;
      if (!strchr(line, '\n'))
      {
         if (!feof(f) || strlen(line) + 2 > sizeof(line))
            fail("line too long", NULL);
         strcat(line, "\n");
      }
      strcpy(copy, line);
      s = trim(copy);
      if (!strncmp(s, ".macro", 6) && isspace((unsigned char)s[6]))
      {
         char *rest = s + 6, *word;
         const char *name = next_word(&rest);
         int n = 0;
         if (recording || n_macros == MAX_MACROS || !name || strlen(name) >= sizeof(macros[0].name))
            fail("not a macro there", name);
         strcpy(macros[n_macros].name, name);
         while ((word = next_word(&rest)))
         {
            if (n == MAX_PARAMETERS || strlen(word) >= sizeof(macros[0].parameters[0]))
               fail("not a parameter", word);
            strcpy(macros[n_macros].parameters[n++], word);
         }
         macros[n_macros].n_parameters = n;
         macros[n_macros].text[0] = 0;
         recording = 1;
      }
      else if (!strcmp(s, ".endmacro"))
      {
         if (!recording)
            fail(".endmacro without .macro", NULL);
         recording = 0;
         n_macros++;
      }
      else if (recording)
      {
         if (strlen(macros[n_macros].text) + strlen(line) >= sizeof(macros[0].text))
            fail("macro too long", NULL);
         strcat(macros[n_macros].text, line);
      }
      else
         assemble_text_line(line, defs, n_defs, text, 0);
   }
   if (recording)
      fail(".macro without .endmacro", NULL);
   if (depth)
      fail(".if without .endif", NULL);
   if (!n_words)
      fail("empty shader", NULL);
   emit(0x0000fffful);
   fclose(f);
}

int main(int argc, char **argv)
{
   FILE *out;
   int   a, text_only = argc == 3 && !strcmp(argv[1], "-E");
   if (argc < 3)
   {
      fprintf(stderr, "usage: %s OUT.inc NAME=FILE.asm[:DEFINE[,DEFINE...]] ...\n", argv[0]);
      return 2;
   }
   out = text_only ? stdout : fopen(argv[1], "w");
   if (!out)
   {
      fprintf(stderr, "d3d9_asm: cannot write %s\n", argv[1]);
      return 1;
   }
   if (!text_only)
   fprintf(out, "/* The Direct3D 9 renderer's shaders as bytecode: made by\n"
         " * tools/d3d9_asm/build.sh from rhi/shaders_d3d9. Not to be edited. */\n");
   for (a = 2; a < argc; a++)
   {
      char   name[64], path[512], defs[MAX_DEFS][64];
      int    n_defs = 0;
      size_t i;
      const char *eq = strchr(argv[a], '='), *colon;
      if (!eq || (size_t)(eq - argv[a]) >= sizeof(name))
      {
         fprintf(stderr, "d3d9_asm: NAME=FILE expected, not %s\n", argv[a]);
         return 2;
      }
      memcpy(name, argv[a], (size_t)(eq - argv[a]));
      name[eq - argv[a]] = 0;
      colon = strchr(eq + 1, ':');
      if ((size_t)((colon ? colon : eq + 1 + strlen(eq + 1)) - (eq + 1)) >= sizeof(path))
         return 2;
      memcpy(path, eq + 1, (size_t)((colon ? colon : eq + 1 + strlen(eq + 1)) - (eq + 1)));
      path[(colon ? colon : eq + 1 + strlen(eq + 1)) - (eq + 1)] = 0;
      while (colon && colon[1])
      {
         const char *end = strchr(colon + 1, ',');
         size_t      len = end ? (size_t)(end - colon - 1) : strlen(colon + 1);
         if (n_defs == MAX_DEFS || len >= sizeof(defs[0]))
            return 2;
         memcpy(defs[n_defs], colon + 1, len);
         defs[n_defs++][len] = 0;
         colon = end;
      }
      assemble_file(path, defs, n_defs, text_only ? out : NULL);
      if (text_only)
         return 0;
      fprintf(out, "static const DWORD rhi_d3d9_code_%s[%lu] = {", name, (unsigned long)n_words);
      for (i = 0; i < n_words; i++)
         fprintf(out, "%s0x%08lxul%s", i % 6 ? " " : "\n   ", words[i], i + 1 < n_words ? "," : "");
      fprintf(out, "\n};\n");
   }
   /* Every shader by name, for the tools that go through them all. */
   fprintf(out, "#ifdef RHI_D3D9_SHADER_LIST\nstatic const struct { const char *name; const DWORD *code; unsigned words; }"
         " rhi_d3d9_shaders[%d] = {\n", argc - 2);
   for (a = 2; a < argc; a++)
   {
      const int n = (int)(strchr(argv[a], '=') - argv[a]);
      fprintf(out, "   { \"%.*s\", rhi_d3d9_code_%.*s, sizeof(rhi_d3d9_code_%.*s) / sizeof(DWORD) }%s\n",
            n, argv[a], n, argv[a], n, argv[a], a + 1 < argc ? "," : "");
   }
   fprintf(out, "};\n#endif\n");
   fclose(out);
   return 0;
}
