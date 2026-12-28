/* Original calls in the stage overlay and the resident renderer.
 * Shared by the core's guards and the guest programs. */
#define CMR2_US_FPS_SITE       0x80067b0c
#define CMR2_US_GET_SCENE      0x800696f4
#define CMR2_US_WIDE_SITE      0x80067b38
#define CMR2_US_DRAW_VIEW      0x8002c478

#define CMR2_JP_FPS_SITE       0x80067afc
#define CMR2_JP_GET_SCENE      0x800696e4
#define CMR2_JP_WIDE_SITE      0x80067b28
#define CMR2_JP_DRAW_VIEW      CMR2_US_DRAW_VIEW

#define CMR2_EU_FPS_SITE       0x80067b18
#define CMR2_EU_GET_SCENE      0x800696d0
#define CMR2_EU_WIDE_SITE      0x80067b44
#define CMR2_EU_DRAW_VIEW      0x8002c4b4

#define CMR2_ADDRESS(v, name) CMR2_##v##_##name
#define CMR2_ADDR(v, name) CMR2_ADDRESS(v, name)
#define CMR2_GAME(name) CMR2_ADDR(CMR2_REGION, name)
