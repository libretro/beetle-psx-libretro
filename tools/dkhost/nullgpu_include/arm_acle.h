/* The CRC instructions libnx's headers name; nothing here runs them.
 * Test tool only. */
#ifndef NULLGPU_ARM_ACLE_H
#define NULLGPU_ARM_ACLE_H
#define __crc32b(c, v)  ((c) ^ (v))
#define __crc32h(c, v)  ((c) ^ (v))
#define __crc32w(c, v)  ((c) ^ (v))
#define __crc32d(c, v)  ((unsigned)((c) ^ (v)))
#define __crc32cb(c, v) ((c) ^ (v))
#define __crc32ch(c, v) ((c) ^ (v))
#define __crc32cw(c, v) ((c) ^ (v))
#define __crc32cd(c, v) ((unsigned)((c) ^ (v)))
#endif
