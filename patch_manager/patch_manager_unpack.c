/* The packed formats PATCH_MANAGER_UNPACK_PORT unpacks
 * (patch_manager_unpack.h). */
#include "patch_manager_unpack.h"

#ifdef HAVE_CHD
#include <encodings/deflate.h>
#endif

size_t pm_unpack_lzss32(const uint8_t *src, size_t src_len,
      uint8_t *out, size_t out_max, size_t *used)
{
   size_t   left, p = 4, o = 0;
   unsigned bits = 0, flags = 0;

   *used = 0;
   if (src_len < 4)
      return 0;
   left = (size_t)src[0] | ((size_t)src[1] << 8) | ((size_t)src[2] << 16)
      | ((size_t)src[3] << 24);
   if (!left || left > src_len - 4)
      return 0;

   for (;;)
   {
      if (!bits)
      {
         flags = src[p++];
         bits  = 8;
         if (!--left)
            break;
      }
      if (flags & 1u)
      {
         if (o >= out_max)
            return 0;
         out[o++] = src[p++];
         if (!--left)
            break;
      }
      else
      {
         size_t   pos, len, from, end;
         unsigned lo, hi;
         if (left < 2)
            return 0;
         lo   = src[p];
         hi   = src[p + 1];
         p   += 2;
         pos  = lo | ((size_t)(hi & 0xF0u) << 4);
         len  = (size_t)(hi & 0x0Fu) + 3u;
         end  = o + len;
         /* how far back, in the window that began at 0xFEE */
         from = (o - (pos - 0xFEEu)) & 0xFFFu;
         if (from > o)
         {
            /* before the first byte: a zero for each, the length or not */
            size_t zeros = from - o;
            if (o + zeros > out_max)
               return 0;
            while (zeros--)
               out[o++] = 0;
            from = 0;
         }
         else
            from = o - from;
         if (end > out_max)
            return 0;
         while (o < end)
            out[o++] = out[from++];
         left -= 2;
         if (!left)
            break;
      }
      flags >>= 1;
      bits--;
   }
   *used = p;
   return o;
}

size_t pm_unpack_gzip(const uint8_t *src, size_t src_len,
      uint8_t *out, size_t out_max, size_t *used)
{
#ifdef HAVE_CHD
   size_t   p = 10, rd = 0, wrote = 0;
   unsigned flg;
   void    *z;
   int      ret;

   *used = 0;
   if (src_len < 18 || src[0] != 0x1F || src[1] != 0x8B || src[2] != 8)
      return 0;
   flg = src[3];
   if (flg & 0xE0u)
      return 0;
   if (flg & 4u)
   {
      if (p + 2 > src_len)
         return 0;
      p += 2 + ((size_t)src[p] | ((size_t)src[p + 1] << 8));
   }
   if (flg & 8u)
      while (p < src_len && src[p++])
         ;
   if (flg & 16u)
      while (p < src_len && src[p++])
         ;
   if (flg & 2u)
      p += 2;
   if (p >= src_len)
      return 0;

   z = rinflate_new(-15);
   if (!z)
      return 0;
   rinflate_set_in(z, src + p, src_len - p);
   rinflate_set_out(z, out, out_max);
   ret = rinflate_process(z, &rd, &wrote);
   /* (what it read ahead into its bits is not taken: the stream ends
    * where its bits do) */
   rd = (size_t)((rinflate_tell_bits(z) + 7u) / 8u);
   rinflate_free(z);
   if (ret != RDEFLATE_PROCESS_END)
      return 0;
   *used = p + rd;
   return wrote;
#else
   (void)src; (void)src_len; (void)out; (void)out_max;
   *used = 0;
   return 0;
#endif
}
