#ifndef PATCH_MANAGER_UNPACK_H
#define PATCH_MANAGER_UNPACK_H

/* The packed formats PATCH_MANAGER_UNPACK_PORT unpacks (patch_manager.h),
 * decoded on the host into a buffer of the caller's. Each gives back the
 * bytes it wrote to out, 0 where the stream is not whole or does not fit,
 * and in *used the bytes of src it took. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* LZSS with its length before it: a 32-bit little-endian count of the
 * bytes that follow, then flag bytes whose bits, low first, are a literal
 * byte (1) or a reference (0) of two bytes: the low 8 bits of a 12-bit
 * position in a 4 KiB window and, in the second byte, its high 4 bits
 * above a length less 3. The window's position 0xFEE is the first byte
 * written; a reference to before the first byte writes zeros for each
 * byte before it, and then copies what is left of its length. The stream
 * ends where its count does, after a flag byte, a literal or a
 * reference. */
size_t pm_unpack_lzss32(const uint8_t *src, size_t src_len,
      uint8_t *out, size_t out_max, size_t *used);

/* A gzip member (RFC 1952): its header, with or without its optional
 * fields, then raw DEFLATE to its end. Its trailer is not looked at. 0
 * where the build has no inflater */
size_t pm_unpack_gzip(const uint8_t *src, size_t src_len,
      uint8_t *out, size_t out_max, size_t *used);

#ifdef __cplusplus
}
#endif

#endif
