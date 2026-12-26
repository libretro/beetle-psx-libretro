/* Final Fantasy VII (SCUS-94163): the field's pictures between ticks, built
 * at the end of each tick's logic as free work, for the core to present
 * (coretime/FINDINGS.md, DESIGN RECIPE; ff7/FINDINGS.md, "Field builder").
 *
 * The field draws a tick's picture after the flip that ends the tick's
 * wait: state t's picture is drawn after flip t and shown from flip t+1,
 * so the presents between flip t and flip t+1 are the ones between state
 * t-1 and state t, and both are known at the end of tick t's logic, before
 * flip t. The tick's own picture is made here as well and shown at flip
 * t, a tick sooner than the game's, with the ones between before it
 * (README 5.5, "early"): the same pictures, two fields sooner.
 *
 * At the end of the logic (ff_fps.S, ff_logic: after the logic's last
 * routine, 0x800a8304, returns) the game's memory is the tick's state with
 * nothing of its drawing done. In one free section that puts the RAM, the
 * scratchpad and the GTE back (opened with 2, put back with 3), ff_build:
 *  - runs the game's own drawing of the tick as its loop would (BgDraw ..
 *    WindowsDraw), keeping what the drawing evaluates for the tick: each
 *    model's bones (ModelDraw's argument), the rain's drops after their
 *    step, the six drawing offsets the scroll sets; with the actors' places
 *    and the background scroll read before it, that is state t;
 *  - for k = 1 .. N-1 (N the presents in a tick of two fields), from the
 *    logic's end again (op 3), puts the actors, the scroll, the bones and
 *    the drops k/N of the way from state t-1's to state t's, runs the same
 *    drawing and the game's present (without its flip) into picture slot
 *    k, shown k presents after the game's flip.
 * The game's routines run on the game's own stack (ff_game_call): they read
 * words below it they did not write, which must be the game's own each
 * time. The game's memory and the GPU's drawing settings are as they were
 * when this returns; VRAM is not written (the drawing's texture uploads,
 * which the game's own drawing makes after this, are skipped for the
 * pictures between and made inside the tick's own picture, whose end puts
 * VRAM back).
 *
 * Test builds: FF_PIC_EMULATE answers the picture port in patch memory on
 * a core without it (FB_PICS: the pictures; fb.vram_changed: builds that
 * left VRAM changed); FB_PROBE keeps a digest of the RAM at every logic end
 * (tools/build/probe.py); FB_CHECK has the core's (e) compare VRAM before
 * and after every picture (fb.check); FB_EMPTY=4 is the section alone with one read of
 * root counter 1 (a core issue, ff7/FINDINGS.md). */
#include <stddef.h>
#include "ff_addr.h"
#include "ff_between.h"

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;

/* the code's state (ff_fps.S): ff[0] is n, the presents in two fields */
extern u32 ff[];
extern struct ff_build fb;

#define FREE         (*(volatile u32 *)0x1f802068)
/* the RAM, scratchpad and GTE back as the section found them, the section
 * still open: no interrupt between the pictures */
#define FB_RESTORE() (FREE = 3)
#define GP0          (*(volatile u32 *)0x1f801810)
#define GPUREAD      (*(volatile u32 *)0x1f801810)
#define GP1          (*(volatile u32 *)0x1f801814)
#define GPUSTAT      (*(volatile u32 *)0x1f801814)
#define VCOUNT       (*(volatile s32 *)FA_VCOUNT)
/* the library's GPU queue: free work hides it (the section puts it back) */
#define GPU_QUEUE_IN  (*(volatile u32 *)FA_GPU_Q_IN)
#define GPU_QUEUE_OUT (*(volatile u32 *)FA_GPU_Q_OUT)

/* The game's routines run on the game's own stack, as its loop calls
 * them (ff_fps.S, ff_game_call): what they leave below it and read again
 * is then the game's own every time, not this code's */
u32 ff_game_call(u32 a0, u32 a1, u32 a2, u32 a3);
u32 rl_tick_mine(void);
u32 rl_next_mine(void);
u32 rl_half(void);
void rl_pose(u32 end);
void rl_drawn(void);
#define GAME(fn, a0, a1, a2, a3) \
   (fb.call_fn = (fn), ff_game_call((u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3)))
static u32 fb_game(u32 fn, u32 a0, u32 a1, u32 a2, u32 a3);
#define FF_WIN_GAME(fn, a0, a1, a2, a3) \
   fb_game(fn, (u32)(a0), a1, a2, a3)
#include "ff_windows.h"
#include "ff_view.h"
#define DrawSync(a)          GAME(FA_DRAWSYNC, a, 0, 0, 0)
#define PutDrawEnv(a)        GAME(FA_PUTDRAWENV, a, 0, 0, 0)
#define DrawOTag(a)          GAME(FA_DRAWOTAG, a, 0, 0, 0)
#define ClearImage(a, r, g, b) GAME(FA_CLEARIMAGE, a, r, g, b)
#define LoadImage(a, b)        GAME(FA_LOADIMAGE, a, b, 0, 0)
#define BgDraw(f)            GAME(FA_F_BGDRAW, f, 0, 0, 0)
#define ModelsDraw(f)        GAME(FA_F_MODELSDRAW, f, 0, 0, 0)
#define FieldDraw1()         GAME(FA_F_DRAW1, 0, 0, 0, 0)
#define FieldDraw2(a, b, c, d) GAME(FA_F_DRAW2, a, b, c, d)
#ifndef FA_NO_DRAW3
#define FieldDraw3(a, b, c)  GAME(FA_F_DRAW3, a, b, c, 0)
#endif
#define WindowsDraw()        GAME(FA_WINDOWSDRAW, 0, 0, 0, 0)

#define BUF_INDEX    (*(volatile u16 *)FA_BUF_INDEX)
#define FRAME(i)     (FA_FRAME + (u32)(i) * (u32)FA_FRAME_SIZE)
/* an offset in the frame struct past its ordering table (ff_addr.h) */
#define FO(o)        ((u32)(o) - (u32)FA_FRAME_HI)
#define DRAWENV(i)   (FA_DRAWENV + (u32)(i) * 0x5cu)
#define DISPENV(i)   (FA_DISPENV + (u32)(i) * 0x14u)
#define MOVIE        (*(volatile u16 *)FA_MOVIE)
#define MOVIE_BG     (*(volatile s32 *)FA_MOVIE_BG)
#define NO_SCENE     (*(volatile unsigned char *)FA_NO_SCENE)
#define MENU_ON      (*(volatile u16 *)FA_MENU_ON)
#define MENU_OT(i)   (FA_MENU_OT + (u32)(i) * 4u)
#define CAMERA       (*(volatile u32 *)FA_CAMERA)
#define FIELD3_ARG   (*(volatile u32 *)FA_FIELD3_ARG)
#define ACTORS       (*(volatile short *)FA_ACTORS)
#define ACTOR(i)     ((volatile s32 *)(FA_ACTOR + (u32)(i) * 0x84u))
/* where the view is on each layer: its tiles are put round by it */
#define FF_LAYERS    3
#define SCROLL(l)    (*(volatile u32 *)(FA_SCROLL + (u32)(l) * 4u))
#define FF_ENVS      6
#define FF_ENV(f, j) ((volatile u32 *)((f) + FO(0x4198u) + (u32)(j) * 0x40u))
#define FF_AREA_DY   232   /* the second frame struct's offsets, lines down */
#define FF_DROPS     64
#define FF_DROP(i)   ((volatile short *)(FA_DROPS + (u32)(i) * 0x18u))

/* A step longer than these in a tick is a cut, unless it goes on as the one
 * before it did, to within FF_ON_... of it */
#define FF_CUT_POS    (64 << 12)   /* an actor's place */
#define FF_ON_POS     (16 << 12)
#define FF_CUT_BONE   256          /* a bone's, seen from the view */
#define FF_ON_BONE    96
#define FF_CUT_POSE   48           /* and where one is turned right round */
#define FF_CUT_SCROLL 32           /* the background's scroll */
#define FF_ON_SCROLL  16
#define FF_CUT_DROP   512          /* a raindrop's end */
#define FB_ACTORS     32
#define FB_MODELS     16
#define FB_POOL       (0x2a00 / 4) /* words of bone matrices a set */
#define FB_MAGIC      0x46464234u  /* "FFB4" */
#define FB_GAP        8            /* fields between two logic ends that
                                    * are still neighbouring ticks */

#define FB_HALF 512   /* the words of 64 bones */

struct fb_model
{
   u32 model;     /* the model, 0 for a free slot */
   u32 words;     /* its matrices' words */
   u32 at;        /* where in the set's pool */
   s32 step[3];   /* its first bone's, from the tick before */
};

/* A tick's state, as its drawing uses it */
/* The screen's fade, halfwords from its kind on. Its drawing steps it. Most
 * kinds step the level by the speed; two go from one colour to another in
 * so many ticks, the level the ticks done, and leave the colour they drew */
#define FADE(k)       (((volatile short *)FA_FADE)[k])
#define FADE_KIND     0
#define FADE_LEVEL    1
#define FADE_SPEED    2   /* or the ticks */
#define FADE_NOW      3   /* the colour drawn, three */
#define FADE_FROM     6
#define FADE_TO       9
#define FADE_TINTS(k) ((k) == 0xb || (k) == 0xc)
#define FF_CUT_FADE   0x40

/* How something of the background moves, x and y: the step into the tick,
 * and the one its pictures between are drawn with */
struct fb_slide
{
   s32 raw[2];
   s32 on[2];
   s32 fine[2];   /* a scroll's: on, in 4096ths, with what its whole pixels
                   * leave out */
};

struct fb_set
{
   u32 actors;
   s32 pos[FB_ACTORS][3];
   s32 step[FB_ACTORS][3];    /* each one's from the tick before */
   u32 scroll[FF_LAYERS];
   s32 past[FF_LAYERS][2];    /* how much further than that each layer's
                               * place is, x and y in 4096ths (fb_past) */
   u32 exact;                 /* the view's is known */
   s32 fade[6];               /* the screen's fade up to its colour, which
                               * is the one the tick drew */
   u32 envoff[FF_ENVS];       /* as for the upper area */
   struct fb_slide slide[FF_LAYERS + FF_ENVS]; /* the scrolls', then the
                                                * offsets' */
   u32 rain[FF_DROPS][4];
   ff_windows window;
   struct fb_model model[FB_MODELS];
   u32 pool_used;
   u32 pool[FB_POOL];
};

/* In patch memory at fb (ff_fps.ld); the first words are ff_fps.S's */
struct ff_build
{
   u32 mode;      /* 0 the game's drawing, 1 keeping a tick, 2 between, 3
                   * keeping one half way from the bones kept to its own */
   u32 game_sp;   /* ff_fps.S: the game's $sp and $ra at the hook */
   u32 game_ra;
   u32 call_fn;   /* ff_fps.S, ff_game_call: the routine, this code's $sp
                   * and $ra meanwhile */
   u32 call_sp;
   u32 call_ra;
   u32 m_ra;      /* ff_fps.S, ff_model: ModelDraw's $ra, $a0, the game's
                   * $sp */
   u32 m_a0;
   u32 m_sp;
   u32 magic;
   u32 frac;      /* of 4096, while mode is 2 */
   u32 cur;       /* the set the last tick filled */
   u32 have_prev; /* the other set is the tick before's */
   s32 last_vcount;
   u32 test_frac; /* tests: nonzero, every picture between at this fraction
                   * (4096: the tick's own state) */
   u32 builds;    /* ticks built, pictures made */
   u32 pictures;
   u32 estate[6]; /* the GPU's drawing settings E1..E6 */
   u32 probe_at;     /* the test: RAM at each tick's logic end */
   u32 probe[128][4];
   u32 pblock[128][64]; /* and of each 32 KiB of it */
   u32 req[5];    /* the picture port's request block */
   u32 flip;      /* the present the tick's flip shows at */
   u32 present_base; /* the present the console's field 0 would begin at */
   u32 present_now;  /* the present the last build was made in */
   u32 base_known;
   u32 pic_y;        /* the display area being drawn: 0 or 232 */
   u32 refused;      /* SAVEs the core refused (no slots: no in-betweens) */
   u32 show_failed;  /* SHOWs the core did not do */
   u32 shown[4];  /* the test bench: the present each picture is for */
   u32 n_tick;    /* the presents of the tick being built */
   u32 shift;     /* how many presents before flip + k picture k is for */
   u32 less;      /* early, and a present less so (see ff_build) */
   u32 early;     /* its pictures are for the presents up to its flip */
   u32 queue;     /* the library's queue, and where its routine for an
                   * upload is kept; 0 not found */
   u32 queue_fn;
   u32 own;       /* the tick's own picture is being drawn */
   u32 q_out, q_in; /* the library's queue as the logic left it */
   u32 q_loads;     /* uploads of it done for a tick's own picture */
   u32 vram_changed; /* builds that left VRAM changed */
   u32 check;        /* FB_CHECK: the core's CHECK answer, the last build's:
                      * pictures that left VRAM changed | refused << 16 */
   struct fb_set set[2];
   u32 part[FF_LAYERS]; /* how much further than whole pixels a picture's
                         * layers lie, 0 for all but one being drawn */
   u32 half[FB_HALF]; /* a model's own bones, while they are put half way */
};
/* A battle puts its models' faces here and 0 into the magic
 * (bt_build.c, BT_MARK_FIELD) */
typedef char fb_magic_at[
   offsetof(struct ff_build, magic) == 0x24u ? 1 : -1];


/* ---- the picture slots: the core's (e), PATCH_MANAGER_PICTURE_PORT
 * 0x1F802064 (core-timing worker's tree src/cte). A write is the address
 * of {op | slot << 8, x | y << 16, w | h << 16, present}; the last word is
 * written back 1 done, 0 not. SAVE keeps the rectangle aside and the free
 * drawing goes into VRAM as the game's would; SHOW takes the rectangle as
 * the slot's picture for that present and puts VRAM back. The slot is
 * shown with its first pixel at the display's first, so the rectangle is
 * the display area the drawing area lies in. A read gives the present the
 * frame being run shows (bits 0..23), P presents in F fields (24..27,
 * 28..31). SAVE is refused with another renderer: then no in-betweens. */
#define PICTURE_PORT (*(volatile u32 *)0x1f802064)
#define PIC_SAVE  1u
#define PIC_SHOW  2u
#define PIC_DROP  3u
#define PIC_CHECK 4u
#define PIC_PART  5u

#ifdef FF_PIC_EMULATE
/* The test bench on a core without (e): the same requests answered here.
 * The stash and the pictures 0..3 are in patch memory; the present
 * counter is made from the field count (n presents in two fields) */
#define FB_KEEP    ((volatile u32 *)0x808ce000u)  /* the stash */
#define FB_PICS    0x80838000u                    /* pictures 0..3,
                                                    * their first 320 columns */
#define FB_PIC_WORDS (368u * 240u / 2u)   /* the stash's */
#define FB_PIC(k)  ((volatile u32 *)(FB_PICS + (u32)(k) * 320u * 240u * 2u))

static void fb_vram_read(volatile u32 *to, const volatile u32 *q)
{
   u32 words = ((q[2] & 0xffff) * (q[2] >> 16) + 1) / 2, i;
   GP0 = 0x01000000u;
   GP0 = 0xc0000000u;
   GP0 = q[1];
   GP0 = q[2];
   for (i = 0; i < words && i < FB_PIC_WORDS; i++)
      to[i] = GPUREAD;
}

static void fb_vram_write(const volatile u32 *from, const volatile u32 *q)
{
   u32 words = ((q[2] & 0xffff) * (q[2] >> 16) + 1) / 2, i;
   GP0 = 0xe6000000u;
   GP0 = 0x01000000u;
   GP0 = 0xa0000000u;
   GP0 = q[1];
   GP0 = q[2];
   for (i = 0; i < words && i < FB_PIC_WORDS; i++)
      GP0 = from[i];
}

static u32 fb_vram_hash(void)
{
   u32 h = 2166136261u, i;
   GP0 = 0x01000000u;
   GP0 = 0xc0000000u;
   GP0 = 0;
   GP0 = (512u << 16) | 1024u;
   for (i = 0; i < 1024u * 512u / 2u; i++)
      h = (h ^ GPUREAD) * 16777619u;
   return h;
}

static void fb_port(volatile u32 *q)
{
   u32 op = q[0] & 0xff, slot = (q[0] >> 8) & 0xff;
   if (op == PIC_SAVE)
      fb_vram_read(FB_KEEP, q);
   else if (op == PIC_SHOW)
   {
      slot &= 3;
      {
         /* the stash's room, then the picture's first 320 columns */
         volatile u32 *to = FB_PIC(slot);
         u32 w = (q[2] & 0xffff) / 2, h = q[2] >> 16, r, c;
         GP0 = 0x01000000u;
         GP0 = 0xc0000000u;
         GP0 = q[1];
         GP0 = q[2];
         for (r = 0; r < h && r < 240; r++)
            for (c = 0; c < w; c++)
            {
               u32 px = GPUREAD;
               if (c < 160)
                  *to++ = px;
            }
      }
      fb_vram_write(FB_KEEP, q);
      fb.shown[slot & 3] = q[3];
   }
   q[3] = 1;
}

static u32 fb_port_read(void)
{
   u32 n = ff[0];
   return (((u32)VCOUNT * n / 2) & 0xffffffu) | n << 24 | 2u << 28;
}
#else
static void fb_port(volatile u32 *q)
{
   PICTURE_PORT = (u32)q;
}

static u32 fb_port_read(void)
{
   return PICTURE_PORT;
}
#endif

static u32 fb_req(u32 op, u32 slot, u32 x, u32 y, u32 w, u32 h, u32 present)
{
   volatile u32 *q = fb.req;
   q[0] = op | slot << 8;
   q[1] = x | y << 16;
   q[2] = w | h << 16;
   q[3] = present;
   fb_port(q);
   return q[3];
}

/* The present the game's flip at the end of this tick's wait shows at:
 * the field it waits for (VSync(2) from the last wait, one from now at the
 * least) at the core's P presents in F fields. The read names the present
 * being made, somewhere in the current field: the present each field
 * begins at is the least of (present - field * P / F) seen, kept while
 * ticks follow each other. The flip is seen from the first present that
 * begins at or after its field: one that begins before shows the picture
 * before, whole */
static u32 fb_flip_present(u32 fields)
{
   u32 r = fb_port_read(), p = r & 0xffffffu, np = (r >> 24) & 15u,
       nf = r >> 28;
   s32 v = VCOUNT, until = *(volatile s32 *)FA_VSYNC_LAST + (s32)fields;
   u32 base;
   fb.present_now = p;
   if (!nf || !np)
      return 0;
   if (until - v < 1)
      until = v + 1;
   base = (p - FF_PRESENT_IN(v, np, nf)) & 0xffffffu;
   if (!fb.have_prev
         || !FF_BASE_STANDS(fb.base_known, fb.present_base, base, np, nf))
      fb.present_base = base;
   fb.base_known = FF_RATE(np, nf);
   /* the presents a tick of this length has, up to its flip */
   fb.n_tick = FF_PRESENTS_AFTER(until - (s32)fields, fields, np, nf);
   return (fb.present_base + FF_PRESENT_AT(until, np, nf)) & 0xffffffu;
}

/* Picture k's slot: the one of the present it is for (ff_between.h) */
/* The present picture k of a tick of n is for. Early (fb.early): the
 * tick's own picture, k = n, at the tick's flip and the ones between
 * before it; otherwise the ones between after the flip, and the tick's
 * own the game's, a tick later */
#define FB_AT(k) ((fb.flip + (k) - fb.shift) & 0xffffffu)
static u32 fb_slot(u32 k)
{
   return FB_AT(k) & 7u;
}

/* Picture k is drawn into the drawing area of env from here on; the
 * slot's rectangle is the display area holding it, as wide as the scan
 * takes from VRAM (the field's display range shows 350 of its pixels: the
 * core's scan only takes a line from a slot that covers it whole) */
#define FB_PIC_W 368
static u32 ff_pic_begin(u32 k, u32 env)
{
   const short *r = (const short *)env;
   u32 y = (u32)r[1] >= FF_AREA_DY ? FF_AREA_DY : 0;
   fb.pic_y = y;
   return fb_req(PIC_SAVE, fb_slot(k), 0, y, FB_PIC_W, 240, 0);
}

/* Picture k is done, for its present. The tick's own is held to the next
 * tick's first, should that tick's pictures come late or not at all (a
 * tick the game is longer at, the loop left): the display's own is a tick
 * behind it until then */
static void ff_pic_end(u32 k, u32 env)
{
   (void)env;
   if (!fb_req(PIC_SHOW, fb_slot(k), 0, fb.pic_y, FB_PIC_W, 240,
            FB_AT(k) | (fb.own ? (fb.n_tick - 1u) << 24 : 0u)))
      fb.show_failed++;
}

/* ---- helpers ------------------------------------------------------- */
static u32 fb_game(u32 fn, u32 a0, u32 a1, u32 a2, u32 a3)
{
   return GAME(fn, a0, a1, a2, a3);
}

static s32 fb_abs(s32 v)
{
   return v < 0 ? -v : v;
}

static s32 fb_lerp(s32 a, s32 b, u32 f)
{
   return a + (s32)(((b - a) * (s32)f) >> 12);
}

/* to the nearest whole: a scroll moves whole pixels */
static s32 fb_lerp_round(s32 a, s32 b, u32 f)
{
   return a + (s32)(((b - a) * (s32)f + 2048) >> 12);
}

static u32 fb_off_y(u32 e, s32 dy)
{
   return (e & ~(0x7ffu << 11)) | ((((e >> 11) + (u32)dy) & 0x7ff) << 11);
}

/* The step d of x and y into a tick, after the slide z into the one before
 * (0 for none): what its pictures between are drawn with. A layer that goes
 * round starts again at its other end, in the middle of its move: there, as
 * where the view cuts to another place, they go on as they went */
static void fb_slide_on(struct fb_slide *s, const struct fb_slide *z,
      s32 x, s32 y)
{
   u32 j, cut = 0;
   s->raw[0] = s->on[0] = x;
   s->raw[1] = s->on[1] = y;
   for (j = 0; j < 2; j++)
      if (fb_abs(s->raw[j]) > FF_CUT_SCROLL
            && !(z && (fb_abs(s->raw[j] - z->raw[j]) <= FF_ON_SCROLL
                  || fb_abs(s->raw[j] - z->on[j]) <= FF_ON_SCROLL)))
         cut = 1;
   for (j = 0; cut && j < 2; j++)
      s->on[j] = z ? z->on[j] : 0;
}

/* What is left of a step frac of the way through its tick. A half goes the
 * same way whichever sign it has: an offset is a scroll the other way, and a
 * pixel between them is one with nothing at an edge */
static s32 fb_left(s32 step, u32 frac)
{
   return step < 0 ? -fb_lerp_round(-step, 0, frac)
      : fb_lerp_round(step, 0, frac);
}

/* (a drawing offset is 11 bits each way, signed) */
static s32 fb_off_step(u32 a, u32 b)
{
   return (s32)((b - a) << 21) >> 21;
}

static u32 fb_off_between(u32 b, const struct fb_slide *s, u32 frac)
{
   u32 x = b - (u32)fb_left(s->on[0], frac);
   u32 y = (b >> 11) - (u32)fb_left(s->on[1], frac);
   return (b & ~0x3fffffu) | (y & 0x7ff) << 11 | (x & 0x7ff);
}

static void fb_zero(u32 *p, u32 words)
{
   while (words--)
      *p++ = 0;
}

static struct fb_model *fb_find(struct fb_set *s, u32 model)
{
   u32 i;
   for (i = 0; i < FB_MODELS; i++)
      if (s->model[i].model == model)
         return &s->model[i];
   return 0;
}

/* ---- the GPU's drawing settings, put back as they were -------------- */
static void fb_estate_keep(void)
{
   u32 s = GPUSTAT, i;
   fb.estate[0] = 0xe1000000u | (s & 0x7ffu) | ((s >> 4) & 0x800u);
   for (i = 2; i <= 5; i++)
   {
      GP1 = 0x10000000u | i;
      fb.estate[i - 1] = (0xe0000000u + (i << 24))
         | (GPUREAD & (i == 5 ? 0x3fffffu : 0xfffffu));
   }
   fb.estate[5] = 0xe6000000u | ((s >> 11) & 3u);
}

static void fb_estate_put(void)
{
   u32 i;
   for (i = 0; i < 6; i++)
      GP0 = fb.estate[i];
}

/* The hooks at ModelsDraw's and the scene's calls (ff_fps.S): the game's
 * own routines but while this draws, so that the game enters them with
 * its registers as it left them */
extern u32 ff_entry_model[2], ff_entry_load[2];
void ff_model(void);
#define FB_J(a) (0x08000000u | (((u32)(a) & 0x0FFFFFFFu) >> 2))
static void fb_hooks(int on)
{
   int loads = on && !fb.own;
   ff_entry_model[0] = on ? FB_J(ff_model) : FB_J(FA_F_MODELDRAW);
   ff_entry_load[0]  = loads ? 0x03E00008u : FB_J(FA_LOADIMAGE); /* jr $ra */
   ff_entry_load[1]  = loads ? 0x00001021u : 0u;             /* move $v0, $zero */
}

static const s32 fb_none[3] = {0, 0, 0};

static int fb_far(const s32 *a, const s32 *b, s32 limit)
{
   return fb_abs(a[0] - b[0]) > limit || fb_abs(a[1] - b[1]) > limit
      || fb_abs(a[2] - b[2]) > limit;
}

/* ---- ModelDraw's sites while a drawing here runs (ff_fps.S, ff_model):
 * the model's bones kept, or put between the two ticks', before the
 * game's ModelDraw runs on them from the game's own stack */
/* The bone m, put between two turned far from each other, back to the size
 * each way it has at both (their squares, those of b): what is put between
 * is too small across the axis it turns about. M (3 - S^-1 M'M) / 2, which
 * comes to the matrix of that size nearest to M */
static void fb_right(s32 *m, const s32 *b)
{
   s32 n[9], q[9], size[3];
   u32 i, j, k;
   for (j = 0; j < 3; j++)
      size[j] = b[j] * b[j] + b[j + 3] * b[j + 3] + b[j + 6] * b[j + 6];
   for (k = 0; k < 4; k++)
   {
      for (i = 0; i < 3; i++)
      {
         /* (12 bits of fraction, of any size) */
         u32 up = size[i] < 1 << 18 ? 12 : size[i] < 1 << 24 ? 6 : 0;
         s32 d  = size[i] >> (12 - up);
         if (!d)
            return;
         for (j = 0; j < 3; j++)
            q[i * 3 + j] = (m[i] * m[j] + m[i + 3] * m[j + 3]
                  + m[i + 6] * m[j + 6]) * (1 << up) / d;
      }
      for (i = 0; i < 9; i += 3)
         for (j = 0; j < 3; j++)
            n[i + j] = (3 * m[i + j] - ((m[i] * q[j] + m[i + 1] * q[j + 3]
                        + m[i + 2] * q[j + 6]) >> 12)) >> 1;
      for (i = 0; i < 9; i++)
         m[i] = n[i];
   }
}

/* How far a bone is turned from a to b, a 3x3 of s16 in the first 18 bytes
 * of each: three times trace(A'B), which with no turn is the squares of all
 * the elements of both, kept in size, and with one of n degrees (1 + 2 cos n)
 * / 3 of that, whatever the size the model is drawn at. (A quarter of it each
 * way in the sums, for the largest to fit) */
static s32 fb_turn(const s32 *a, const s32 *b, s32 *ea, s32 *eb, s32 *size)
{
   u32 j;
   s32 dot = 0;
   *size   = 0;
   for (j = 0; j < 9; j++)
   {
      s32 x, y;
      ea[j] = x = (short)(j & 1 ? a[j / 2] >> 16 : a[j / 2]);
      eb[j] = y = (short)(j & 1 ? b[j / 2] >> 16 : b[j / 2]);
      x >>= 2;
      y >>= 2;
      dot   += x * y;
      *size += x * x + y * y;
   }
   return dot * 3;
}

static void fb_bones_between(u32 *bones, const s32 *a, const s32 *b,
      u32 words, u32 frac, const s32 *went)
{
   s32 ea[9], eb[9], turn, size;
   u32 i, j, far = 0, away = 0;
   for (i = 0; i < words; i += 8)
   {
      s32 d[3];
      for (j = 0; j < 3; j++)
         d[j] = b[i + 5 + j] - a[i + 5 + j];
      if (fb_far(d, fb_none, FF_CUT_BONE) && fb_far(d, went, FF_ON_BONE))
         a = b;
      away |= fb_far(d, fb_none, FF_CUT_POSE);
      far  |= fb_turn(a + i, b + i, ea, eb, &size) < 0;
   }
   if (far && away)
      a = b;   /* another pose, not a move */
   for (i = 0; i < words; i += 8)
   {
      /* Halfway between two rotations far apart is a matrix near nothing,
       * which the model's drawing blows up. From 45 degrees on what is
       * between them is put right (fb_right). Where a bone is turned more
       * than 120, all that are more than 60 are this tick's: with some of a
       * body turned round between and some not it comes apart */
      turn = fb_turn(a + i, b + i, ea, eb, &size);
      if (far && turn < size)
      {
         for (j = 0; j < 8; j++)
            bones[i + j] = (u32)b[i + j];
         continue;
      }
      for (j = 0; j < 9; j++)
         ea[j] = fb_lerp(ea[j], eb[j], frac);
      if (frac < 4096 && turn < size - (size >> 4) * 3)
         fb_right(ea, eb);
      for (j = 0; j < 4; j++)
         bones[i + j] = ((u32)ea[j * 2 + 1] << 16) | ((u32)ea[j * 2] & 0xffff);
      bones[i + 4] = ((u32)b[i + 4] & 0xffff0000u) | ((u32)ea[8] & 0xffff);
      for (j = 5; j < 8; j++)
         bones[i + j] = (u32)fb_lerp(a[i + j], b[i + j], frac);
   }
}

void ff_model_bones(u32 model)
{
   u32 words = (u32)(*(volatile unsigned char *)(model + 2)) * 8;
   u32 *bones = *(u32 **)(model + 0x20);
   struct fb_set *cur = &fb.set[fb.cur];
   struct fb_model *m, *p;
   u32 i;

   if (fb.mode == 1 || fb.mode == 3)
   {
      if (!words || cur->pool_used + words > FB_POOL)
         return;
      m = fb_find(cur, model);
      if (!m || m->words != words)
      {
         m = fb_find(cur, 0);
         if (!m)
            return;
         m->model = model;
         m->words = words;
         m->at    = cur->pool_used;
         cur->pool_used += words;
      }
      else if (fb.mode == 3)
      {
         /* a tick that is half of the game's: from the pose of its start,
          * kept, to the one it goes to */
         u32 *own = fb.half;
         for (i = 0; i < words && i < FB_HALF; i++)
            own[i] = bones[i];
         if (words <= FB_HALF)
            fb_bones_between(bones, (const s32 *)&cur->pool[m->at],
                  (const s32 *)own, words, 2048, fb_none);
      }
      for (i = 0; i < words; i++)
         cur->pool[m->at + i] = bones[i];
      p = fb.have_prev ? fb_find(&fb.set[fb.cur ^ 1], model) : 0;
      for (i = 0; i < 3; i++)
         m->step[i] = p && p->words == words ? (s32)(bones[5 + i]
               - fb.set[fb.cur ^ 1].pool[p->at + 5 + i]) : 0;
      return;
   }
   m = fb_find(cur, model);
   p = fb_find(&fb.set[fb.cur ^ 1], model);
   if (m && p && m->words == words && p->words == words)
   {
      const s32 *a = (const s32 *)&fb.set[fb.cur ^ 1].pool[p->at];
      const s32 *b = (const s32 *)&cur->pool[m->at];
      fb_bones_between(bones, a, b, words, fb.frac, p->step);
   }
}

/* ---- the rain ------------------------------------------------------- */
static void fb_rain_keep(struct fb_set *s)
{
   u32 i;
   for (i = 0; i < FF_DROPS; i++)
   {
      volatile const short *d = FF_DROP(i);
      u32 *k = s->rain[i];
      k[0] = ((u32)(u16)d[1] << 16) | (u16)d[0];
      k[1] = ((u32)(d[0xb] == 1) << 16) | (u16)d[2];
      k[2] = ((u32)(u16)d[5] << 16) | (u16)d[4];
      k[3] = (u16)d[6];
   }
}

static void fb_rain_put(const struct fb_set *sa, const struct fb_set *sb,
      u32 frac)
{
   u32 i, j;
   for (i = 0; i < FF_DROPS; i++)
   {
      const u32 *a = sa->rain[i], *b = sb->rain[i];
      volatile short *d = FF_DROP(i);
      short v[6], w[6];
      if (!(b[1] >> 16) || !(a[1] >> 16))
         continue;
      v[0] = (short)b[0]; v[1] = (short)(b[0] >> 16); v[2] = (short)b[1];
      v[3] = (short)b[2]; v[4] = (short)(b[2] >> 16); v[5] = (short)b[3];
      w[0] = (short)a[0]; w[1] = (short)(a[0] >> 16); w[2] = (short)a[1];
      w[3] = (short)a[2]; w[4] = (short)(a[2] >> 16); w[5] = (short)a[3];
      for (j = 0; j < 6; j++)
         if (fb_abs(v[j] - w[j]) > FF_CUT_DROP)
            break;
      if (j < 6)
         continue;
      for (j = 0; j < 6; j++)
         v[j] = (short)fb_lerp(w[j], v[j], frac);
      d[0] = v[0]; d[1] = v[1]; d[2] = v[2];
      d[4] = v[3]; d[5] = v[4]; d[6] = v[5];
   }
}

/* ---- the game's drawing of a tick, as its loop runs it (0x800A2984 ..
 * 0x800A2A0C); between ticks, the drops are put between after their step */
static void fb_draw(u32 f)
{
   if (!MOVIE || MOVIE_BG == 1)
      BgDraw(f);
   ModelsDraw(f);
   FieldDraw1();
   if (fb.mode != 2)
      fb_rain_keep(&fb.set[fb.cur]);
   else
      fb_rain_put(&fb.set[fb.cur ^ 1], &fb.set[fb.cur], fb.frac);
   FieldDraw2(f, f + FO(0x1749c), CAMERA, f + FO(0x17490));
#ifndef FA_NO_DRAW3
   FieldDraw3(f, CAMERA, FIELD3_ARG + 0x38);
#endif
   WindowsDraw();
}

/* ---- the game's present of frame struct i (0x800A2B34 .. 0x800A2D2C),
 * without its flip, into picture k. Not its call of 0x800ab310: that is
 * the movie player's step (no movie plays while pictures are built) */
/* nonzero: drawn (zero: the core refused the slot) */
static u32 fb_present(u32 i, u32 k)
{
   u32 f = FRAME(i), j;
   if (fb.own)
      ;   /* begun before the drawing, for its uploads */
   else if (!ff_pic_begin(k, DRAWENV(i)))
   {
      fb.refused++;
      return 0;
   }
   for (j = 0; j < FF_LAYERS; j++)
      if (fb.part[j])
         fb_req(PIC_PART, j + 1u, fb.part[j] & 0xffffu, fb.part[j] >> 16, 0,
               0, 0);
   PutDrawEnv(DRAWENV(i));
   ClearImage(DRAWENV(i), 0, 0, 0);
   if (!NO_SCENE)
   {
      DrawOTag(f + FO(0x4190));
      DrawOTag(f + 0x3ffc);
      DrawOTag(f + FO(0x418c));
      if (MENU_ON)
         DrawOTag(MENU_OT(i));
   }
   DrawOTag(f + FO(0x1748c));
   DrawSync(0);
   ff_pic_end(k, DRAWENV(i));
   fb.pictures++;
   return 1;
}

static void fb_queue_hide(void);

/* The bones of the poses a half tick comes from, kept for fb_keep. What
 * it draws is thrown away with the rest of the RAM it changed */
static void fb_keep_start(u32 i)
{
   struct fb_set *s = &fb.set[fb.cur];
   u32 j;
   s->pool_used = 0;
   for (j = 0; j < FB_MODELS; j++)
      s->model[j].model = 0;
   rl_pose(0);
   fb.mode = 1;
   fb_hooks(1);
   ModelsDraw(FRAME(i));
   fb_hooks(0);
   fb.mode = 0;
   FB_RESTORE();
   fb_queue_hide();
   rl_pose(1);
}

/* ---- where the view is, to parts of a pixel ------------------------
 * The game has the view follow an actor: the actor's place, cut to whole
 * units, goes through the scene's camera, the point on the screen is cut to
 * whole pixels and kept within the scene's edges. The place has 12 bits
 * more, so the same is done here with all of them. The two layers that move
 * by themselves are the view's times a factor in 256ths and their own place
 * in 16ths of a pixel, each cut to whole ones. A script moves the view in so
 * many steps from a place to another, or to an actor's, along a line or half
 * a turn of the cosine */
#define VIEW(j)      ((s32)((volatile short *)(FA_CAMERA - 8u))[(j) * 2u])
#define LAYERS_AT    ((const volatile short *)FIELD3_ARG)
/* (cut twice, along a line: a little over two pixels; by whole units near
 * the camera: nearly five, on the floors there are) */
#define FB_VIEW_FAR  (5 << 12)
#define PAN(j)       ((s32)((volatile short *)FA_PAN)[(j) * 2u])
#define PAN_STEPS    ((s32)*(volatile short *)FA_PAN_STEPS)
#define PAN_STEP     ((s32)*(volatile short *)FA_PAN_STEP)
/* what a script last asked of the view, the actor for it, and 1 while it is
 * on its way */
#define VIEW_ASKED   (((volatile unsigned char *)FA_FADE)[-0x2f])
#define VIEW_ACTOR   (((volatile unsigned char *)FA_FADE)[-0x2e])
#define VIEW_GOING   (((volatile unsigned char *)FA_FADE)[-0x2d])
#define COSINE(i)    ((s32)((volatile short *)FA_SINES)[((i) & 255u) * 2u + 1u])

/* The view that has the actor at pos in its middle, x and y in 4096ths. 0:
 * not known here */
static u32 fb_view(const s32 *pos, s32 *view)
{
   const volatile short *m = (const volatile short *)CAMERA;
   const volatile s32 *t   = (const volatile s32 *)(CAMERA + 0x14u);
   const volatile short *l = LAYERS_AT;
   const s32 up = *(const volatile short *)(FA_ACTORS - 0x12u);
   s32 v[3];
   u32 i, j;
   for (i = 0; i < 3; i++)
   {
      s32 on = 0, less = 0;
      if (fb_abs(t[i]) >= 1 << 17)
         return 0;
      for (j = 0; j < 3; j++)
      {
         const s32 r = m[i * 3u + j];
         on   += r * ((pos[j] >> 12) + (j == 2 ? up : 0));
         less += r * (pos[j] & 4095);
      }
      if (fb_abs(on) >= 1 << 29)
         return 0;
      v[i] = on + (less >> 12) + t[i] * 4096;
   }
   if (m[0x12] <= 0)
      return 0;
   for (i = 0; i < 2; i++)
   {
      const s32 in = i ? 0x78 : 0xa0;
      s32 x = ff_view_at(m[0x12], v[i], v[2]);
      if (x > (l[8 + i] - in) * 4096)
         x = (l[8 + i] - in) * 4096;
      if (x < (l[6 + i] + in) * 4096)
         x = (l[6 + i] + in) * 4096;
      view[i] = x;
   }
   return 1;
}

/* Where the view of this tick is; z the tick before, whose moves it goes by */
static u32 fb_view_now(const struct fb_set *z, s32 *view)
{
   const u32 asked = VIEW_ASKED;
   const s32 steps = PAN_STEPS, step = PAN_STEP - 1;
   u32 who, i;
   if (!*(const volatile short *)FA_VIEW_MOVED)
   {
      /* (only here: a script's move is not kept to a line) */
      const volatile short *l = LAYERS_AT;
      const u32 kind = *(const volatile unsigned char *)(l + 10);
      who = *(const volatile u16 *)FA_FOLLOW;
      if (who >= z->actors || !fb_view(z->pos[who], view))
         return 0;
      if (kind == 1 || kind == 2)
      {
         s32 low[2], high[2];
         for (i = 0; i < 2; i++)
         {
            low[i]  = l[6 + i];
            high[i] = l[8 + i];
         }
         ff_view_line(kind, low, high, view);
      }
      return 1;
   }
   if (VIEW_GOING != 1)
      return 0;
   who = VIEW_ACTOR;
   if (asked >= 1 && asked <= 3)
   {
      if (who >= z->actors || !fb_view(z->pos[who], view))
         return 0;
      if (asked == 1)
         return 1;
   }
   else if (asked != 5 && asked != 6)
      return 0;
   else
      for (i = 0; i < 2; i++)
         view[i] = -PAN(i * 2u + 1u) * 4096;
   if (step < 0 || step >= steps)
      return 0;
   for (i = 0; i < 2; i++)
   {
      const s32 from = -PAN(i * 2u) * 4096;
      const s32 way  = view[i] - from;
      if (asked == 2 || asked == 5)
         view[i] = from + way / steps * step + way % steps * step / steps;
      else
      {
         const u32 turn = (u32)step * 4096u / (u32)steps;
         const s32 a    = COSINE((turn >> 5) + 128u);
         const s32 b    = COSINE((turn >> 5) + 129u);
         /* (18 bits: from 0 to 1) */
         const s32 part = (a + 4096) * 32 + (b - a) * (s32)(turn & 31u);
         view[i] = from + ((way >> 7) * (part >> 6) >> 5);
      }
   }
   return 1;
}

/* What the whole pixels of the tick's scrolls leave out. Only for a tick
 * whose own picture is made here too, with the same */
static void fb_past(struct fb_set *s, const struct fb_set *z)
{
   const volatile short *l = LAYERS_AT;
   s32 view[2];
   u32 i, j;
   s->exact = 0;
   for (i = 0; i < FF_LAYERS; i++)
      s->past[i][0] = s->past[i][1] = 0;
   if (!fb.own || !fb.have_prev)
      return;
   /* (the view is put before the tick's moves are made) */
   if (fb_view_now(z, view))
   {
      view[0] += VIEW(0) * 4096;
      view[1] += VIEW(1) * 4096;
      if (fb_abs(view[0]) <= FB_VIEW_FAR && fb_abs(view[1]) <= FB_VIEW_FAR)
      {
         s->past[0][0] = view[0];
         s->past[0][1] = view[1];
         s->exact      = 1;
      }
   }
   for (i = 1; i < FF_LAYERS; i++)
      for (j = 0; j < 2; j++)
      {
         const s32 k    = l[0x12 + i * 2u + j];
         const s32 wide = l[0x0a + i * 2u + j];
         const s32 own  = l[0x0e + i * 2u + j];
         const s32 view = -VIEW(j) * k;
         const u32 v    = s->scroll[i] >> (j * 16u);
         const u32 w    = s->scroll[0] >> (j * 16u);
         /* (the layer goes round at its width) */
         if (wide && (short)((u32)((view >> 8) + (own >> 4)) - (v - w)
                  + (u32)VIEW(j)) % wide == 0)
            s->past[i][j] = ((view & 255) << 4) + ((own & 15) << 8)
               + ((s->past[0][j] * k) >> 8);
      }
}

/* A picture's layers: each back so many whole pixels from the tick's place,
 * and the rest for the core. Those of the environments that go with one */
static const unsigned char fb_env_layer[FF_ENVS] = {FF_LAYERS, 0, 1, 2, 0, 0};

static void fb_layer_part(u32 l, s32 x, s32 y)
{
   if (x > 0x7000 || x < -0x7000 || y > 0x7000 || y < -0x7000)
      x = y = 0;
   fb.part[l] = ((u32)x & 0xffffu) | (u32)y << 16;
}

/* (the number of a layer in bits 22 and 23 of its offset) */
static u32 fb_layer_mark(u32 e, u32 j)
{
   const u32 l = fb_env_layer[j];
   return (e & ~0xc00000u) | (l < FF_LAYERS && fb.part[l] ? (l + 1u) << 22 : 0);
}

/* The tick's state: read, then evaluated by the game's own drawing */
static void fb_keep(u32 i, u32 half)
{
   struct fb_set *s = &fb.set[fb.cur];
   const struct fb_set *z = &fb.set[fb.cur ^ 1]; /* the tick before */
   u32 f = FRAME(i), n = (u32)(s32)ACTORS, a, j;
   if (n > FB_ACTORS)
      n = FB_ACTORS;
   s->actors = n;
   for (a = 0; a < n; a++)
      for (j = 0; j < 3; j++)
      {
         s->pos[a][j]  = ACTOR(a)[j];
         s->step[a][j] = fb.have_prev && a < z->actors
            ? s->pos[a][j] - z->pos[a][j] : 0;
      }
   for (j = 0; j < FF_LAYERS; j++)
   {
      u32 v = s->scroll[j] = SCROLL(j), w = fb.have_prev ? z->scroll[j] : v;
      fb_slide_on(&s->slide[j], fb.have_prev ? &z->slide[j] : 0,
            (short)(v - w), (short)((v >> 16) - (w >> 16)));
   }
   fb_past(s, z);
   for (j = 0; j < FF_LAYERS; j++)
      for (a = 0; a < 2; a++)
      {
         struct fb_slide *d = &s->slide[j];
         d->fine[a] = d->on[a] != d->raw[a]
            ? (fb.have_prev ? z->slide[j].fine[a] : 0)
            : d->on[a] * 4096 + (fb.have_prev
                  ? s->past[j][a] - z->past[j][a] : 0);
      }
   for (j = 0; j < 3; j++)
      s->fade[j] = FADE(j);
   ff_windows_keep(s->window);
   if (!half)
   {
      s->pool_used = 0;
      for (j = 0; j < FB_MODELS; j++)
         s->model[j].model = 0;
   }
   fb.mode = half ? 3 : 1;
   fb_hooks(1);
   fb_draw(f);
   fb_hooks(0);
   fb.mode = 0;
   for (j = FADE_NOW; j < FADE_NOW + 3; j++)
      s->fade[j] = FADE(j);
   for (j = 0; j < FF_ENVS; j++)
   {
      u32 v = s->envoff[j] = fb_off_y(FF_ENV(f, j)[2], -(s32)i * FF_AREA_DY);
      u32 w = fb.have_prev ? z->envoff[j] : v;
      fb_slide_on(&s->slide[FF_LAYERS + j],
            fb.have_prev ? &z->slide[FF_LAYERS + j] : 0,
            fb_off_step(w, v), fb_off_step(w >> 11, v >> 11));
   }
   if (!fb.own)
      return;
   /* the tick's own picture is made of this drawing */
   for (j = 0; j < FF_LAYERS; j++)
      fb_layer_part(j, -s->past[j][0], -s->past[j][1]);
   for (j = 0; j < FF_ENVS; j++)
      FF_ENV(f, j)[2] = fb_layer_mark(FF_ENV(f, j)[2], j);
}

/* What a tick's whole pixel leaves out past the first pixel: a view along a
 * line is cut more than once */
static s32 fb_past_one(s32 past)
{
   return past > 4095 ? past - 4095 : past < -4095 ? past + 4095 : 0;
}

/* How many whole pixels layer l's scroll is on from the tick's frac of the
 * way there, x or y; the rest goes to *part. The view's are cut as the game
 * cuts them, so that each is gone on to when it is due; never past either
 * tick's */
static s32 fb_layer_on(const struct fb_set *sa, const struct fb_set *sb,
      u32 l, u32 a, u32 frac, s32 *part)
{
   const struct fb_slide *s = &sb->slide[l];
   const s32 at = sb->past[l][a]
      - (((s->fine[a] >> 4) * (s32)(4096u - frac)) >> 8);
   s32 on = -fb_left(s->on[a], frac);
   if (!l && sa->exact && sb->exact)
   {
      const s32 from = -s->on[a];
      const s32 more = fb_past_one(sb->past[l][a]);
      const s32 due  = at - more
         + (((more - fb_past_one(sa->past[l][a])) * (s32)(4096u - frac)) >> 12);
      /* (cut down where it goes by an actor's place, and back to where it
       * began where a script moves it) */
      on = sa->past[l][a] + sb->past[l][a] < 0 ? -(-due >> 12) : due >> 12;
      if (on > (from > 0 ? from : 0))
         on = from > 0 ? from : 0;
      if (on < (from < 0 ? from : 0))
         on = from < 0 ? from : 0;
   }
   *part = on * 4096 - at;
   return on;
}

/* The fade frac of the way from one tick's to the next one's. A colour that
 * goes to another is drawn as the game draws it, from the one tick's to the
 * other's: its level counts ticks, and has nothing between them */
static void fb_fade_put(const s32 *a, const s32 *b, u32 frac)
{
   const s32 kind = b[FADE_KIND];
   s32 on;
   u32 j;
   if (a[FADE_KIND] && a[FADE_KIND] != kind)
      return;   /* begun anew */
   if (!FADE_TINTS(kind))
   {
      on = fb_abs(b[FADE_LEVEL] - a[FADE_LEVEL]);
      if (on <= FF_CUT_FADE || (on == b[FADE_SPEED] && a[FADE_KIND]))
         FADE(FADE_LEVEL) = (short)fb_lerp_round(a[FADE_LEVEL],
               b[FADE_LEVEL], frac);
      return;
   }
   on = a[FADE_KIND] && b[FADE_LEVEL] == a[FADE_LEVEL] + 1;
   for (j = 0; j < 3 && !on; j++)
      if (fb_abs(b[FADE_NOW + j] - (a[FADE_KIND] ? a[FADE_NOW + j] : 0))
            > FF_CUT_FADE)
         return;
   for (j = 0; j < 3; j++)
   {
      FADE(FADE_FROM + j) = (short)(a[FADE_KIND] ? a[FADE_NOW + j] : 0);
      FADE(FADE_TO + j)   = (short)b[FADE_NOW + j];
   }
   FADE(FADE_SPEED) = 4096;
   FADE(FADE_LEVEL) = (short)(frac - 1); /* (stepped before it draws) */
}

/* A picture frac of the way from the tick before to this one */
static u32 fb_between(u32 i, u32 frac, u32 k)
{
   const struct fb_set *sa = &fb.set[fb.cur ^ 1], *sb = &fb.set[fb.cur];
   u32 f = FRAME(i), a, j;
   s32 on[FF_LAYERS][2];
   for (a = 0; a < sb->actors; a++)
   {
      const s32 *pa = sa->pos[a], *pb = sb->pos[a];
      if (a >= sa->actors || (fb_far(sb->step[a], fb_none, FF_CUT_POS)
               && fb_far(sb->step[a], sa->step[a], FF_ON_POS)))
         continue;
      for (j = 0; j < 3; j++)
         ACTOR(a)[j] = fb_lerp(pa[j], pb[j], frac);
   }
   for (j = 0; j < FF_LAYERS; j++)
   {
      u32 v = sb->scroll[j];
      s32 x, y;
      on[j][0] = fb_layer_on(sa, sb, j, 0, frac, &x);
      on[j][1] = fb_layer_on(sa, sb, j, 1, frac, &y);
      fb_layer_part(j, x, y);
      SCROLL(j) = ((v >> 16) + (u32)on[j][1]) << 16
         | ((v + (u32)on[j][0]) & 0xffff);
   }
   fb_fade_put(sa->fade, sb->fade, frac);
   fb.frac = frac;
   fb.mode = 2;
   fb_hooks(1);
   fb_draw(f);
   fb_hooks(0);
   fb.mode = 0;
   /* (its scripts put them in the last table's list, wherever in it) */
   ff_windows_put(sa->window, sb->window, FF_WINDOWS,
         (volatile u32 *)(f + FO(0x1748cu)),
         **(const volatile unsigned char *const volatile *)FA_SCRIPTS ^ 1u,
         frac);
   for (j = 0; j < FF_ENVS; j++)
   {
      const struct fb_slide *e = &sb->slide[FF_LAYERS + j];
      const u32 l = fb_env_layer[j];
      u32 v = sb->envoff[j];
      if (l < FF_LAYERS && e->on[0] == -sb->slide[l].on[0]
            && e->on[1] == -sb->slide[l].on[1])
         v = fb_layer_mark((v & ~0x3fffffu)
               | (((v >> 11) - (u32)on[l][1]) & 0x7ff) << 11
               | ((v - (u32)on[l][0]) & 0x7ff), j);
      else
         v = fb_off_between(v, e, frac) & ~0xc00000u;
      FF_ENV(f, j)[2] = fb_off_y(v, (s32)i * FF_AREA_DY);
   }
   return fb_present(i, k);
}

/* The library's queue hidden from the free work: what is in it is the
 * game's, run on the game's lane; the section puts it back */
static void fb_queue_hide(void)
{
   GPU_QUEUE_OUT = GPU_QUEUE_IN;
}

/* The uploads the logic asked for that the library still has in its
 * queue (behind the drawing of the picture before): done here, into the
 * tick's own picture, as the game's lane will do them before it draws the
 * tick. An entry is 0x60 bytes: the routine, its two arguments (the
 * first the rectangle, copied into the entry), 64 of them */
/* Where the library keeps them is read from its own code, the same
 * library on every disc: LoadImage loads the address of its routines'
 * table (lui, lw at +0x2c), and the routine that adds an entry forms the
 * address of an entry's copied words (lui, addiu at LoadImage + 0x1c10,
 * 12 into the first entry). Not found: no early pictures */
static u32 fb_addr(u32 at, u32 op)
{
   const volatile u32 *w = (const volatile u32 *)at;
   if ((w[0] >> 16) != (0x3c00u | (op & 0x1fu))
         || (w[1] >> 16) != (op >> 5))
      return 0;
   return (w[0] << 16) + (u32)(s32)(short)w[1];
}

static u32 fb_queue_find(void)
{
   /* lui $v0 / lw $v0, n($v0); lui $v1 / addiu $v1, $v1, n */
   fb.queue_fn = fb_addr(FA_LOADIMAGE + 0x2cu, 2u | 0x8c42u << 5);
   fb.queue    = fb_addr(FA_LOADIMAGE + 0x1c10u, 3u | 0x2463u << 5);
   if (!fb.queue_fn || !fb.queue)
      return 0;
   fb.queue -= 12u;
   return 1;
}

static void fb_queued_loads(void)
{
   u32 e = fb.q_out & 63u, end = fb.q_in & 63u, k;
   u32 fn = *(const volatile u32 *)(*(const volatile u32 *)fb.queue_fn + 32u);
   for (k = 0; e != end && k < 64; k++, e = (e + 1) & 63u)
   {
      const volatile u32 *q = (const volatile u32 *)(fb.queue + e * 0x60u);
      if (q[0] != fn)
         continue;
      LoadImage(q[1], q[2]);
      fb.q_loads++;
   }
}

#ifdef FB_PROBE
/* From ff_fps.S at every logic end, before anything else (no section: it
 * only reads): the field count, the line count, a digest of the RAM */
void ff_probe(void)
{
   const volatile u32 *r = (const volatile u32 *)0x80000000u;
   u32 h = 2166136261u, i;
   u32 *bl = fb.pblock[fb.probe_at & 127];
   u32 *l = fb.probe[fb.probe_at++ & 127];
   for (i = 0; i < 0x200000u / 4; i++)
   {
      if (!(i & 0x1fff))
         bl[i >> 13] = 2166136261u;
      bl[i >> 13] = (bl[i >> 13] ^ r[i]) * 16777619u;
      h = (h ^ r[i]) * 16777619u;
   }
   l[0] = (u32)VCOUNT;
   l[1] = *(volatile u32 *)0x1f801110;
   l[2] = h;
   l[3] = *(volatile u32 *)0x1f801100;
}
#endif

/* From ff_fps.S at the end of the tick's logic, in a section opened with
 * 2, on patch memory's stack */
void ff_build(void)
{
   u32 i = BUF_INDEX & 1, n = ff[0], k, fields, uneven = 0, half;
   s32 v = VCOUNT;
#ifdef FF_PIC_EMULATE
   u32 vram;
#endif
#ifdef FB_EMPTY
   (void)*(volatile u32 *)0x1f801110;   /* test: one read of root counter 1 */
   if (v)
      return;
#endif

   if (fb.magic != FB_MAGIC)
   {
      fb_zero((u32 *)&fb.frac,
            (sizeof(fb) - ((u32)&fb.frac - (u32)&fb)) / 4);
      fb.magic = FB_MAGIC;
   }
   if (v - fb.last_vcount > FB_GAP || v - fb.last_vcount <= 0)
      fb.have_prev = 0;
   fb.last_vcount = v;
#ifdef FF_PIC_EMULATE
   vram = fb_vram_hash();
#endif
   /* the Real type's ticks (ff_real.c) are a field. Early, a tick's
    * pictures are for the presents of its own wait; otherwise for the
    * next tick's, which is how long they have */
   fields = rl_tick_mine() ? 1 : 2;
   fb.flip = fb_flip_present(fields);
   fb.early = fb_queue_find();
   if (fb.early && fields == 1)
   {
      n      = fb.flip ? fb.n_tick : n / 2;
      uneven = fb.flip && fb.base_known == FF_RATE(3u, 2u);
   }
   else if (fb.early)
      ;
   else if (rl_next_mine())
      n /= 2;
#ifdef FB_CHECK
   /* test: the core compares all of VRAM before and after each picture */
   fb.check = fb_req(PIC_CHECK, 0, 1, 0, 0, 0, 0);
#endif
   fb_estate_keep();
   fb.q_out = GPU_QUEUE_OUT;
   fb.q_in  = GPU_QUEUE_IN;
   fb_queue_hide();
   fb.cur ^= 1;
   fb.n_tick = n;
   /* Early, the tick's first picture is for the present after the one the
    * tick began in. Where the logic is done too late for that (a rate
    * with two presents to the field, a heavy scene), all of the tick's
    * pictures are a present later from then on, evenly, and no picture is
    * dropped every tick */
   if (!fb.have_prev)
      fb.less = 0;
   fb.shift = 0;
   if (fb.early)
   {
      fb.shift = n;
      /* (a tick of one present among ticks of two goes with them) */
      if (uneven && n == 1 && fb.less)
         fb.shift = 0;
      if (n >= 2 && (fb.less || (((fb.flip + 1 - n) - fb.present_now)
                  & 0xffffffu) >= 0x800000u))
      {
         fb.less  = 1;
         fb.shift = n - 1;
      }
   }
   fb.own = 0;
   half   = fb.have_prev && rl_half();
   if (half)
      fb_keep_start(i);
   rl_drawn();
   /* the tick's own picture, for its flip: the drawing that keeps the
    * tick's state is the game's own with its uploads (the ones the
    * library has yet to do first), into the picture, which puts VRAM
    * back. Not on a tick with none before it, whose flip is not known */
   if (fb.early && fb.have_prev && fb.flip && n >= 1 && !(uneven && n < 2))
   {
      if (ff_pic_begin(n, DRAWENV(i)))
      {
         fb.own = 1;
         fb_queued_loads();
      }
      else
         fb.refused++;
   }
   fb_keep(i, half);
   if (fb.own)
   {
      fb_present(i, n);
      fb.own = 0;
   }
#ifdef FF_PIC_EMULATE
   /* the test bench: the tick's own picture too, to compare with the
    * game's (the drawing done here must be the game's to the pixel) */
   fb_present(i, 0);
#endif
   if (fb.have_prev && fb.flip)
      for (k = 1; k < n || (uneven && k == n && n == 1); k++)
      {
         FB_RESTORE();
         fb_queue_hide();
         if (!fb_between(i, fb.test_frac ? fb.test_frac
                  : uneven ? FF_UNEVEN_PART(k, n) : (k << 12) / n, k))
            break;
      }
   fb_estate_put();
#ifdef FF_PIC_EMULATE
   if (fb_vram_hash() != vram)
      fb.vram_changed++;
#endif
   fb.have_prev = 1;
   fb.builds++;
}
