/* Original calls in the stage overlay and the resident renderer.
 * Shared by the core's guards and the guest programs. */
#define CMR2_US_FPS_SITE       0x80067b0c
#define CMR2_US_GET_SCENE      0x800696f4
#define CMR2_US_WIDE_SITE      0x80067b38
#define CMR2_US_DRAW_VIEW      0x8002c478
#define CMR2_US_DISTANCE_SITE  0x8002c5dc
#define CMR2_US_DRAW_TRACK     0x8002bc80

#define CMR2_JP_FPS_SITE       0x80067afc
#define CMR2_JP_GET_SCENE      0x800696e4
#define CMR2_JP_WIDE_SITE      0x80067b28
#define CMR2_JP_DRAW_VIEW      CMR2_US_DRAW_VIEW
#define CMR2_JP_DISTANCE_SITE  CMR2_US_DISTANCE_SITE
#define CMR2_JP_DRAW_TRACK     CMR2_US_DRAW_TRACK

#define CMR2_EU_FPS_SITE       0x80067b18
#define CMR2_EU_GET_SCENE      0x800696d0
#define CMR2_EU_WIDE_SITE      0x80067b44
#define CMR2_EU_DRAW_VIEW      0x8002c4b4
#define CMR2_EU_DISTANCE_SITE  0x8002c618
#define CMR2_EU_DRAW_TRACK     0x8002bcbc

/* The visibility walk, its count and its final camera-sector pass. */
#define CMR2_US_OLD_COUNT      0x80032bdc
#define CMR2_US_COUNT_SITE     0x80032c14
#define CMR2_US_CAMERA_SITE    0x80032d38
#define CMR2_US_ADD_CAMERA     0x80033548
#define CMR2_US_COUNT          0x80049e9c
#define CMR2_JP_OLD_COUNT      CMR2_US_OLD_COUNT
#define CMR2_JP_COUNT_SITE     CMR2_US_COUNT_SITE
#define CMR2_JP_CAMERA_SITE    CMR2_US_CAMERA_SITE
#define CMR2_JP_ADD_CAMERA     CMR2_US_ADD_CAMERA
#define CMR2_JP_COUNT          CMR2_US_COUNT
#define CMR2_EU_OLD_COUNT      0x80032be8
#define CMR2_EU_COUNT_SITE     0x80032c20
#define CMR2_EU_CAMERA_SITE    0x80032d44
#define CMR2_EU_ADD_CAMERA     0x80033554
#define CMR2_EU_COUNT          0x80049e8c

#define CMR2_US_LIST           0x80058380
#define CMR2_JP_LIST           CMR2_US_LIST
#define CMR2_EU_LIST           0x80058370
#define CMR2_CAMERA_ENTRY      0x88
#define CMR2_COUNT_ENTRY       0xb0
#define CMR2_COUNT_RETURN(v)   (CMR2_ADDR(v, COUNT_SITE) + 12)
#define CMR2_SECTOR_CAPACITY   32
#define CMR2_PROJECT_FAR       0x8080c004

#define CMR2_ADDRESS(v, name) CMR2_##v##_##name
#define CMR2_ADDR(v, name) CMR2_ADDRESS(v, name)
#define CMR2_GAME(name) CMR2_ADDR(CMR2_REGION, name)
