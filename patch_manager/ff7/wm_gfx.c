/* Final Fantasy VII: the world map's land drawn far out.
 *
 * The game keeps four of the world's 63 blocks in memory and draws the 5
 * by 5 tiles about the place seen, bent down hard at their far side. Its
 * own drawing of them is run as ever, for what it finds out as it goes and
 * the time it takes; the core then draws the land in its place, far out,
 * from its file on the disc (PATCH_MANAGER_TERRAIN_PORT, patch_manager.h),
 * on a world as round but larger. Models stand as far down as the land
 * they are on, and the sky and its clouds go up to where the sea ends.
 *
 * The land above the sea alone: the map under water and the snowfield are
 * the game's own. So is all of it where there is no disc image to read.
 *
 * The packets are in the second MiB of the core's patch memory, a buffer
 * for each of the game's two frames. FPS Unlock's pictures between ticks
 * are drawn with the frame the GPU is done with, and so with its buffer. */
#include "ff_addr.h"

typedef unsigned int u32;
typedef int s32;

#define TERRAIN_PORT (*(volatile u32 *)0x1f802088)
#define TERRAIN_DRAW 1u
#define TERRAIN_BEND 2u
#define TERRAIN_HORIZON 3u
#define TERRAIN_STILL 0xffffffffu

/* patch_manager_terrain.h's words */
struct wm_gfx_request
{
   u32 op, sector, bytes, story;
   s32 x, height, z;
   u32 view, shift, table, textures, buffer, room, own, own_end;
   s32 far_out, bend, round;
   u32 swing_tile, swing_points;
   s32 swing[3];
   u32 drawn, left;
};

extern volatile struct wm_gfx_request wm_gfx_request;
extern u32 wm_gfx_packets[];

#define ROOM         0x7f000u
#define W_FRAME(i)   ((u32)FA_W_FRAME0 + (u32)(i) * 0x4074u)
#define W_INDEX      (*(volatile u32 *)FA_W_INDEX)
#define W_CURSOR     (*(volatile u32 *)FA_W_CURSOR)
#define W_MAP        (*(volatile u32 *)FA_W_MAP)
#define W_STORY      (*(volatile u32 *)FA_W_STORY)
#define W_FILE       ((volatile u32 *)FA_W_FILE)
#define W_HEIGHT     (*(volatile s32 *)FA_W_CAM10)
#define W_SEEN(k)    (((volatile s32 *)(FA_W_ENTITY0 - 0x30))[k])

#define W_SWUNG      (*(volatile u32 *)FA_W_SWUNG)

typedef void (*set_place_fn)(const s32 *place, s32 how);
typedef const short *(*bridge_fn)(s32 x, s32 z);
typedef s32 (*sine_fn)(s32 angle);
typedef short *(*rotation_fn)(const short *angles, short *matrix);

/* The hanging bridge the one walked is on, where it swings */
static const short *wm_gfx_bridge(const volatile s32 *place)
{
   const short *b = ((bridge_fn)FA_W_BRIDGE)(place[0] >> 13, place[2] >> 13);
   return b && b[3] ? b : 0;
}

/* A picture of FPS Unlock's, about place: whether the game's own drawing
 * can be left out. It sets the place, and swings a bridge */
u32 wm_gfx_skip(const s32 *place)
{
   if (W_MAP || !TERRAIN_PORT || wm_gfx_bridge(place))
      return 0;
   ((set_place_fn)FA_W_SETPLACE)(place, 0);
   return 1;
}

/* A bridge swings as the game's drawing of its tile has it: its points
 * turned about a place 20000 up, by a sine of how often it was drawn */
static void wm_gfx_swing(volatile struct wm_gfx_request *q)
{
   const short *b = wm_gfx_bridge(&W_SEEN(0));
   short angles[4], m[16];
   q->swing_tile = TERRAIN_STILL;
   if (!b)
      return;
   angles[0] = 0;
   angles[1] = b[2];
   angles[2] = (short)((b[3] * ((sine_fn)FA_W_RSIN)
            ((s32)((W_SWUNG - 1u) << 6 & 0xfffu))) >> 17);
   angles[3] = 0;
   ((rotation_fn)FA_W_ROTATION)(angles, m);
   q->swing[0]     = m[1];
   q->swing[1]     = m[4];
   q->swing[2]     = m[7];
   q->swing_points = (u32)(b + 4);
   q->swing_tile   = (u32)(W_SEEN(0) >> 13 & 0xffff)
      | (u32)(W_SEEN(2) >> 13) << 16;
}

static void wm_gfx_view(void)
{
   volatile struct wm_gfx_request *q = &wm_gfx_request;
   q->x       = W_SEEN(0);
   q->z       = W_SEEN(2);
   q->height  = W_HEIGHT;
   q->view    = FA_W_CAM0;
   q->shift   = FA_W_CAM5;
   q->far_out = 120000;
   q->bend    = 20000;
   q->round   = 1000;
}

/* own: where the game's packets of the land begin */
void wm_gfx_draw(u32 own)
{
   volatile struct wm_gfx_request *q = &wm_gfx_request;
   u32 i = W_INDEX & 1u;
   if (W_MAP)
      return;
   wm_gfx_view();
   wm_gfx_swing(q);
   q->sector   = W_FILE[0];
   q->bytes    = W_FILE[1];
   q->story    = W_STORY;
   q->table    = W_FRAME(i) + 0x70u;
   q->textures = FA_W_TEXTURES;
   q->buffer   = (u32)wm_gfx_packets + i * ROOM;
   q->room     = ROOM;
   q->own      = own;
   q->own_end  = W_CURSOR;
   q->op       = TERRAIN_DRAW;
   TERRAIN_PORT = (u32)q;
}

s32 wm_gfx_bent(s32 x, s32 z, u32 effect)
{
   volatile struct wm_gfx_request *q = &wm_gfx_request;
   wm_gfx_view();
   if (effect)
   {
      x = (short)x;
      z = (short)z;
   }
   q->x    = x;
   q->z    = z;
   q->op   = TERRAIN_BEND;
   q->drawn = 0;
   TERRAIN_PORT = (u32)q;
   return effect ? (s32)q->drawn >> 2 : (s32)q->drawn;
}

/* The game's sky ends, and its clouds stand, so many lines below where its
 * own sea ends, from any height */
#define SKY_BELOW 28

s32 wm_gfx_sky_end(s32 game)
{
   volatile struct wm_gfx_request *q = &wm_gfx_request;
   wm_gfx_view();
   q->op   = TERRAIN_HORIZON;
   TERRAIN_PORT = (u32)q;
   return q->op & 0x80000000u ? (s32)q->drawn + SKY_BELOW : game;
}
