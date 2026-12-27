#ifndef LIBCRYPT_H
#define LIBCRYPT_H

#include <stdint.h>

#include <boolean.h>
#include <retro_common_api.h>

/* LibCrypt keeps a 16-bit key in the sub-channel of a disc: each bit has sectors of its own, and
 * where the bit is set the CRC of their Q is wrong. The drive passes over such a Q, so GetlocP
 * still answers with the sector before. Images seldom have the sub-channel; the keys of the
 * discs known to be protected are here instead. */

RETRO_BEGIN_DECLS

/* Two sectors for each bit in the third minute, and as many in the ninth. */
#define LIBCRYPT_MAX_SECTORS 64

typedef struct libcrypt_disc
{
   /* As it is in the table, like "SLES-01226". */
   const char *serial;
   /* Bit 15 is the first sector's. 0 when the disc is protected but its key is not known. */
   uint16_t    key;
   uint8_t     flags;
} libcrypt_disc_t;

/* Lends the 2048 bytes of user data of a sector, counted from the start of the data track, until it is
 * called again. NULL when they cannot be read. */
typedef const uint8_t *(*libcrypt_lend_t)(void *userdata, uint32_t sector);

/* Whether the disc is a protected one, by its volume descriptor and the program it boots. */
bool     libcrypt_identify(libcrypt_lend_t lend, void *userdata, libcrypt_disc_t *disc);

/* The sectors whose Q has a wrong CRC, in ascending order, as absolute positions (00:02:00 is
 * 150). Those from end on are left out. Returns how many there are. */
unsigned libcrypt_sectors(const libcrypt_disc_t *disc, uint32_t end, uint32_t *sectors);

RETRO_END_DECLS

#endif
