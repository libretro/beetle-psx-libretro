/* dxbc_hash.h: the checksum of a DXBC/DXIL container (bytes 4..19).
 *
 * D3D checks it on every shader it is given. It is MD5 with its own
 * ending: over the container from byte 20 on, with the bit count put at
 * the start of the last block and (bits >> 2) | 1 at its end
 * (DirectXShaderCompiler's ComputeHashRetail, open source since 2024;
 * the same function as Wine/vkd3d's dxbc checksum). The same hash signs
 * DXBC and DXIL. C89. Build tools only. */

#ifndef DXBC_HASH_H
#define DXBC_HASH_H

#include <string.h>

typedef struct dxbc_md5
{
   unsigned int buf[4];
   unsigned int bits;
   unsigned char in[64];
} dxbc_md5;

#define DXH_F1(x, y, z) (z ^ (x & (y ^ z)))
#define DXH_F2(x, y, z) DXH_F1(z, x, y)
#define DXH_F3(x, y, z) (x ^ y ^ z)
#define DXH_F4(x, y, z) (y ^ (x | ~z))
#define DXH_STEP(f, w, x, y, z, data, s) \
   (w += f(x, y, z) + data, w = (w << s) | ((w & 0xffffffffu) >> (32 - s)), \
    w += x)

static unsigned int dxh_le32(const unsigned char *p)
{
   return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
      ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static void dxh_transform(unsigned int buf[4], const unsigned char *block)
{
   unsigned int in[16], a = buf[0], b = buf[1], c = buf[2], d = buf[3];
   int i;
   for (i = 0; i < 16; i++)
      in[i] = dxh_le32(block + 4 * i);

   DXH_STEP(DXH_F1, a, b, c, d, in[0] + 0xd76aa478u, 7);
   DXH_STEP(DXH_F1, d, a, b, c, in[1] + 0xe8c7b756u, 12);
   DXH_STEP(DXH_F1, c, d, a, b, in[2] + 0x242070dbu, 17);
   DXH_STEP(DXH_F1, b, c, d, a, in[3] + 0xc1bdceeeu, 22);
   DXH_STEP(DXH_F1, a, b, c, d, in[4] + 0xf57c0fafu, 7);
   DXH_STEP(DXH_F1, d, a, b, c, in[5] + 0x4787c62au, 12);
   DXH_STEP(DXH_F1, c, d, a, b, in[6] + 0xa8304613u, 17);
   DXH_STEP(DXH_F1, b, c, d, a, in[7] + 0xfd469501u, 22);
   DXH_STEP(DXH_F1, a, b, c, d, in[8] + 0x698098d8u, 7);
   DXH_STEP(DXH_F1, d, a, b, c, in[9] + 0x8b44f7afu, 12);
   DXH_STEP(DXH_F1, c, d, a, b, in[10] + 0xffff5bb1u, 17);
   DXH_STEP(DXH_F1, b, c, d, a, in[11] + 0x895cd7beu, 22);
   DXH_STEP(DXH_F1, a, b, c, d, in[12] + 0x6b901122u, 7);
   DXH_STEP(DXH_F1, d, a, b, c, in[13] + 0xfd987193u, 12);
   DXH_STEP(DXH_F1, c, d, a, b, in[14] + 0xa679438eu, 17);
   DXH_STEP(DXH_F1, b, c, d, a, in[15] + 0x49b40821u, 22);

   DXH_STEP(DXH_F2, a, b, c, d, in[1] + 0xf61e2562u, 5);
   DXH_STEP(DXH_F2, d, a, b, c, in[6] + 0xc040b340u, 9);
   DXH_STEP(DXH_F2, c, d, a, b, in[11] + 0x265e5a51u, 14);
   DXH_STEP(DXH_F2, b, c, d, a, in[0] + 0xe9b6c7aau, 20);
   DXH_STEP(DXH_F2, a, b, c, d, in[5] + 0xd62f105du, 5);
   DXH_STEP(DXH_F2, d, a, b, c, in[10] + 0x02441453u, 9);
   DXH_STEP(DXH_F2, c, d, a, b, in[15] + 0xd8a1e681u, 14);
   DXH_STEP(DXH_F2, b, c, d, a, in[4] + 0xe7d3fbc8u, 20);
   DXH_STEP(DXH_F2, a, b, c, d, in[9] + 0x21e1cde6u, 5);
   DXH_STEP(DXH_F2, d, a, b, c, in[14] + 0xc33707d6u, 9);
   DXH_STEP(DXH_F2, c, d, a, b, in[3] + 0xf4d50d87u, 14);
   DXH_STEP(DXH_F2, b, c, d, a, in[8] + 0x455a14edu, 20);
   DXH_STEP(DXH_F2, a, b, c, d, in[13] + 0xa9e3e905u, 5);
   DXH_STEP(DXH_F2, d, a, b, c, in[2] + 0xfcefa3f8u, 9);
   DXH_STEP(DXH_F2, c, d, a, b, in[7] + 0x676f02d9u, 14);
   DXH_STEP(DXH_F2, b, c, d, a, in[12] + 0x8d2a4c8au, 20);

   DXH_STEP(DXH_F3, a, b, c, d, in[5] + 0xfffa3942u, 4);
   DXH_STEP(DXH_F3, d, a, b, c, in[8] + 0x8771f681u, 11);
   DXH_STEP(DXH_F3, c, d, a, b, in[11] + 0x6d9d6122u, 16);
   DXH_STEP(DXH_F3, b, c, d, a, in[14] + 0xfde5380cu, 23);
   DXH_STEP(DXH_F3, a, b, c, d, in[1] + 0xa4beea44u, 4);
   DXH_STEP(DXH_F3, d, a, b, c, in[4] + 0x4bdecfa9u, 11);
   DXH_STEP(DXH_F3, c, d, a, b, in[7] + 0xf6bb4b60u, 16);
   DXH_STEP(DXH_F3, b, c, d, a, in[10] + 0xbebfbc70u, 23);
   DXH_STEP(DXH_F3, a, b, c, d, in[13] + 0x289b7ec6u, 4);
   DXH_STEP(DXH_F3, d, a, b, c, in[0] + 0xeaa127fau, 11);
   DXH_STEP(DXH_F3, c, d, a, b, in[3] + 0xd4ef3085u, 16);
   DXH_STEP(DXH_F3, b, c, d, a, in[6] + 0x04881d05u, 23);
   DXH_STEP(DXH_F3, a, b, c, d, in[9] + 0xd9d4d039u, 4);
   DXH_STEP(DXH_F3, d, a, b, c, in[12] + 0xe6db99e5u, 11);
   DXH_STEP(DXH_F3, c, d, a, b, in[15] + 0x1fa27cf8u, 16);
   DXH_STEP(DXH_F3, b, c, d, a, in[2] + 0xc4ac5665u, 23);

   DXH_STEP(DXH_F4, a, b, c, d, in[0] + 0xf4292244u, 6);
   DXH_STEP(DXH_F4, d, a, b, c, in[7] + 0x432aff97u, 10);
   DXH_STEP(DXH_F4, c, d, a, b, in[14] + 0xab9423a7u, 15);
   DXH_STEP(DXH_F4, b, c, d, a, in[5] + 0xfc93a039u, 21);
   DXH_STEP(DXH_F4, a, b, c, d, in[12] + 0x655b59c3u, 6);
   DXH_STEP(DXH_F4, d, a, b, c, in[3] + 0x8f0ccc92u, 10);
   DXH_STEP(DXH_F4, c, d, a, b, in[10] + 0xffeff47du, 15);
   DXH_STEP(DXH_F4, b, c, d, a, in[1] + 0x85845dd1u, 21);
   DXH_STEP(DXH_F4, a, b, c, d, in[8] + 0x6fa87e4fu, 6);
   DXH_STEP(DXH_F4, d, a, b, c, in[15] + 0xfe2ce6e0u, 10);
   DXH_STEP(DXH_F4, c, d, a, b, in[6] + 0xa3014314u, 15);
   DXH_STEP(DXH_F4, b, c, d, a, in[13] + 0x4e0811a1u, 21);
   DXH_STEP(DXH_F4, a, b, c, d, in[4] + 0xf7537e82u, 6);
   DXH_STEP(DXH_F4, d, a, b, c, in[11] + 0xbd3af235u, 10);
   DXH_STEP(DXH_F4, c, d, a, b, in[2] + 0x2ad7d2bbu, 15);
   DXH_STEP(DXH_F4, b, c, d, a, in[9] + 0xeb86d391u, 21);

   buf[0] += a; buf[1] += b; buf[2] += c; buf[3] += d;
}

static void dxh_put32(unsigned char *p, unsigned int v)
{
   p[0] = (unsigned char)(v & 0xff);
   p[1] = (unsigned char)((v >> 8) & 0xff);
   p[2] = (unsigned char)((v >> 16) & 0xff);
   p[3] = (unsigned char)((v >> 24) & 0xff);
}

/* Writes the checksum of the container into bytes 4..19 of it. */
static void dxbc_sign(unsigned char *c, unsigned int size)
{
   const unsigned char *p = c + 20;
   unsigned int len = size - 20, full = len & ~63u, left = len - full;
   unsigned int buf[4], i;
   unsigned char block[64];

   buf[0] = 0x67452301u;
   buf[1] = 0xefcdab89u;
   buf[2] = 0x98badcfeu;
   buf[3] = 0x10325476u;
   for (i = 0; i < full; i += 64)
      dxh_transform(buf, p + i);

   memset(block, 0, 64);
   if (left < 56)
   {
      dxh_put32(block, len * 8);
      memcpy(block + 4, p + full, left);
      block[4 + left] = 0x80;
      dxh_put32(block + 60, (len * 2) | 1);
      dxh_transform(buf, block);
   }
   else
   {
      memcpy(block, p + full, left);
      block[left] = 0x80;
      dxh_transform(buf, block);
      memset(block, 0, 64);
      dxh_put32(block, len * 8);
      dxh_put32(block + 60, (len * 2) | 1);
      dxh_transform(buf, block);
   }
   for (i = 0; i < 4; i++)
      dxh_put32(c + 4 + 4 * i, buf[i]);
}

#endif
