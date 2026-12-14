/* The addresses of the console's kernel in the game's executable, which a
 * PAL disc has 0x134 bytes lower than an NTSC-U one (every function and
 * variable from libgpu on: the build is made once for each, MG_PAL set for
 * the PAL one). The modules' own addresses are each file's */
#ifdef MG_PAL
#define MG_K(a) ((a) - 0x134u)
#else
#define MG_K(a) (a)
#endif
