#ifndef PATCH_MANAGER_TOCA_PACKET_H
#define PATCH_MANAGER_TOCA_PACKET_H

/* Physical addresses shared by the guest draw and the packet readers.
 * Redrawing a saved view borrows one packet and instrument list. */
#define TOCA_HUD_BASE     0x850000u
#define TOCA_HUD_BYTES    0x4000u
#define TOCA_PACKET_BASE  0x860000u
#define TOCA_PACKET_BYTES 0x60000u
#define TOCA_PACKET(i)    (TOCA_PACKET_BASE + (i) * TOCA_PACKET_BYTES)
#define TOCA_BACKUP_END   (TOCA_PACKET(3) + TOCA_HUD_BYTES)

#endif
