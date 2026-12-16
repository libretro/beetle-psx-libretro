/* The addresses of the console's kernel in the game's executable, which a
 * PAL disc has 0x134 bytes lower than an NTSC-U one (every function and
 * variable from libgpu on: the build is made once for each, MG_PAL set for
 * the PAL one). The modules' own addresses are each file's */
#if defined(MG_PAL)
#define MG_K(a) ((a) - 0x134u)
#elif defined(MG_JP)
/* the original Japanese release (SLPS-00700, the modules on disc 2): the
 * kernel's VSync 0x250 bytes lower, its graphics library 0x260, its data
 * (from 0x80050000 on) 0x238 */
#define MG_K(a) ((a) < 0x8003d000u ? (a) - 0x250u : (a) < 0x80050000u \
      ? (a) - 0x260u : (a) - 0x238u)
#elif defined(MG_INT)
/* the International release (SLPS-01057): the kernel's code 0x1C8 bytes
 * lower, its data (from 0x80050000 on) 0x1B0 */
#define MG_K(a) ((a) < 0x80050000u ? (a) - 0x1c8u : (a) - 0x1b0u)
#else
#define MG_K(a) (a)
#endif
