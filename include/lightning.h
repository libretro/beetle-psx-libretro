#if defined(__SWITCH__) || defined(SWITCH_HOST_TEST)
/* The code is always put in the buffer it is given, and is written at another
 * address than the one it runs at: jit_set_code_write() */
#undef HAVE_MMAP
#define HAVE_MMAP 0
#define JIT_CODE_WRITE 1
#else
#define HAVE_MMAP 1
#endif

#include <lightning-actual.h>
