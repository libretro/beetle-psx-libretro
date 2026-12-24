/* Final Fantasy VII (SCUS-94163): the world map (WORLD.BIN), its pictures
 * between ticks, built as free work and presented by the core.
 *
 * The world's loop builds a tick's picture (terrain, sky and models into
 * the ordering table and primitive buffer of one of two frames, the
 * windows chained in front of it), waits for the tick's end (VSync at
 * 0x800A1664) and presents it: the display flips to the area the tick
 * before drew into, and the tick's own table is drawn into the other.
 * State t is so seen from the flip after the wait of tick t+1, and the
 * presents between the flip after tick t's wait and tick t+1's are the
 * ones between state t-1 and state t: both are known at tick t's wait,
 * where this code is entered (wm_fps.S).
 *
 * At the wait the entities' places (eleven of 0xE0 bytes) and the camera
 * the tick's build left are kept, and the bones of each model it drew (the
 * model hook of wm_fps.S, before 0x800C08A8). In one free section that puts
 * the RAM, the scratchpad and the GTE back, for k = 1 .. P-1 (P the
 * presents in the tick's fields): the places, the camera and every model's
 * bones k/P of the way from the tick before's to this tick's, the scene
 * drawn again by the game's own routines into the tick before's frame, the
 * windows' chain put in front of it, the animated textures at the field
 * count k/P of the way, and the game's present without its flip into
 * a picture slot. The pictures are early (README 5.5): the ones between
 * are for the presents of the tick's own fields, before its flip, and the
 * tick's own picture, the table its build made, is drawn into a slot for
 * the flip itself, a tick sooner than the game shows it. */

#include "ff_addr.h"
#include "ff_between.h"

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

#define FREE         (*(volatile u32 *)0x1f802068)
#define WM_RESTORE() (FREE = 3)
#define GP0          (*(volatile u32 *)0x1f801810)
#define GPUREAD      (*(volatile u32 *)0x1f801810)
#define GP1          (*(volatile u32 *)0x1f801814)
#define GPUSTAT      (*(volatile u32 *)0x1f801814)
#define PICTURE_PORT (*(volatile u32 *)0x1f802064)
#define PIC_SAVE  1u
#define PIC_SHOW  2u
#define VCOUNT       (*(volatile s32 *)FA_VCOUNT)
#define VSYNC_LAST   (*(volatile s32 *)FA_VSYNC_LAST)
#define GPU_QUEUE_IN  (*(volatile u32 *)FA_GPU_Q_IN)
#define GPU_QUEUE_OUT (*(volatile u32 *)FA_GPU_Q_OUT)

extern u32 wm_call_fn;
/* wm.ld: the words wm_fps.S's hooks of the present look at while a picture
 * between is drawn: nonzero, and the drawing environment its PutDrawEnv
 * takes */
extern volatile u32 wm_redraw_flag;
extern volatile u32 wm_env_word;
u32 wm_game_call(u32 a0, u32 a1, u32 a2, u32 a3);
#define GAME(fn, a0, a1, a2, a3) \
   (wm_call_fn = (fn), wm_game_call((u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3)))
#define FF_WIN_GAME GAME
#include "ff_windows.h"
#define DrawSync(a)            GAME(FA_DRAWSYNC, a, 0, 0, 0)
#define PutDrawEnv(a)          GAME(FA_PUTDRAWENV, a, 0, 0, 0)
#define DrawOTag(a)            GAME(FA_DRAWOTAG, a, 0, 0, 0)
#define LoadImage(a, b)        GAME(FA_LOADIMAGE, a, b, 0, 0)
#define SetGeom(a)             GAME(FA_SETGEOM, a, 0, 0, 0)

/* the world's own, in the order its loop calls them */
#define W_FrameStart FA_W_FRAMESTART
#define W_Pos        FA_W_POS
#define W_PrevPos    FA_W_PREVPOS
#define W_Sky0       FA_W_SKY0
/* the land's drawing, by the game's own call of it: Graphics Enhancements
 * has its own in its place (wm_gfx.c) */
#define W_Terrain    ((*(const volatile u32 *)FA_W_LAND_CALL << 6 >> 4) \
      | 0x80000000u)
#define W_Terrain2   FA_W_TERRAIN2
#define W_Sky1       FA_W_SKY1
#define W_Sky2       FA_W_SKY2
#define W_Models     FA_W_MODELS
#define W_Present    FA_W_PRESENT

/* a frame: its drawing environment, its display environment, its ordering
 * table, and last its primitive buffer */
#define W_FRAME(i)   ((u32)FA_W_FRAME0 + (u32)(i) * 0x4074u)
#define W_OT(i)      ((volatile u32 *)(W_FRAME(i) + 0x70u))
#define W_PRIMS      0x4070u /* where its primitive buffer is, as large as */
#define W_PRIMS_SIZE 0x20800u
#define W_DISP       0x5cu   /* the frame's display environment */
#define W_INDEX      (*(volatile u32 *)FA_W_INDEX)
#define W_ENV        (*(volatile u32 *)FA_W_ENV)
#define W_OTBASE     (*(volatile u32 *)FA_W_OTBASE)
#define W_GEOM       (*(volatile u32 *)FA_W_GEOM)
#define W_NO_MODELS  (*(volatile s32 *)FA_W_NO_MODELS)
#define W_TERRAIN2   (*(volatile u32 *)FA_W_TERRAIN2_ON)
/* the screen shaking: each frame's place is drawn at random */
#define W_SHAKE      (*(volatile u32 *)FA_W_SHAKE)

/* the row the view's middle is on: the frame's start gives it to the GTE, and
 * the camera is moved, with it, after that. A tick is drawn with what the
 * GTE has, not with the word there is once it is done. At the same distance
 * on every release */
#define W_MIDDLE     (*(volatile s32 *)(FA_W_SHAKE - 0x40u))

/* the small things: a list of records, the next one's address, the place, at
 * +0x14 the step of it (halfwords) and at +0x1f what the step loses of its
 * height in a tick; at +0x1c where in its kind it is, entries of 12 bytes
 * whose first is for how many ticks (bit 7: a kind's first one), at +0x1d
 * how many are left; then its two frames' packets. The game draws the list,
 * then steps it */
#define W_FX         ((volatile u32 *)FA_W_FX)
#define W_FX_KIND(k) ((const volatile u8 *)FA_W_FX_KINDS + (u32)(k) * 12u)
#define W_FX_PACKET(at, i) ((volatile u8 *)(at) + 0x24u + (u32)(i) * 0x28u)
#define W_FX_MAX     256
/* the snake's shadow: 48 places of a tick each, round and round, the newest
 * at the word's; every fourth is drawn */
#define W_TRAIL      (*(volatile u32 *)FA_W_TRAIL)
#define W_TRAILS     48u
#define W_TRAIL_AT(k) ((volatile u16 *)(FA_W_TRAIL - W_TRAILS * 8u \
      + ((W_TRAIL - FA_W_TRAIL) / 8u + 2u * W_TRAILS + (u32)(k)) % W_TRAILS \
      * 8u))

/* the animated textures: the table's count, then eight bytes each: where
 * its frames are from the count's address, a frame's bytes, the frames,
 * the fields a frame stays */
#define W_WATER_N    (*(volatile u32 *)FA_W_WATER_N)
#define W_WATER(i)   ((const u32 *)((u32)FA_W_WATER + (u32)(i) * 8u))
#define W_WATERS     48

/* the entities: eleven of 0xe0 bytes */
#define W_ENTITIES   11
#define W_ENTITY(i)  ((s32 *)((u32)FA_W_ENTITY0 + (u32)(i) * 0xe0u))
#define W_ENT_WORDS  8
/* the entity the picture is drawn about, and the place it was drawn at: the
 * frame's start copies it from the entity, which the tick can still move
 * after (off a slope it was walked against); while the word is set it is
 * brought there by steps instead (the entity changed). At the same
 * distances on every release */
#define W_FOLLOWED   (*(volatile u32 *)(FA_W_LIST + 8u))
#define W_DRAWN(k)   (((volatile s32 *)(FA_W_ENTITY0 - 0x30u))[k])
#define W_DRAWN_EASED (*(volatile u32 *)(FA_W_SHAKE + 0xc8u))
/* the camera: its rotation (five words of halves), the translation of its
 * second matrix, its pitch, its heading, the height it follows */
#define W_CAM_WORDS  11
#define W_CUT_POS    0x1000
/* the world, 36 by 28 blocks: past its edge is the other one */
#define W_MAP_X      0x48000
#define W_MAP_Z      0x38000
#define W_CUT_ANGLE  0x200
#define W_CUT_BONE   2048

#define WM_MAGIC     0x4d574d35u /* "MWM5" */
#define WM_GAP       8           /* fields between two waits that are still
                                  * neighbouring ticks */
#define WM_MODELS    24
#define WM_POOL      2048        /* words of bones a tick's models have */

struct wm_model
{
   u32 model;
   u32 words;
   u32 at;
};

struct wm_set
{
   s32 ent[W_ENTITIES][W_ENT_WORDS];
   s32 cam[W_CAM_WORDS];
   s32 drawn[2];            /* the place it was drawn at, from the west and
                             * from the north */
   s32 middle;              /* the row the view's middle was on */
   u32 trail;               /* where the snake's newest place was */
   ff_windows window;
   s32 count;               /* the field count the tick's textures had */
   u32 models;
   u32 used;
   u32 complete;            /* every model's bones were kept */
   struct wm_model model[WM_MODELS];
   u32 pool[WM_POOL];
};

struct wm_state
{
   u32 magic;
   u32 cur;
   u32 have_prev;
   s32 last_vcount;
   s32 last_until;
   u32 builds;
   u32 pictures;
   u32 refused;
   u32 show_failed;
   u32 late;        /* pictures between left out: their present gone by */
   u32 less;        /* the tick's pictures a present later (see wm_build) */
   u32 present_base;
   u32 base_known;
   u32 flip;
   u32 redraw;
   u32 frac;
   u32 estate[6];
   u32 req[4];
   u32 test_frac;
   struct wm_set set[2];
};

extern struct wm_state wm_state;
typedef char wm_state_fits[sizeof(struct wm_state) <= 0xc000 ? 1 : -1];
#define wm wm_state

static volatile s32 *const wm_cam[W_CAM_WORDS] = {
   (volatile s32 *)(FA_W_CAM0 + 0x00), (volatile s32 *)(FA_W_CAM0 + 0x04),
   (volatile s32 *)(FA_W_CAM0 + 0x08), (volatile s32 *)(FA_W_CAM0 + 0x0c),
   (volatile s32 *)(FA_W_CAM0 + 0x10), (volatile s32 *)(FA_W_CAM5 + 0x00),
   (volatile s32 *)(FA_W_CAM5 + 0x04), (volatile s32 *)(FA_W_CAM5 + 0x08),
   (volatile s32 *)(FA_W_CAM5 + 0x0c), (volatile s32 *)FA_W_CAM9,
   (volatile s32 *)FA_W_CAM10
};

static s32 wm_abs(s32 v)
{
   return v < 0 ? -v : v;
}

static void wm_copy(u32 *to, const u32 *from, u32 words)
{
   while (words--)
      *to++ = *from++;
}

static void wm_zero(u32 *p, u32 words)
{
   while (words--)
      *p++ = 0;
}

static s32 wm_lerp(s32 a, s32 b, u32 f)
{
   return a + (s32)(((b - a) * (s32)f) >> 12);
}

/* The same of two angles of 4096 a turn, the short way round; a's own
 * form (within a turn or signed) kept */
static s32 wm_angle(s32 a, s32 b, u32 f)
{
   s32 d = ((b - a + 0x800) & 0xfff) - 0x800;
   s32 v;
   if (wm_abs(d) > W_CUT_ANGLE)
      return b;
   v = a + (s32)((d * (s32)f) >> 12);
   if ((u32)b < 0x1000u)
      v &= 0xfff;
   return v;
}

static s32 wm_half(s32 a, s32 b, u32 f)
{
   return wm_lerp((short)a, (short)b, f) & 0xffff;
}

/* The two halves of a word each between the two words' */
static u32 wm_halves(s32 a, s32 b, u32 f)
{
   return ((u32)wm_lerp(a >> 16, b >> 16, f) << 16)
      | (u32)wm_half(a, b, f);
}

/* ---- the picture slots (patch_manager.h, PATCH_MANAGER_PICTURE_PORT) - */
static u32 wm_req(u32 op, u32 slot, u32 x, u32 y, u32 w, u32 h, u32 present)
{
   volatile u32 *q = wm.req;
   q[0] = op | slot << 8;
   q[1] = x | y << 16;
   q[2] = w | h << 16;
   q[3] = present;
   PICTURE_PORT = (u32)q;
   return q[3];
}

static void wm_estate_keep(void)
{
   u32 s = GPUSTAT, i;
   wm.estate[0] = 0xe1000000u | (s & 0x7ffu) | ((s >> 4) & 0x800u);
   for (i = 2; i <= 5; i++)
   {
      GP1 = 0x10000000u | i;
      wm.estate[i - 1] = (0xe0000000u + (i << 24))
         | (GPUREAD & (i == 5 ? 0x3fffffu : 0xfffffu));
   }
   wm.estate[5] = 0xe6000000u | ((s >> 11) & 3u);
}

static void wm_estate_put(void)
{
   u32 i;
   for (i = 0; i < 6; i++)
      GP0 = wm.estate[i];
}

/* ---- the tick's state ----------------------------------------------- */
static struct wm_model *wm_find(struct wm_set *s, u32 model)
{
   u32 i;
   for (i = 0; i < s->models; i++)
      if (s->model[i].model == model)
         return &s->model[i];
   return 0;
}

static void wm_keep_in(struct wm_set *s)
{
   s32 row;
   u32 i;
   __asm__ volatile ("cfc2 %0, $25\n\tnop" : "=r" (row));
   s->middle   = row >> 16;
   s->drawn[0] = W_DRAWN(0);
   s->drawn[1] = W_DRAWN(2);
   for (i = 0; i < W_ENTITIES; i++)
   {
      const s32 *e = W_ENTITY(i);
      s32 *k = s->ent[i];
      k[0] = e[3];
      k[1] = e[4];
      k[2] = e[5];
      if ((u32)e == W_FOLLOWED && !W_DRAWN_EASED)
      {
         k[0] = W_DRAWN(0);
         k[1] = W_DRAWN(1);
         k[2] = W_DRAWN(2);
      }
      k[3] = e[0x3c / 4];
      k[4] = e[0x40 / 4];
      k[5] = e[0x48 / 4];
      k[6] = e[0x4c / 4];
      k[7] = e[0x50 / 4];
   }
   for (i = 0; i < W_CAM_WORDS; i++)
      s->cam[i] = *wm_cam[i];
   s->trail = W_TRAIL;
   ff_windows_keep(s->window);
}

/* The step from one tick's place to the next one's on a map that goes round
 * after size: over its edge where that is the short way */
static s32 wm_step(s32 a, s32 b, s32 size)
{
   s32 d = b - a;
   return d > size - W_CUT_POS ? d - size : d < W_CUT_POS - size ? d + size : d;
}

/* The place f of that step on */
static s32 wm_on(s32 a, s32 b, u32 f, s32 size)
{
   s32 d = wm_step(a, b, size), v = wm_lerp(a, a + d, f);
   if (d != b - a)
      v = v < 0 ? v + size : v >= size ? v - size : v;
   return v;
}

/* The entities and the camera between the tick before's and this
 * tick's; returns the heading */
static s32 wm_put_in(u32 frac)
{
   const struct wm_set *sa = &wm.set[wm.cur ^ 1], *sb = &wm.set[wm.cur];
   const s32 *a, *b;
   s32 dx, dz;
   u32 i;
   for (i = 0; i < W_ENTITIES; i++)
   {
      s32 *e = W_ENTITY(i);
      a = sa->ent[i];
      b = sb->ent[i];
      /* the frame of its movement (the top byte), stepped once it is drawn:
       * the tick drew it with what the one before left */
      e[0x50 / 4] = (s32)(((u32)e[0x50 / 4] & 0xffffffu)
            | ((u32)a[7] & 0xff000000u));
      if (wm_abs(wm_step(a[0], b[0], W_MAP_X)) > W_CUT_POS
            || wm_abs(b[1] - a[1]) > W_CUT_POS
            || wm_abs(wm_step(a[2], b[2], W_MAP_Z)) > W_CUT_POS)
         continue;
      e[3] = wm_on(a[0], b[0], frac, W_MAP_X);
      e[4] = wm_lerp(a[1], b[1], frac);
      e[5] = wm_on(a[2], b[2], frac, W_MAP_Z);
      e[0x3c / 4] = (b[3] & ~0xffff) | (wm_angle((short)a[3], (short)b[3],
               frac) & 0xffff);
      e[0x40 / 4] = (s32)((u32)wm_lerp(a[4] >> 16, b[4] >> 16, frac) << 16)
         | (wm_angle((short)a[4], (short)b[4], frac) & 0xffff);
      e[0x48 / 4] = (b[5] & ~0xffff) | wm_half(a[5], b[5], frac);
      e[0x4c / 4] = (b[6] & ~0xffff) | (wm_angle((short)a[6], (short)b[6],
               frac) & 0xffff);
   }
   a = sa->cam;
   b = sb->cam;
   for (i = 0; i < 5; i++)
      *wm_cam[i] = (s32)wm_halves(a[i], b[i], frac);
   for (i = 5; i < 8; i++)
      *wm_cam[i] = wm_lerp(a[i], b[i], frac);
   *wm_cam[8]  = (b[8] & ~0xffff) | wm_half(a[8], b[8], frac);
   *wm_cam[9]  = wm_angle(a[9], b[9], frac);
   *wm_cam[10] = wm_lerp(a[10], b[10], frac);
   W_MIDDLE    = wm_lerp(sa->middle, sb->middle, frac);
   /* the place it is drawn at: the game's drawing takes the entity's, or
    * where it goes by steps brings it a quarter of the way there, or (the
    * snowfield) leaves it */
   dx = wm_step(sa->drawn[0], sb->drawn[0], W_MAP_X);
   dz = wm_step(sa->drawn[1], sb->drawn[1], W_MAP_Z);
   if (wm_abs(dx) <= W_CUT_POS && wm_abs(dz) <= W_CUT_POS)
   {
      dx = wm_on(sa->drawn[0], sb->drawn[0], frac, W_MAP_X);
      dz = wm_on(sa->drawn[1], sb->drawn[1], frac, W_MAP_Z);
   }
   else
   {
      dx = sb->drawn[0];
      dz = sb->drawn[1];
   }
   if (W_DRAWN_EASED)
   {
      const s32 *e = (const s32 *)W_FOLLOWED;
      dx += wm_step(e[3], dx, W_MAP_X) / 3;
      dz += wm_step(e[5], dz, W_MAP_Z) / 3;
   }
   W_DRAWN(0) = dx;
   W_DRAWN(2) = dz;
   return *wm_cam[9];
}

/* A texture's frame at a field count */
static u32 wm_phase(const u32 *e, u32 count)
{
   u32 stay = e[1] >> 24, frames = (e[1] >> 16) & 0xff;
   if (!stay || !frames)
      return 0;
   return (count / stay) % frames;
}

/* The animated textures at a field count: every frame, VRAM being put
 * back after the picture */
static void wm_water(u32 count)
{
   u32 n = W_WATER_N, i;
   if (n > W_WATERS)
      n = W_WATERS;
   for (i = 0; i < n; i++)
   {
      const u32 *e = W_WATER(i);
      u32 ph = wm_phase(e, count);
      u32 p = (e[0] & ~3u) + (((e[1] & 0xffff) >> 2) * ph << 2) + (u32)FA_W_WATER_N;
      LoadImage(p + 4, p + 0xc);
   }
}

/* ---- the model hook (wm_fps.S, before the game's 0x800C08A8) -------- */
/* By the game's build: the model's bones kept. By a picture's drawing: the
 * bones between the two ticks' (the game's routine then draws from them;
 * the picture's close puts the RAM back) */
void wm_model_hook(u32 model)
{
   u32 words = (u32)(*(volatile u8 *)(model + 2)) * 8;
   u32 *bones = *(u32 **)(model + 0x20);
   struct wm_set *s;
   struct wm_model *cur, *prev;
   u32 i, j;

   if (wm.magic != WM_MAGIC || !words || (u32)bones < 0x80010000u
         || (u32)bones >= 0x80200000u)
      return;
   if (!wm.redraw)
   {
      s = &wm.set[wm.cur & 1];
      if (s->models >= WM_MODELS || s->used + words > WM_POOL
            || wm_find(s, model))
      {
         s->complete = 0;
         return;
      }
      s->model[s->models].model = model;
      s->model[s->models].words = words;
      s->model[s->models].at = s->used;
      s->models++;
      wm_copy(&s->pool[s->used], bones, words);
      s->used += words;
      return;
   }
   prev = wm_find(&wm.set[wm.cur ^ 1], model);
   cur  = wm_find(&wm.set[wm.cur], model);
   if (!cur || cur->words != words)
      return;
   wm_copy(bones, &wm.set[wm.cur].pool[cur->at], words);
   if (!prev || prev->words != words)
      return;
   {
      const s32 *a = (const s32 *)&wm.set[wm.cur ^ 1].pool[prev->at];
      const s32 *b = (const s32 *)&wm.set[wm.cur].pool[cur->at];
      for (i = 0; i < words; i += 8)
         if (wm_abs(b[i + 5] - a[i + 5]) > W_CUT_BONE
               || wm_abs(b[i + 6] - a[i + 6]) > W_CUT_BONE
               || wm_abs(b[i + 7] - a[i + 7]) > W_CUT_BONE)
            return;
      for (i = 0; i < words; i += 8)
      {
         for (j = 0; j < 5; j++)
            bones[i + j] = wm_halves(a[i + j], b[i + j], wm.frac);
         for (j = 5; j < 8; j++)
            bones[i + j] = (u32)wm_lerp(a[i + j], b[i + j], wm.frac);
      }
   }
}

/* ---- a picture between ---------------------------------------------- */
/* The slot's rectangle: the display area the drawing area lies in (the
 * core shows a slot's first pixel at the display's first): of the two
 * frames' display environments, the one whose lines hold the drawing
 * area's first. On an NTSC-U disc that is the drawing area itself; a PAL
 * disc shows 240 lines from 8 above it */
static void wm_rect(u32 env, u32 *r)
{
   const volatile short *e = (const volatile short *)env;
   u32 n;
   r[0] = (u32)e[0] & 0xffffu;
   r[1] = (u32)e[1] & 0xffffu;
   r[2] = (u32)e[2] & 0xffffu;
   r[3] = (u32)e[3] & 0xffffu;
   for (n = 0; n < 2; n++)
   {
      const volatile short *d = (const volatile short *)(W_FRAME(n) + W_DISP);
      u32 dy = (u32)d[1] & 0xffffu, dh = (u32)d[3] & 0xffffu;
      if (dy <= r[1] && r[1] < dy + dh)
      {
         r[0] = (u32)d[0] & 0xffffu;
         r[1] = dy;
         r[2] = (u32)d[2] & 0xffffu;
         r[3] = dh;
         break;
      }
   }
}

/* The game's present of the frame into the slot, for the present at: its
 * loop over the animated textures left out (they are put at the field
 * count the picture is for), its wait returns at once, its draw goes to
 * this tick's area and its display is left alone (wm_fps.S's hooks) */
static u32 wm_picture(u32 at, u32 count, u32 fields, u32 env, u32 table)
{
   u32 r[4], n, slot = at & 7u;
   wm_rect(env, r);
   if (!wm_req(PIC_SAVE, slot, r[0], r[1], r[2], r[3], 0))
   {
      wm.redraw = 0;
      wm_redraw_flag = 0;
      wm.refused++;
      return 0;
   }
   wm_water(count);
   if (table)
   {
      /* a table the game's present has linked already: drawn as it is */
      PutDrawEnv(env);
      DrawOTag(table);
   }
   else
   {
      n = W_WATER_N;
      W_WATER_N = 0;
      wm_env_word = env;
      GAME(W_Present, fields, 0, 0, 0);
      W_WATER_N = n;
   }
   DrawSync(0);
   wm.redraw = 0;
   wm_redraw_flag = 0;
   if (!wm_req(PIC_SHOW, slot, r[0], r[1], r[2], r[3], at))
      wm.show_failed++;
   wm.pictures++;
   return 1;
}

/* The small things as they are frac of the way to where the tick drew them,
 * from where the one before did: they have been stepped since, and the ones
 * that ended in it are out of the list */
static void wm_fx_put(u32 idx, u32 other, u32 frac)
{
   const s32 left = 4096 - (s32)frac;
   const u32 list = W_FX[0];   /* the ones before it have ended */
   u32 at, n, ended = W_FX[1] && W_FX[2];
   if (ended)
   {
      *(volatile u32 *)W_FX[2] = W_FX[0];
      W_FX[0] = W_FX[1];
   }
   for (at = W_FX[0], n = 0; at && n < W_FX_MAX; at = *(volatile u32 *)at, n++)
   {
      volatile s32 *place = (volatile s32 *)at + 1;
      volatile s16 *step  = (volatile s16 *)(at + 0x14u);
      volatile u8  *b     = (volatile u8 *)at;
      const volatile u8 *kind = W_FX_KIND(b[0x1c]);
      s32 loss = b[0x1f], up = step[1] + loss;
      if (at == list)
         ended = 0;
      if (ended || b[0x1d] == kind[0])
         b[0x1c]--;                 /* it has gone on by one */
      else if (b[0x1d] == (kind[0] & 0x7fu) && (kind[1] & 0x1cu) != 0x18u)
      {
         place[0] += 0x100000;      /* begun since: out of the view */
         continue;
      }
      if (step[1] == 0xc8 && loss == 0x1e)
         up = loss = 0;             /* thrown up since */
      place[0] -= step[0] + ((step[0] * left) >> 12);
      place[1] -= up + (((up + loss) * left) >> 12);
      place[2] -= step[2] + ((step[2] * left) >> 12);
      /* its colour: the packets of both ticks have theirs */
      b    = W_FX_PACKET(at, other);
      kind = W_FX_PACKET(at, idx);
      b[4] = (u8)wm_lerp(b[4], kind[4], frac);
      b[5] = (u8)wm_lerp(b[5], kind[5], frac);
      b[6] = (u8)wm_lerp(b[6], kind[6], frac);
   }
   GAME(FA_W_FX_DRAW, 0, 0, 0, 0);
}

/* The snake's shadow: each place drawn on the way from the one before it,
 * where there is a new one this tick */
static void wm_trail_put(u32 moved, u32 frac)
{
   u32 k;
   if (!GAME(FA_W_TRAIL_ON, 0, 0, 0, 0))
      return;
   for (k = 3; moved && k + 1 < W_TRAILS; k += 4)
   {
      volatile u16 *to = W_TRAIL_AT(k), *from = W_TRAIL_AT(k + 1);
      if (wm_abs(to[0] - from[0]) > W_CUT_POS
            || wm_abs(to[1] - from[1]) > W_CUT_POS)
         continue;
      to[0] = (u16)wm_lerp(from[0], to[0], frac);
      to[1] = (u16)wm_lerp(from[1], to[1], frac);
      to[2] = (u16)wm_angle((s16)from[2], (s16)to[2], frac);
   }
   GAME(FA_W_TRAIL_DRAW, 0, 0, 0, 0);
}

/* What covers the screen, in the first entry of the table, which is the
 * tick's own list: a fade, a rectangle whose colour is its level, and the
 * mist over the snowfield, sheets whose texture goes on by some texels a tick
 * and comes round after 256. to: where what they have in a table is written
 * to, in their order; or 0, and they are put on the way from from's */
#define W_SHEETS     4
#define W_SHEET_SIZE 0x00f00140u
#define W_SHEET_CUT  96
static u32 wm_sheets(u32 idx, u32 *to, const u32 *from, u32 count, u32 frac)
{
   u32 at = W_OT(idx)[0] & 0xffffffu, n = 0, left;
   for (left = 256; left && at != 0xffffffu && n < W_SHEETS; left--)
   {
      volatile u32 *p = (volatile u32 *)(0x80000000u | at);
      const u32 words = p[0] >> 24, code = p[1] >> 26;
      at = p[0] & 0xffffffu;
      if (words == 3u && code == 0x60u >> 2 && p[3] == W_SHEET_SIZE)
      {
         const u32 was = n < count && from[n] >> 24 == p[1] >> 24
            ? from[n] : 0;
         u32 j, v = p[1];
         if (to)
            to[n] = v;
         else
            for (j = 0; j < 24; j += 8)
            {
               const s32 a = (was >> j) & 0xff, b = (v >> j) & 0xff;
               if (wm_abs(b - a) <= W_SHEET_CUT)
                  p[1] = (p[1] & ~(0xffu << j)) | (u32)wm_lerp(a, b, frac) << j;
            }
      }
      else if (words == 4u && code == 0x64u >> 2 && p[4] == W_SHEET_SIZE)
      {
         const u32 v = p[3];
         if (to)
            to[n] = v;
         else if (n < count && !((v ^ from[n]) >> 16))
         {
            const s32 x = (signed char)(v - from[n]);
            const s32 y = (signed char)((v >> 8) - (from[n] >> 8));
            if (wm_abs(x) <= W_SHEET_CUT && wm_abs(y) <= W_SHEET_CUT)
               p[3] = (v & 0xffff0000u)
                  | (((from[n] >> 8) + (u32)wm_lerp(0, y, frac)) & 0xffu) << 8
                  | ((from[n] + (u32)wm_lerp(0, x, frac)) & 0xffu);
         }
      }
      else
         continue;
      n++;
   }
   return n;
}

/* What the tick put in front of the scene (the map, the windows, what covers
 * the screen): the chain of its table's first entry, put before the other
 * frame's, but for what of the scene is there, which is in the frame's
 * primitive buffer and has been drawn again. empty: the end of a chain */
static void wm_front_put(u32 idx, u32 other, u32 empty)
{
   const u32 buffer = *(const volatile u32 *)(W_FRAME(idx) + W_PRIMS)
      & 0xffffffu;
   volatile u32 *last = W_OT(other);
   const u32 rest = *last & 0xffffffu;
   u32 at = W_OT(idx)[0] & 0xffffffu, left;
   empty &= 0xffffffu;
   for (left = 512; left && at != empty && at != 0xffffffu; left--)
   {
      volatile u32 *p = (volatile u32 *)(0x80000000u | at);
      const u32 next = *p & 0xffffffu;
      if (at - buffer >= W_PRIMS_SIZE)
      {
         *last = (*last & 0xff000000u) | at;
         last  = p;
      }
      at = next;
   }
   *last = (*last & 0xff000000u) | rest;
}

/* fields: the present's argument */
static u32 wm_between(u32 at, u32 f, u32 fields, u32 env)
{
   u32 idx = W_INDEX & 1u, other = idx ^ 1u, empty;
   const struct wm_set *sa = &wm.set[wm.cur ^ 1], *sb = &wm.set[wm.cur];
   s32 heading;
   u32 pos[4], pos2[4], last[4];
   u32 sheet[W_SHEETS], sheets;

   GPU_QUEUE_OUT = GPU_QUEUE_IN;
   /* (the tick before's, before its table is begun anew) */
   sheets = wm_sheets(other, sheet, 0, 0, 0);
   heading = wm_put_in(f);
   wm.redraw = 1;
   wm_redraw_flag = 1;
   wm.frac = f;
   GAME(W_FrameStart, 0, 0, 0, 0);
   /* what the library's ClearOTagR left in the table's first entry: the
    * link to its own end of the table */
   empty = W_OT(other)[0];
   GAME(W_Pos, pos, 0, 0, 0);
   GAME(W_Sky0, pos, 0, 0, 0);
   GAME(W_Pos, pos, 0, 0, 0);
   GAME(W_PrevPos, last, 0, 0, 0);
   GAME(W_Pos, pos2, 0, 0, 0);
   GAME(W_Terrain, last, pos, pos2, heading);
   if (!W_TERRAIN2)
      GAME(W_Terrain2, 0, 0, 0, 0);
   GAME(W_Sky1, heading, 0, 0, 0);
   GAME(W_Sky2, heading, 0, 0, 0);
   SetGeom(W_GEOM);
   if (W_NO_MODELS >= 0)
      GAME(W_Models, 0, 0, 0, 0);
   wm_fx_put(idx, other, f);
   wm_trail_put(sa->trail != sb->trail, f);
   /* (the world draws the first window, for the other frame's room) */
   ff_windows_put(sa->window, sb->window, 1, W_OT(idx), other, f);
   wm_sheets(idx, 0, sheet, sheets, f);
   wm_front_put(idx, other, empty);
   return wm_picture(at, (u32)wm_lerp(sa->count, sb->count, f), fields,
         env, 0);
}

/* The tick's own picture, a tick sooner than the game shows it: the table
 * the tick's build made and the game's present linked (the hook is at the
 * present's wait, past that), drawn into a slot for the tick's flip (at
 * carries its hold): from its entry 2500, as the present draws it */
static u32 wm_own(u32 at, u32 count, u32 env)
{
   u32 base = W_OTBASE;
   if (base < 0x80010000u || base >= 0x80200000u || (base & 3u))
      return 0;
   GPU_QUEUE_OUT = GPU_QUEUE_IN;
   wm.redraw = 1;
   wm_redraw_flag = 1;
   return wm_picture(at, count, 0, env, base + 2500u * 4u);
}

/* The Real type. The world's logic steps by the fields of a tick, a word
 * the game sets to 2 when the world is entered and reads everywhere (1 is
 * a tick a field long, which its code has the paths for). While the core
 * has that type's word in (the 1 the entering would store,
 * patch_manager.c) the ticks from the next one on are a field, and two
 * fields again with it out.
 *
 * The world's scripts are not scaled by the word: an entity a script is
 * moving for a count of ticks (the byte at +86 of its record, a step each
 * tick) would be done in half the time. While any entity has such a count,
 * or the world is not in its walked-about state, the ticks are the game's
 * own two fields. From wm_fps.S at the wait, before its free section. */
#define W_DT        (*(volatile u32 *)FA_W_DT)
#define W_DT_SITE   (*(const volatile u32 *)FA_W_DT_SITE)
#define W_STATE     (*(const volatile s32 *)FA_W_STATE)
#define W_STATE_OUT 6
#define W_LIST      (*(const volatile u32 *)FA_W_LIST)
#define W_LIST_MAX  32
#define W_E_COUNT   86
static u32 wm_real_fits(void)
{
   u32 e = W_LIST, i;
   if (W_STATE != 1)
      return 0;
   for (i = 0; e && i < W_LIST_MAX; i++)
   {
      if (e < 0x80010000u || e >= 0x80200000u || (e & 3u))
         return 0;
      if (((const volatile u8 *)e)[W_E_COUNT])
         return 0;
      e = *(const volatile u32 *)e;
   }
   return e == 0;
}

void wm_real(void)
{
   u32 now = W_DT, want = 2;
   if (now - 1u > 1u)
      return;
   if (W_DT_SITE == 0x34020001u && wm_real_fits())
      want = 1;
   if (now != want)
      W_DT = want;
}

/* From wm_fps.S at the wait's VSync (0x800A1664), after the present's
 * DrawSync(0), in a free section opened with 2, on patch memory's stack:
 * $a0 (the wait's argument) and $s5 (the table's entry) as the game had
 * them */
void wm_build(void)
{
   const volatile u32 *r = (const volatile u32 *)0x8084e000u;  /* wm_regs */
   u32 mode = r[4], fields = r[20], np, nf, rr = PICTURE_PORT;
   u32 p = rr & 0xffffffu, base, k, pres = 0, env = W_ENV, ok,
       uneven = 0;
   struct wm_set *s;
   s32 v = VCOUNT, until, f;
   np = (rr >> 24) & 15u;
   nf = rr >> 28;
   if (wm.magic != WM_MAGIC)
   {
      wm_zero((u32 *)&wm, sizeof(wm) / 4);
      wm.magic = WM_MAGIC;
#ifdef WM_TEST_FRAC
      wm.test_frac = WM_TEST_FRAC;
#endif
   }
   s = &wm.set[wm.cur & 1];
   /* the tick's places and camera; the models' bones were kept as the
    * build drew them */
   wm_keep_in(s);
   ok = s->complete;
   until = VSYNC_LAST + (s32)(mode ? mode : 1);
   if (until - v < 1)
      until = v + 1;
   /* the field the tick's own picture is shown at */
   s->count = until;
   if (v - wm.last_vcount > WM_GAP || v - wm.last_vcount <= 0 || W_SHAKE)
      wm.have_prev = 0;
   /* the last tick before the way out: its loop is left, and the game never
    * shows it */
   if (W_STATE >= W_STATE_OUT)
      ok = wm.have_prev = 0;
   wm.last_vcount = v;
   f = until - wm.last_until;
   wm.last_until = until;
   if (nf && np)
   {
      base = (p - FF_PRESENT_IN(v, np, nf)) & 0xffffffu;
      if (!wm.have_prev
            || !FF_BASE_STANDS(wm.base_known, wm.present_base, base, np, nf))
         wm.present_base = base;
      wm.base_known = FF_RATE(np, nf);
      wm.flip = (wm.present_base + FF_PRESENT_AT(until, np, nf)) & 0xffffffu;
      /* the presents of the tick's own fields, the last its flip */
      if (f > 0)
         pres = FF_PRESENTS_AFTER(until - f, f, np, nf);
      uneven = f == 1 && FF_UNEVEN(np, nf);
   }
   /* Early: the tick's own picture at its flip, where the game shows the
    * tick before's, and the ones between in the presents before it (the
    * ones gone by before the tick's work was done are left out). The
    * tick's own is held to the next tick's first, should those come late */
   if (!wm.have_prev)
      wm.less = 0;
   if (wm.have_prev && ok && wm.set[wm.cur ^ 1].complete && wm.flip
         && pres >= 1 && pres <= 4)
   {
      /* where the tick's work is done too late for the first of them (a
       * rate with two presents to the field), all of the tick's pictures
       * are a present later from then on, evenly, and no picture is
       * dropped every tick */
      u32 shift = pres;
      /* (a tick of one present among ticks of two goes with them) */
      if (uneven && pres == 1 && wm.less)
         shift = 0;
      if (pres >= 2 && (wm.less
               || (((wm.flip + 1 - pres) - p) & 0xffffffu) >= 0x800000u))
      {
         wm.less = 1;
         shift   = pres - 1;
      }
      wm_estate_keep();
      for (k = 1; k < pres; k++)
      {
         u32 at = (wm.flip + k - shift) & 0xffffffu;
         if (((at - p) & 0xffffffu) >= 0x800000u)
         {
            wm.late++;
            continue;
         }
         WM_RESTORE();
         if (!wm_between(at, wm.test_frac ? wm.test_frac : uneven
                  ? FF_UNEVEN_PART(k, pres) : (k << 12) / pres,
                  fields, env))
            break;
      }
      if (k == pres)
      {
         u32 at = ((wm.flip + pres - shift) & 0xffffffu)
            | (pres - 1u) << 24;
         WM_RESTORE();
         if (uneven && pres == 1)
            wm_between(at, FF_UNEVEN_PART(1u, 1u), fields, env);
         else if (!wm_own(at, (u32)until, env))
            wm_between(at, 4096, fields, env);
      }
      WM_RESTORE();
      wm_estate_put();
   }
   wm.have_prev = ok;
   wm.builds++;
   wm.cur = (wm.cur & 1) ^ 1;
   s = &wm.set[wm.cur & 1];
   s->models = 0;
   s->used = 0;
   s->complete = 1;
}
