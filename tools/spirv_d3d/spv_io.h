/* spv_io.h: reading and writing SPIR-V modules for the D3D shader
 * tools (spv_lower, spirv_dxbc, dxil_hash). A module is read from a
 * binary .spv or from a glslc -mfmt=c .inc. C89. Build tools only. */

#ifndef SPV_IO_H
#define SPV_IO_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int u32;

typedef struct spv_buf
{
   u32 *w;
   size_t n;
   size_t cap;
} spv_buf;

static void spv_die(const char *msg, const char *arg)
{
   fprintf(stderr, "error: %s%s%s\n", msg, arg ? ": " : "", arg ? arg : "");
   exit(1);
}

static void spv_push(spv_buf *b, u32 v)
{
   if (b->n == b->cap)
   {
      b->cap = b->cap ? b->cap * 2 : 1024;
      b->w = (u32 *)realloc(b->w, b->cap * sizeof(u32));
      if (!b->w)
         spv_die("out of memory", NULL);
   }
   b->w[b->n++] = v;
}

static void spv_push_n(spv_buf *b, const u32 *v, size_t n)
{
   size_t i;
   for (i = 0; i < n; i++)
      spv_push(b, v[i]);
}

static unsigned char *spv_slurp(const char *path, size_t *len)
{
   FILE *f = fopen(path, "rb");
   unsigned char *d;
   long l;
   if (!f)
      spv_die("cannot open", path);
   fseek(f, 0, SEEK_END);
   l = ftell(f);
   fseek(f, 0, SEEK_SET);
   d = (unsigned char *)malloc((size_t)l + 1);
   if (!d || fread(d, 1, (size_t)l, f) != (size_t)l)
      spv_die("cannot read", path);
   fclose(f);
   d[l] = 0;
   *len = (size_t)l;
   return d;
}

/* Binary SPIR-V, or the 0x... words of a C initialiser. */
static void spv_read(const char *path, spv_buf *out)
{
   size_t len, i;
   unsigned char *d = spv_slurp(path, &len);
   memset(out, 0, sizeof(*out));
   if (len >= 4 && d[0] == 0x03 && d[1] == 0x02 && d[2] == 0x23 && d[3] == 0x07)
   {
      for (i = 0; i + 4 <= len; i += 4)
         spv_push(out, (u32)d[i] | ((u32)d[i + 1] << 8) |
               ((u32)d[i + 2] << 16) | ((u32)d[i + 3] << 24));
   }
   else
   {
      char *p = (char *)d;
      while ((p = strstr(p, "0x")) != NULL)
      {
         char *e;
         unsigned long v = strtoul(p, &e, 16);
         spv_push(out, (u32)v);
         p = e;
      }
   }
   free(d);
   if (out->n < 5 || out->w[0] != 0x07230203u)
      spv_die("not a SPIR-V module", path);
}

static void spv_write(const char *path, const u32 *w, size_t n)
{
   FILE *f = fopen(path, "wb");
   size_t i;
   if (!f)
      spv_die("cannot write", path);
   for (i = 0; i < n; i++)
   {
      unsigned char b[4];
      b[0] = (unsigned char)(w[i] & 0xff);
      b[1] = (unsigned char)((w[i] >> 8) & 0xff);
      b[2] = (unsigned char)((w[i] >> 16) & 0xff);
      b[3] = (unsigned char)((w[i] >> 24) & 0xff);
      fwrite(b, 1, 4, f);
   }
   fclose(f);
}

#ifdef SPV_IO_C_BYTES
/* Bytes as a C initialiser of unsigned chars, 16 to a line. */
static void spv_write_c_bytes(FILE *f, const unsigned char *d, size_t n)
{
   size_t i;
   fputs("{\n", f);
   for (i = 0; i < n; i++)
      fprintf(f, "%s0x%02x%s", (i % 16) ? "" : "   ", d[i],
            i + 1 == n ? "\n" : ((i % 16) == 15 ? ",\n" : ","));
   fputs("}\n", f);
}
#endif

#endif
