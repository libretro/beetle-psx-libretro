/* Burning Road's view between ticks (patch_manager/burning_road/
 * camera.h), on the host: what fps.c relies on.
 *
 * - The sine and cosine are right to a third of a 4096th.
 * - The matrix is a turn (its rows of length 1 and square to each
 *   other, to 3 of 4096), and for the game's whole angles it is the
 *   game's own to fewer than BR_CAMERA_NEAR (16) of 4096: three views
 *   read out of a race, the game's matrix beside its angles.
 * - What follows a number that stands still stands still on it; one
 *   that moves evenly, or in the steps the game's whole numbers leave
 *   (still for four ticks, then four at once), is followed evenly and
 *   never by more than the band away; and after a leap it is back
 *   within the band at once.
 *
 * Plain C89: cc -std=c89 -I. tools/patch_manager/br_camera_test.c -lm */
#include <stdio.h>
#include <math.h>

#include "patch_manager/burning_road/camera.h"

static int br_camera_test_failures;

static void br_camera_check(int ok, const char *what)
{
   if (!ok)
   {
      printf("FAIL: %s\n", what);
      br_camera_test_failures++;
   }
}

int main(void)
{
   /* pitch, yaw, roll and the game's matrix for them (USA, a race) */
   static const short seen[3][12] = {
      {130, 3056, 4078, -116, 104, -4093, -808, 4012, 124, 4013, 811, -93},
      {111, 3191, 4073, 720, 135, -4029, -707, 4033, 8, 3968, 694, 733},
      {124, 3067, 4071, -54, 148, -4093, -773, 4018, 154, 4021, 774, -25}
   };
   const double pi = 3.14159265358979323846;
   double worst = 0.0;
   unsigned a, i, k;
   int ok;

   for (a = 0; a < BR_CAMERA_TURN_Q8; a += 37)
   {
      double t = a * 2.0 * pi / BR_CAMERA_TURN_Q8, e;
      int s, c;
      br_camera_sin_cos(a, &s, &c);
      e = fabs(s / 32768.0 - sin(t));
      if (e > worst)
         worst = e;
      e = fabs(c / 32768.0 - cos(t));
      if (e > worst)
         worst = e;
   }
   br_camera_check(worst < 1.0 / 12288.0, "sine and cosine to a third of a 4096th");

   ok = 1;
   for (a = 0; a < 4096u * 256u; a += 9973u)
   {
      unsigned angle[3];
      short m[9];
      angle[0] = a;
      angle[1] = (a * 7u + 12345u) & (BR_CAMERA_TURN_Q8 - 1u);
      angle[2] = (a * 3u + 999u) & (BR_CAMERA_TURN_Q8 - 1u);
      br_camera_matrix(angle, m);
      for (i = 0; i < 3; i++)
         for (k = i; k < 3; k++)
         {
            int dot = (m[3 * i] * m[3 * k] + m[3 * i + 1] * m[3 * k + 1]
                  + m[3 * i + 2] * m[3 * k + 2]) / 4096;
            int want = i == k ? 4096 : 0;
            if (dot - want > 3 || dot - want < -3)
               ok = 0;
         }
   }
   br_camera_check(ok, "the matrix is a turn");

   ok = 1;
   for (i = 0; i < 3; i++)
   {
      unsigned angle[3];
      short m[9];
      for (k = 0; k < 3; k++)
         angle[k] = (unsigned)seen[i][k] << 8;
      br_camera_matrix(angle, m);
      for (k = 0; k < 9; k++)
      {
         int e = m[k] - seen[i][3 + k];
         if (e > 15 || e < -15)
            ok = 0;
      }
   }
   br_camera_check(ok, "the game's matrix for the game's angles");

   {
      struct br_camera_track t;
      int x[BR_CAMERA_SIGNALS], tick, least = 1 << 30, most = -(1 << 30);
      int still = 1, within = 1, last;
      for (i = 0; i < BR_CAMERA_SIGNALS; i++)
         x[i] = 100;
      br_camera_track_begin(&t, x);
      for (tick = 0; tick < 40; tick++)
      {
         br_camera_track_step(&t, x);
         for (i = 0; i < BR_CAMERA_SIGNALS; i++)
            if (t.br_camera_of[i].br_camera_est_q8 != 100 * 256)
               still = 0;
      }
      br_camera_check(still, "a still number is followed still");
      /* the game's steps: still for four ticks, then four at once */
      last = t.br_camera_of[0].br_camera_est_q8;
      for (tick = 0; tick < 200; tick++)
      {
         int now, step;
         for (i = 0; i < BR_CAMERA_SIGNALS; i++)
            x[i] = 100 + 4 * (tick / 4);
         br_camera_track_step(&t, x);
         now  = t.br_camera_of[0].br_camera_est_q8;
         step = now - last;
         last = now;
         if (now - x[0] * 256 > BR_CAMERA_BAND_ANG * 256
               || now - x[0] * 256 < -BR_CAMERA_BAND_ANG * 256)
            within = 0;
         if (tick >= 40)
         {
            if (step < least)
               least = step;
            if (step > most)
               most = step;
         }
      }
      br_camera_check(within, "never further from the game's than the band");
      /* a tick's share of the step is 256: each tick between a half and
       * one and a half of it, where the game's own is 0 or 1024 */
      br_camera_check(least >= 128 && most <= 384, "steps are followed evenly");
      for (i = 0; i < BR_CAMERA_SIGNALS; i++)
         x[i] += 1000;
      br_camera_track_step(&t, x);
      br_camera_check(t.br_camera_of[0].br_camera_est_q8 >= (x[0] - BR_CAMERA_BAND_ANG) * 256
            && t.br_camera_of[3].br_camera_est_q8 >= (x[3] - BR_CAMERA_BAND_POS) * 256,
            "within the band at once after a leap");
   }

   {
      /* a turn: into it at 3 more a tick to 24 a tick, held, and out of
       * it the same way. Where it is fast what follows it is the game's
       * own, and it is never further from it than the band */
      struct br_camera_track t;
      int x[BR_CAMERA_SIGNALS], tick, speed = 0, yaw = 3000, within = 1, held = 1;
      for (i = 0; i < BR_CAMERA_SIGNALS; i++)
         x[i] = yaw;
      br_camera_track_begin(&t, x);
      for (tick = 0; tick < 60; tick++)
      {
         int e;
         if (tick >= 4 && tick < 12)
            speed += 3;
         if (tick >= 36 && tick < 44)
            speed -= 3;
         yaw += speed;
         for (i = 0; i < BR_CAMERA_SIGNALS; i++)
            x[i] = yaw;
         br_camera_track_step(&t, x);
         e = t.br_camera_of[1].br_camera_est_q8 - yaw * 256;
         if (e > BR_CAMERA_BAND_ANG * 256 || e < -BR_CAMERA_BAND_ANG * 256)
            within = 0;
         if (tick >= 16 && tick < 36 && e != 0)
            held = 0;
      }
      br_camera_check(within, "a turn is never further from the game's than the band");
      br_camera_check(held, "a fast turn is the game's own");
   }

   {
      /* a car's tilt: the same steps, followed evenly */
      struct br_camera_tilt tilt;
      int tick, last, least = 1 << 30, most = -(1 << 30);
      br_camera_tilt_begin(&tilt, 20, -7);
      last = tilt.br_camera_of[0].br_camera_est_q8;
      for (tick = 0; tick < 200; tick++)
      {
         int step;
         br_camera_tilt_step(&tilt, 20 + 4 * (tick / 4), -7);
         step = tilt.br_camera_of[0].br_camera_est_q8 - last;
         last = tilt.br_camera_of[0].br_camera_est_q8;
         if (tick >= 40)
         {
            if (step < least)
               least = step;
            if (step > most)
               most = step;
         }
      }
      br_camera_check(least >= 128 && most <= 384
            && tilt.br_camera_of[1].br_camera_est_q8 == -7 * 256,
            "a car's tilt is followed as the view is");
   }

   if (br_camera_test_failures)
   {
      printf("br_camera_test: %d FAILED\n", br_camera_test_failures);
      return 1;
   }
   printf("br_camera_test: ok\n");
   return 0;
}
