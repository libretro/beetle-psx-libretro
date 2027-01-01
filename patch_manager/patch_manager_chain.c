/* The linked-list work PATCH_MANAGER_CHAIN_PORT does
 * (patch_manager_chain.h). */
#include "patch_manager_chain.h"
#include "patch_manager.h"
#include <retro_inline.h>

#define CH_END   0xFFFFFFu
#define CH_ADDR  0xFFFFFFu
/* nodes a walk takes at most where the request names no limit: a list
 * that loops back on itself is walked no further */
#define CH_STEPS 0x100000u

#define RD(a)     (ch_read(m, (a) & CH_ADDR & ~3u))
#define WR(a, v)  (ch_write(m, (a) & CH_ADDR & ~3u, (v)))
#define ARG(i)    RD(req + 4u * (i))
#define OUT(i, v) WR(req + 4u * (i), (v))
#define NEXT(a)   (RD(a) & CH_ADDR)

static INLINE uint32_t ch_word(const uint8_t *p)
{
   return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
      | ((uint32_t)p[3] << 24);
}

static INLINE uint32_t ch_read(const pm_chain_mem_t *m, uint32_t a)
{
   if (m->patch && a - m->patch_base < m->patch_bytes)
      return ch_word(m->patch + (a - m->patch_base));
   if (m->ram && a < m->ram_end)
      return ch_word(m->ram + (a & m->ram_mask));
   return m->read32(m->user, a);
}

static INLINE void ch_write(const pm_chain_mem_t *m, uint32_t a, uint32_t v)
{
   if (m->patch && a - m->patch_base < m->patch_bytes)
   {
      uint8_t *p = m->patch + (a - m->patch_base);
      p[0] = (uint8_t)v;
      p[1] = (uint8_t)(v >> 8);
      p[2] = (uint8_t)(v >> 16);
      p[3] = (uint8_t)(v >> 24);
   }
   else
      m->write32(m->user, a, v);
}

uint32_t pm_chain_ops(void)
{
   return (1u << PATCH_MANAGER_CHAIN_MOVE) | (1u << PATCH_MANAGER_CHAIN_DROP)
      | (1u << PATCH_MANAGER_CHAIN_MARK) | (1u << PATCH_MANAGER_CHAIN_HEADS)
      | (1u << PATCH_MANAGER_CHAIN_CLEAR) | (1u << PATCH_MANAGER_CHAIN_SPLICE);
}

/* a lies in one of the n ranges lo[i] .. hi[i], in address order and
 * apart, the arrays at the console's addresses lo and hi */
static int ch_in(const pm_chain_mem_t *m, uint32_t a, uint32_t n,
      uint32_t lo, uint32_t hi)
{
   uint32_t l = 0, h = n;
   if (!n || a < RD(lo) || a >= RD(hi + 4u * (n - 1u)))
      return 0;
   while (h - l > 1u)
   {
      uint32_t mid = (l + h) >> 1;
      if (RD(lo + 4u * mid) <= a)
         l = mid;
      else
         h = mid;
   }
   return a < RD(hi + 4u * l);
}

/* The words of the tables whose link leads into lo .. hi: each listed
 * as its index over all the tables in turn */
static void ch_heads(const pm_chain_mem_t *m, uint32_t req)
{
   uint32_t lo = ARG(1) & CH_ADDR, hi = ARG(2) & CH_ADDR, tabs = ARG(3),
            nt = ARG(4), list = ARG(5), max = ARG(6), n = 0, g = 0,
            whole = 1, t;
   for (t = 0; t < nt && whole; t++)
   {
      uint32_t at = RD(tabs + 8u * t) & CH_ADDR, words = RD(tabs + 8u * t + 4u),
               i;
      for (i = 0; i < words; i++, g++)
         if (NEXT(at + 4u * i) - lo < hi - lo)
         {
            if (n == max)
            {
               whole = 0;
               break;
            }
            WR(list + 4u * n, g);
            n++;
         }
   }
   OUT(7, n);
   OUT(8, whole);
}

/* Where a list's nodes go (MOVE's words 2, 3 and 5 to 11) */
typedef struct ch_into
{
   uint32_t lo, hi, slo, ssz, olo, ohi, starts, bounds, n;
} ch_into_t;

/* The first node's bound and its place in the other list */
typedef struct ch_first
{
   uint32_t bound, cur;
   uint32_t kept;    /* they are there */
   uint32_t walked;  /* they were walked to */
} ch_first_t;

/* The nodes from h that lie in lo .. hi, in the list's order, each put
 * into another list after cur, past that list's nodes that come before
 * it (see patch_manager.h). Returns how many */
static uint32_t ch_put(const pm_chain_mem_t *m, const ch_into_t *in,
      uint32_t h, uint32_t cur, ch_first_t *f)
{
   uint32_t moved = 0, steps = 0, first = 1, d = in->n;
   while (h - in->lo < in->hi - in->lo)
   {
      uint32_t w = RD(h), bound, c;
      while (d && RD(in->starts + 4u * (d - 1u)) > h)
         d--;
      bound = d ? RD(in->bounds + 4u * (d - 1u)) & CH_ADDR : 0;
      if (first && f->kept && f->bound == bound)
      {
         cur = f->cur;
         c   = NEXT(cur);
      }
      else
      {
         for (;;)
         {
            c = NEXT(cur);
            if (c == CH_END || c - in->slo < in->ssz
                  || (c - in->olo < in->ohi - in->olo && c < bound))
               break;
            if (++steps > CH_STEPS)
               return moved;
            cur = c;
         }
         if (first)
         {
            f->bound  = bound;
            f->cur    = cur;
            f->walked = 1;
         }
      }
      first = 0;
      WR(h, (w & 0xFF000000u) | c);
      WR(cur, (RD(cur) & 0xFF000000u) | h);
      cur = h;
      h   = w & CH_ADDR;
      moved++;
   }
   return moved;
}

static void ch_move(const pm_chain_mem_t *m, uint32_t req)
{
   ch_into_t in;
   ch_first_t f;
   uint32_t moved;
   in.lo     = ARG(2) & CH_ADDR;
   in.hi     = ARG(3) & CH_ADDR;
   in.slo    = ARG(5) & CH_ADDR;
   in.ssz    = ARG(6);
   in.olo    = ARG(7) & CH_ADDR;
   in.ohi    = ARG(8) & CH_ADDR;
   in.starts = ARG(9);
   in.bounds = ARG(10);
   in.n      = ARG(11);
   f.bound   = ARG(12);
   f.cur     = ARG(13) & CH_ADDR;
   f.kept    = ARG(14);
   f.walked  = 0;
   OUT(15, 0);
   OUT(16, 0);
   moved = ch_put(m, &in, ARG(1) & CH_ADDR, ARG(4) & CH_ADDR, &f);
   if (f.walked)
   {
      OUT(15, f.bound);
      OUT(16, f.cur);
   }
   OUT(17, moved);
   OUT(18, f.walked);
}

/* The lists of the tables' words that are named, each as ch_move() does
 * one */
static void ch_splice(const pm_chain_mem_t *m, uint32_t req)
{
   const uint32_t list = ARG(1), n = ARG(2), tabs = ARG(3), nt = ARG(4),
         far = ARG(5), keys = ARG(15), kbounds = ARG(16), kcurs = ARG(17),
         key = ARG(18);
   uint32_t moved = 0, i;
   ch_into_t in;
   in.lo     = ARG(6) & CH_ADDR;
   in.hi     = ARG(7) & CH_ADDR;
   in.slo    = ARG(8) & CH_ADDR;
   in.ssz    = ARG(9);
   in.olo    = ARG(10) & CH_ADDR;
   in.ohi    = ARG(11) & CH_ADDR;
   in.starts = ARG(12);
   in.bounds = ARG(13);
   in.n      = ARG(14);
   for (i = 0; i < n && i < CH_STEPS; i++)
   {
      const uint32_t g = RD(list + 4u * i);
      uint32_t w = g, t = 0, a;
      ch_first_t f;
      while (t < nt && w >= RD(tabs + 8u * t + 4u))
      {
         w -= RD(tabs + 8u * t + 4u);
         t++;
      }
      if (t == nt)
         continue;
      a        = RD(tabs + 8u * t) + 4u * w;
      f.bound  = RD(kbounds + 4u * g);
      f.cur    = RD(kcurs + 4u * g) & CH_ADDR;
      f.kept   = RD(keys + 4u * g) == key;
      f.walked = 0;
      moved   += ch_put(m, &in, NEXT(a), (a + far) & CH_ADDR, &f);
      if (f.walked)
      {
         WR(keys + 4u * g, key);
         WR(kbounds + 4u * g, f.bound);
         WR(kcurs + 4u * g, f.cur);
      }
   }
   OUT(19, moved);
}

/* The list from head with every node that lies in one of the ranges
 * taken out: each link changed listed as its address and its new word */
static void ch_drop(const pm_chain_mem_t *m, uint32_t req)
{
   uint32_t q = ARG(1) & CH_ADDR, rn = ARG(2), rlo = ARG(3), rhi = ARG(4),
            edits = ARG(5), max = ARG(6), limit = ARG(7), n = 0, ne = 0,
            lost = 0;
   if (!limit)
      limit = CH_STEPS;
   for (;;)
   {
      uint32_t w = RD(q), x = w & CH_ADDR;
      if (x == CH_END || ++n > limit)
         break;
      if (ch_in(m, x, rn, rlo, rhi))
      {
         uint32_t k = 0;
         while (ch_in(m, x, rn, rlo, rhi) && ++k <= limit)
            x = NEXT(x);
         w = (w & 0xFF000000u) | x;
         WR(q, w);
         if (ne < max)
         {
            WR(edits + 8u * ne, q);
            WR(edits + 8u * ne + 4u, w);
            ne++;
         }
         else
            lost++;
         if (x == CH_END)
            break;
      }
      q = x;
   }
   OUT(8, n);
   OUT(9, ne);
   OUT(10, lost);
}

/* The list from head's nodes: those in lo .. hi as bits of a map (bit i
 * the word lo + 4 * i), those elsewhere listed; nodes in one of the
 * ranges, and outside lo .. hi those in either of two spans, neither */
static void ch_mark(const pm_chain_mem_t *m, uint32_t req)
{
   uint32_t q = ARG(1) & CH_ADDR, lo = ARG(2) & CH_ADDR, hi = ARG(3) & CH_ADDR,
            map = ARG(4), words = ARG(5), rn = ARG(6), rlo = ARG(7),
            rhi = ARG(8), s1 = ARG(9) & CH_ADDR, s1n = ARG(10),
            s2 = ARG(11) & CH_ADDR, s2n = ARG(12), list = ARG(13),
            max = ARG(14), limit = ARG(15), n = 0, nl = 0, i;
   if (!limit)
      limit = CH_STEPS;
   for (i = 0; i < words; i++)
      WR(map + 4u * i, 0);
   for (;;)
   {
      uint32_t x = NEXT(q);
      if (x == CH_END || ++n > limit)
         break;
      if (x - lo < hi - lo && !ch_in(m, x, rn, rlo, rhi))
      {
         uint32_t b = (x - lo) >> 2;
         if ((b >> 5) < words)
            WR(map + 4u * (b >> 5), RD(map + 4u * (b >> 5)) | (1u << (b & 31u)));
      }
      else if (x - s1 >= s1n && x - s2 >= s2n && !ch_in(m, x, rn, rlo, rhi)
            && nl < max)
      {
         WR(list + 4u * nl, x);
         nl++;
      }
      q = x;
   }
   OUT(16, nl);
   OUT(17, n);
}

/* A table as it is before anything is put into it */
static void ch_clear(const pm_chain_mem_t *m, uint32_t req)
{
   uint32_t at = ARG(1), n = ARG(2), back = ARG(3), i;
   if (!n || n > CH_STEPS)
      return;
   for (i = back ? 1 : 0; i < (back ? n : n - 1); i++)
   {
      uint32_t a = at + 4u * i;
      WR(a, (RD(a) & 0xFF000000u) | ((back ? a - 4u : a + 4u) & CH_ADDR));
   }
}

uint32_t pm_chain_run(const pm_chain_mem_t *m, uint32_t req)
{
   uint32_t op = ARG(0);
   switch (op)
   {
      case PATCH_MANAGER_CHAIN_MOVE:  ch_move(m, req);  break;
      case PATCH_MANAGER_CHAIN_DROP:  ch_drop(m, req);  break;
      case PATCH_MANAGER_CHAIN_MARK:  ch_mark(m, req);  break;
      case PATCH_MANAGER_CHAIN_HEADS: ch_heads(m, req); break;
      case PATCH_MANAGER_CHAIN_CLEAR: ch_clear(m, req); break;
      case PATCH_MANAGER_CHAIN_SPLICE: ch_splice(m, req); break;
      default: return 0;
   }
   return op;
}
