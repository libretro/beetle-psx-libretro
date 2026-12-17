/* End-to-end check of the VCD decode path.
 *
 * Wraps a real MPEG-1 program stream in Mode 2 Form 2 sectors exactly as a
 * Video CD carries it, pushes them through VCD_FeedSector, and verifies that
 * pictures and audio come back out. This exercises the seam the unit tests
 * for rmpeg1_ps / rmpeg1_video / rmp3 do not: the sector tap, the subheader
 * filtering, the packet routing, and the colour conversion.
 *
 * The stream is played twice, the second time with each sector's buffer
 * overwritten as soon as VCD_FeedSector returns, as the drive's buffer is
 * reused: the video is decoded where it lies in the sector, so the two
 * give the same pictures: those of the stream's video decoded on its own,
 * each converted as BT.601 limited range to XRGB8888 the way vcd.c does.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../mednafen/psx/vcd.h"
#include <formats/rmpeg1_ps.h>
#include <formats/rmpeg1_video.h>

/* vcd.c reaches CDIF only from VCD_ProbeDisc, which this test does not call. */
struct CDIF;
int CDIF_ReadSector(struct CDIF *c, uint8_t *b, uint32_t l, uint32_t n)
{ (void)c; (void)b; (void)l; (void)n; return 0; }

/* The core's pixel format is XRGB8888: the X byte of every pixel is zero,
 * which a picture in any 16-bit format read back this way is not */
static int check_xrgb(const uint8_t *fb, unsigned w, unsigned h, size_t pitch)
{
   unsigned x, y;
   if (pitch < (size_t)w * 4)
   {
      printf("pitch %zu is short of %u XRGB8888 pixels\n", pitch, w);
      return 0;
   }
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
         if (((const uint32_t *)(fb + y * pitch))[x] >> 24)
         {
            printf("pixel %u,%u is not XRGB8888\n", x, y);
            return 0;
         }
   return 1;
}

/* Takes the audio where it lies in the ring, as retro_run does */
static size_t drain_audio(void)
{
   size_t total = 0, n;
   unsigned spans;
   for (spans = 0; spans < 2 && VCD_PeekAudio(&n); spans++)
   {
      total += n;
      VCD_ConsumeAudio(n);
   }
   return total;
}

/* FNV-1a over a picture's rows */
static uint64_t picture_hash(uint64_t h, const uint8_t *fb, unsigned w,
      unsigned rows, size_t pitch)
{
   unsigned x, y;
   for (y = 0; y < rows; y++)
      for (x = 0; x < w * 4; x++)
      {
         h ^= fb[(size_t)y * pitch + x];
         h *= 1099511628211ULL;
      }
   return h;
}

static int clamp255(int v)
{
   return v < 0 ? 0 : v > 255 ? 255 : v;
}

/* A decoded picture as the player converts it: BT.601 limited range,
 * chroma sited by halving, 10 fractional bits */
static uint64_t reference_hash(uint64_t h, const rmpeg1_video_frame_t *fr,
      uint8_t *row)
{
   unsigned x, y;
   for (y = 0; y < fr->height; y++)
   {
      for (x = 0; x < fr->width; x++)
      {
         int yy = ((int)fr->y[(size_t)y * fr->y_stride + x] - 16) * 1192;
         int u  = (int)fr->cb[(size_t)(y >> 1) * fr->c_stride + (x >> 1)] - 128;
         int v  = (int)fr->cr[(size_t)(y >> 1) * fr->c_stride + (x >> 1)] - 128;
         uint32_t px = ((uint32_t)clamp255((yy + 1634 * v) >> 10) << 16)
                     | ((uint32_t)clamp255((yy - 400 * u - 833 * v) >> 10) << 8)
                     |  (uint32_t)clamp255((yy + 2066 * u) >> 10);
         memcpy(row + (size_t)x * 4, &px, 4);
      }
      h = picture_hash(h, row, fr->width, 1, (size_t)fr->width * 4);
   }
   return h;
}

/* The pictures the stream's video gives decoded on its own, written in a
 * sector's payload at a time, with nothing said of its end, as the player
 * is fed; *hash over them as the player converts them */
static unsigned stream_pictures(const uint8_t *mpg, size_t len, uint64_t *hash)
{
   static uint8_t       row[720 * 4];
   rmpeg1_ps_t         *ps  = rmpeg1_ps_init(0);
   rmpeg1_video_t      *vid = rmpeg1_video_init();
   rmpeg1_ps_packet_t   pkt;
   rmpeg1_video_frame_t fr;
   size_t               off = 0;
   unsigned             n   = 0;

   /* With holds, as the player's decoder has, so what a corrupt slice
    * leaves is filled the same */
   if (vid)
      rmpeg1_video_set_holds(vid, 1);
   while (ps && vid && off < len)
   {
      size_t k = len - off < VCD_FORM2_PAYLOAD ? len - off : VCD_FORM2_PAYLOAD;
      off += rmpeg1_ps_write(ps, mpg + off, k);
      while (rmpeg1_ps_next(ps, &pkt))
      {
         size_t at = 0;
         if (pkt.type != RMPEG1_PS_VIDEO)
            continue;
         while (at < pkt.size)
         {
            size_t w = rmpeg1_video_write(vid, pkt.data + at, pkt.size - at);
            at += w;
            while (rmpeg1_video_decode(vid, &fr))
            {
               *hash = reference_hash(*hash, &fr, row);
               n++;
            }
            if (!w)
               break;
         }
      }
   }
   while (vid && rmpeg1_video_decode(vid, &fr))
   {
      *hash = reference_hash(*hash, &fr, row);
      n++;
   }
   rmpeg1_video_free(vid);
   rmpeg1_ps_free(ps);
   return n;
}

typedef struct
{
   unsigned    sectors, frames, lent;
   size_t      audio_frames;
   uint64_t    hash;
   /* the last picture, wherever it was converted */
   const void *fb;
   unsigned    w, h;
   size_t      pitch;
} play_result;

/* Feeds the stream a sector at a time, every other picture converted
 * straight into a frontend buffer the way retro_run lends one, the rest
 * through the core's copy. Every fifth is left pending through six more
 * sectors with no frame run, as while the display is held: it has to
 * outlast their decoding, and the pictures they finish queue and then
 * wait in the decoder */
static int play(const uint8_t *mpg, size_t len, int scribble,
      uint8_t *frontend_fb, play_result *r)
{
   size_t off = 0;
   int    draining = 0, guard = 0, deferred = 0;

   memset(r, 0, sizeof(*r));
   r->hash = 1469598103934665603ULL;

   VCD_Init();
   VCD_SetMode(VCD_MODE_HLE);
   VCD_SetAVSwitch(true);          /* arms the decoder and sets PLAY */

   for (;;)
   {
      unsigned pw, ph;

      if (off < len)
      {
         uint8_t sec[2352];
         size_t  n = len - off;

         if (n > VCD_FORM2_PAYLOAD) n = VCD_FORM2_PAYLOAD;

         memset(sec, 0, sizeof(sec));
         /* 12 sync + 4 header + 8 subheader, then payload at offset 24.
          * Submode bit5 = Form 2, bit1 = video, bit2 = real-time. */
         sec[16 + 2] = 0x20 | 0x02 | 0x04;
         sec[16 + 6] = sec[16 + 2];   /* subheader is duplicated */
         memcpy(sec + 24, mpg + off, n);

         VCD_FeedSector(sec, 150 + r->sectors);
         if (scribble)
            memset(sec, 0xA5, sizeof(sec));
         r->sectors++;
         off += n;
      }
      else
         draining = 1;

      if (deferred && (--deferred == 0 || draining))
      {
         r->fb = VCD_GetVideo(&r->w, &r->h, &r->pitch);
         if (r->fb)
            r->hash = picture_hash(r->hash, (const uint8_t *)r->fb,
                  r->w, r->h, r->pitch);
         deferred = 0;
      }
      if (deferred)
         continue;

      if (VCD_RunFrame() && VCD_PendingVideo(&pw, &ph))
      {
         r->frames++;
         if (!(r->frames % 5))
            deferred = 7;
         else if (r->frames & 1)
         {
            VCD_ConvertVideo(frontend_fb, (size_t)pw * 4);
            if (!check_xrgb(frontend_fb, pw, ph, (size_t)pw * 4))
               return 0;
            r->fb    = frontend_fb;
            r->w     = pw;
            r->h     = ph;
            r->pitch = (size_t)pw * 4;
            r->lent++;
         }
         else
            r->fb = VCD_GetVideo(&r->w, &r->h, &r->pitch);
         if (r->fb && !deferred)
            r->hash = picture_hash(r->hash, (const uint8_t *)r->fb,
                  r->w, r->h, r->pitch);
      }
      else if (draining && !deferred && guard++ > 64)
         break;
      r->audio_frames += drain_audio();
   }
   return 1;
}

int main(int argc, char **argv)
{
   FILE       *f;
   long        len;
   uint8_t    *mpg;
   uint8_t    *frontend_fb;
   play_result r, s;
   int         ok;
   unsigned    want;
   uint64_t    want_hash = 1469598103934665603ULL;

   if (argc < 2) { fprintf(stderr, "usage: %s file.mpg\n", argv[0]); return 2; }
   f = fopen(argv[1], "rb");
   if (!f) { perror("open"); return 2; }
   fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
   mpg = (uint8_t *)malloc(len);
   if (fread(mpg, 1, len, f) != (size_t)len) return 2;
   fclose(f);

   frontend_fb = (uint8_t *)malloc(720 * 576 * 4);

   want = stream_pictures(mpg, (size_t)len, &want_hash);
   ok   = play(mpg, (size_t)len, 0, frontend_fb, &r);

   printf("sectors fed   : %u\n", r.sectors);
   printf("pictures out  : %u of the stream's %u, %s\n", r.frames, want,
         r.hash == want_hash ? "each the stream's" : "NOT the stream's");
   if (r.frames != want || r.hash != want_hash)
      ok = 0;
   printf("audio frames  : %zu  (%u Hz)\n", r.audio_frames, VCD_GetSampleRate());
   printf("frame rate    : %.4f\n", VCD_GetFrameRate());
   printf("last picture  : %ux%u pitch %zu %s\n", r.w, r.h, r.pitch,
          r.fb ? "present" : "MISSING");

   /* A decoded picture must not be uniformly one value: that is what an
    * all-black or all-grey frame looks like when the pipeline runs but
    * decodes nothing. */
   if (ok && r.fb && r.w && r.h)
   {
      const uint32_t *px = (const uint32_t *)r.fb;
      size_t stride32 = r.pitch / 4, x, y;
      uint32_t first = px[0];
      int varied = 0;
      if (!check_xrgb((const uint8_t *)r.fb, r.w, r.h, r.pitch))
         ok = 0;
      for (y = 0; y < r.h && !varied; y++)
         for (x = 0; x < r.w; x++)
            if (px[y * stride32 + x] != first) { varied = 1; break; }
      printf("picture varied: %s\n", varied ? "yes" : "NO (uniform)");
      if (!varied)
         ok = 0;
   }
   printf("lent pictures : %u\n", r.lent);
   VCD_Kill();

   /* The same again with the sector buffers overwritten after feeding */
   if (ok)
   {
      ok = play(mpg, (size_t)len, 1, frontend_fb, &s);
      printf("sector reused : %u pictures, %s\n", s.frames,
            s.frames == r.frames && s.hash == r.hash ? "the same" : "DIFFERENT");
      if (s.frames != r.frames || s.hash != r.hash)
         ok = 0;
      VCD_Kill();
   }

   free(mpg);
   free(frontend_fb);
   if (!ok || !r.fb || r.frames < 10 || r.audio_frames < 10000 || !r.lent)
   {
      printf("RESULT: FAIL\n");
      return 1;
   }
   printf("RESULT: PASS\n");
   return 0;
}
