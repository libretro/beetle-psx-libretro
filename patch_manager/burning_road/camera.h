/* Burning Road, FPS Unlock: the view between two ticks, without the
 * steps the game's whole numbers leave in it.
 *
 * The game aims its view at a point ahead of the view's car from a
 * place behind it, both turned with the car's own angles. Those angles
 * come from whole heights under the wheels over a short wheelbase, so
 * on a slope the car's pitch holds for three or four ticks and then
 * moves 3 to 5 of a turn's 4096 in one, and the view's angles and its
 * place behind the car move with it: still, a step, still. At 30
 * pictures a second that is the game's look; between ticks, where
 * everything else moves evenly, it is what stands out.
 *
 * br_camera_track_step follows each of six numbers (the view's three
 * angles and its place from its car) at the speed it has had over the
 * last BR_CAMERA_WINDOW ticks, never further from the game's own number
 * than a band the size of those steps: where the number is still, or
 * moves evenly, so does what follows it, and where it truly turns, what
 * follows it is no later than the band is wide. br_camera_tilt_step
 * does the same for a car's own pitch and roll.
 *
 * The band narrows as the number moves faster, to nothing at
 * BR_CAMERA_FAST a tick: there a tick's step is many of the game's
 * whole numbers, so there is no step of a whole number to take out, and
 * what follows it is the game's own. Kept as wide in a turn, the view's
 * yaw ran the whole band behind the game's while the car turned (25 of
 * 4096 a tick) and the whole band past it when it stopped.
 *
 * br_camera_matrix makes the view's matrix from angles in 256ths of the
 * game's, as the game's routine at USA 0x8001d590 makes it from whole
 * ones: about Z by the roll, times about X by the pitch, times about Y
 * by the yaw.
 *
 * Plain C89 with no memory of its own: fps.c has it in the guest's
 * code, tools/patch_manager/br_camera_test.c on the host. */
#ifndef BR_CAMERA_H
#define BR_CAMERA_H

#define BR_CAMERA_SIGNALS  6   /* pitch, yaw, roll; the place's x, y, z */
#define BR_CAMERA_WINDOW   4   /* ticks the speed is taken over */
#define BR_CAMERA_BAND_ANG 4   /* of 4096 a turn */
#define BR_CAMERA_BAND_POS 8   /* of the game's lengths */
#define BR_CAMERA_FAST     16  /* a tick, where the band is gone */
/* a turn in 256ths of the game's 4096 */
#define BR_CAMERA_TURN_Q8  0x100000

/* One number followed: the game's own for the last ticks ([0] a tick
 * ago) and what follows it, in 256ths */
struct br_camera_follow
{
   int br_camera_past[BR_CAMERA_WINDOW];
   int br_camera_est_q8;
};

/* begins at the game's number */
static void br_camera_follow_begin(struct br_camera_follow *f, int x)
{
   unsigned k;
   for (k = 0; k < BR_CAMERA_WINDOW; k++)
      f->br_camera_past[k] = x;
   f->br_camera_est_q8 = x * 256;
}

/* a tick on: the game's number now (an angle goes on past 4095 and
 * below 0, not round), the band it is kept within, and whether the
 * window's ticks have all been since it began */
static void br_camera_follow_step(struct br_camera_follow *f, int x,
      int band, int full)
{
   unsigned k;
   int now  = x * 256;
   int est  = f->br_camera_est_q8;
   int wide = band * 256;
   /* its speed over the window, and an eighth of the way back to the
    * game's own, so that it does not rest to one side of it */
   if (full)
   {
      int moved = x - f->br_camera_past[BR_CAMERA_WINDOW - 1];
      est += (moved * 256) / BR_CAMERA_WINDOW;
      if (moved < 0)
         moved = -moved;
      wide -= (moved * 256 * band) / (BR_CAMERA_WINDOW * BR_CAMERA_FAST);
      if (wide < 0)
         wide = 0;
   }
   est += (now - est) / 8;
   if (est > now + wide)
      est = now + wide;
   if (est < now - wide)
      est = now - wide;
   f->br_camera_est_q8 = est;
   for (k = BR_CAMERA_WINDOW - 1; k > 0; k--)
      f->br_camera_past[k] = f->br_camera_past[k - 1];
   f->br_camera_past[0] = x;
}

/* The view's six */
struct br_camera_track
{
   struct br_camera_follow br_camera_of[BR_CAMERA_SIGNALS];
   unsigned br_camera_ticks;   /* stepped since it was begun, at most the window */
};

/* begins at the game's numbers */
static void br_camera_track_begin(struct br_camera_track *t, const int *x)
{
   unsigned i;
   for (i = 0; i < BR_CAMERA_SIGNALS; i++)
      br_camera_follow_begin(&t->br_camera_of[i], x[i]);
   t->br_camera_ticks = 0;
}

/* a tick on */
static void br_camera_track_step(struct br_camera_track *t, const int *x)
{
   unsigned i;
   int full = t->br_camera_ticks + 1 >= BR_CAMERA_WINDOW;
   for (i = 0; i < BR_CAMERA_SIGNALS; i++)
      br_camera_follow_step(&t->br_camera_of[i], x[i],
            i < 3 ? BR_CAMERA_BAND_ANG : BR_CAMERA_BAND_POS, full);
   if (t->br_camera_ticks < BR_CAMERA_WINDOW)
      t->br_camera_ticks++;
}

/* A car's pitch and roll, which step as the view's do (and are why it
 * does): followed the same way, to the whole angles its model is drawn
 * from */
struct br_camera_tilt
{
   struct br_camera_follow br_camera_of[2];
   unsigned br_camera_ticks;
};

static void br_camera_tilt_begin(struct br_camera_tilt *t, int pitch, int roll)
{
   br_camera_follow_begin(&t->br_camera_of[0], pitch);
   br_camera_follow_begin(&t->br_camera_of[1], roll);
   t->br_camera_ticks = 0;
}

static void br_camera_tilt_step(struct br_camera_tilt *t, int pitch, int roll)
{
   int full = t->br_camera_ticks + 1 >= BR_CAMERA_WINDOW;
   br_camera_follow_step(&t->br_camera_of[0], pitch, BR_CAMERA_BAND_ANG, full);
   br_camera_follow_step(&t->br_camera_of[1], roll, BR_CAMERA_BAND_ANG, full);
   if (t->br_camera_ticks < BR_CAMERA_WINDOW)
      t->br_camera_ticks++;
}

/* sine and cosine of an angle in BR_CAMERA_TURN_Q8ths of a turn, in
 * 32768ths: by the octant, from the series to x^7 and x^6 */
static void br_camera_sin_cos(unsigned angle, int *sine, int *cosine)
{
   unsigned octant = (angle >> 17) & 7u, part = angle & 0x1ffffu;
   unsigned x, x2, p, q;
   int s, c;
   if (octant & 1u)
      part = 0x20000u - part;
   /* pi / 4 is 25736 of 32768 */
   x  = (part * 25736u) >> 17;
   x2 = (x * x) >> 15;
   p  = 32768u - ((x2 * 780u) >> 15);
   p  = 32768u - ((((x2 * p) >> 15) * 1638u) >> 15);
   p  = 32768u - ((((x2 * p) >> 15) * 5461u) >> 15);
   q  = 32768u - ((x2 * 1092u) >> 15);
   q  = 32768u - ((((x2 * q) >> 15) * 2731u) >> 15);
   q  = 32768u - (((x2 * q) >> 15) >> 1);
   s  = (int)((x * p) >> 15);
   c  = (int)q;
   switch (octant)
   {
      case 0: *sine =  s; *cosine =  c; break;
      case 1: *sine =  c; *cosine =  s; break;
      case 2: *sine =  c; *cosine = -s; break;
      case 3: *sine =  s; *cosine = -c; break;
      case 4: *sine = -s; *cosine = -c; break;
      case 5: *sine = -c; *cosine = -s; break;
      case 6: *sine = -c; *cosine =  s; break;
      default: *sine = -s; *cosine =  c; break;
   }
}

/* a product of two 32768ths, in 32768ths */
static int br_camera_mul(int a, int b)
{
   return (a * b) / 32768;
}

/* The view's matrix (nine 4096ths, by rows) from its pitch, yaw and
 * roll in BR_CAMERA_TURN_Q8ths of a turn */
static void br_camera_matrix(const unsigned *angle, short *matrix)
{
   int sa, ca, sb, cb, sc, cc, row0[3], row1[3], row2[3];
   unsigned i;
   br_camera_sin_cos(angle[0], &sa, &ca);
   br_camera_sin_cos(angle[1], &sb, &cb);
   br_camera_sin_cos(angle[2], &sc, &cc);
   /* about X by the pitch, times about Y by the yaw */
   row0[0] = cb;
   row0[1] = 0;
   row0[2] = sb;
   row1[0] = br_camera_mul(sa, sb);
   row1[1] = ca;
   row1[2] = -br_camera_mul(sa, cb);
   row2[0] = -br_camera_mul(ca, sb);
   row2[1] = sa;
   row2[2] = br_camera_mul(ca, cb);
   /* about Z by the roll, times that; to 4096ths, to the nearest */
   for (i = 0; i < 3; i++)
   {
      int top = br_camera_mul(cc, row0[i]) - br_camera_mul(sc, row1[i]);
      int mid = br_camera_mul(sc, row0[i]) + br_camera_mul(cc, row1[i]);
      matrix[i]     = (short)((top + 32772) / 8 - 4096);
      matrix[3 + i] = (short)((mid + 32772) / 8 - 4096);
      matrix[6 + i] = (short)((row2[i] + 32772) / 8 - 4096);
   }
}

#endif
