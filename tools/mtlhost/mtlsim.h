/* mtlsim.h: a stand-in for Metal and the Objective-C runtime, for
 * tools/mtlhost.
 *
 * There is no Mac here. mtlsim.c takes the messages rhi/rhi_lib_metal.c
 * sends, holds them to what Metal asks of its caller - who owns an object
 * and for how long, what a pass, a pipeline state and a draw have to agree
 * on, what has to be bound and of which kind, what a copy may span - and
 * does what comes of them in software, by running the shaders:
 * air_native.py turns the AIR in rhi/shaders_metal, the very bytes the
 * core hands to newLibraryWithData:, into this machine's code. Whether
 * Apple's Metal takes that AIR only shows on a Mac.
 *
 * Command buffers run in the order they were committed, as late as the
 * frontend says or somebody waits: what one reads is read when it runs.
 * Metal 1.1's rules: a texture is not an input and an output of the same
 * draw or dispatch, and a pass ends before what it drew is read. x86-64
 * only.
 */
#ifndef MTLSIM_H
#define MTLSIM_H

#include <stddef.h>
#include <objc/runtime.h>

id MTLCreateSystemDefaultDevice(void);

/* a rule was broken: said once, counted, and the run fails */
void mtlsim_error(const char *fmt, ...);
extern unsigned mtlsim_errors;
/* the GPU gets to all but the newest `lag` command buffers */
void mtlsim_advance(id queue, unsigned lag);
/* objects made and not yet let go of, by anyone */
unsigned mtlsim_alive(void);
/* times a command buffer was waited for; passes, draws and dispatches run;
 * pipeline states made */
extern unsigned mtlsim_waits, mtlsim_passes, mtlsim_draws, mtlsim_dispatches, mtlsim_pipelines;
/* an old system: macOS 10.11, with Metal 1.1 */
extern int mtlsim_old;
/* A texture's first level as four floats a texel, by the rows; the queue
 * has to have been advanced */
int mtlsim_texture_size(id texture, unsigned *w, unsigned *h, unsigned *format);
void mtlsim_texture_row(id texture, unsigned y, float *rgba);
/* what a frame handed over has to be: 1 when it is */
int mtlsim_shown_ok(id texture);

/* --- what air_native.py makes of the shaders (air_native.c) ------------ */
enum
{
   MTLSIM_VERTEX_INPUT = 1,  /* index: its location; comps; uint */
   MTLSIM_VARYING,           /* index: flat; comps; uint; name */
   MTLSIM_POSITION,
   MTLSIM_VERTEX_ID,
   MTLSIM_SAMPLE_ID,
   MTLSIM_THREADGROUP_POSITION_IN_GRID,
   MTLSIM_THREAD_POSITION_IN_THREADGROUP,
   MTLSIM_THREAD_POSITION_IN_GRID,
   MTLSIM_THREAD_INDEX_IN_THREADGROUP,
   MTLSIM_BUFFER,            /* index; comps: it is a constant one; uint: it is written */
   MTLSIM_TEXTURE,           /* index; comps: 0 2D, 1 multisampled, 2 3D; uint; written */
   MTLSIM_SAMPLER,           /* index */
   MTLSIM_TARGET             /* index; comps; uint */
};

typedef struct mtlsim_arg
{
   int kind, index, comps, uint, written;
   const char *name;
} mtlsim_arg_t;

typedef struct mtlsim_function
{
   const char *module, *name;
   int stage;                       /* 0 vertex, 1 fragment, 2 kernel */
   /* the library it is in, as the core carries it */
   unsigned lib_size, lib_hash;
   /* values 16 bytes apart, the resources' pointers, the results 16
    * bytes apart */
   void (*run)(const float *in, void *const *res, float *out);
   const mtlsim_arg_t *args, *outs;
   unsigned num_args, num_outs;
   int barrier;                     /* the threads of a group wait for each other */
} mtlsim_function_t;

extern const mtlsim_function_t mtlsim_functions[];
extern const unsigned mtlsim_num_functions;

/* called by the shaders */
void mtlsim_sample(const void *texture, const void *sampler, float u, float v, float w,
      int ox, int oy, int oz, int has_level, float level, void *out);
void mtlsim_read(const void *texture, int x, int y, int z, int level, int sample, void *out);
void mtlsim_write(const void *texture, int x, int y, int z, int level, const void *value);
int mtlsim_size(const void *texture, int side, int level);
void mtlsim_derivative(int down, float x, float y, float *out);
void mtlsim_barrier(void);
void mtlsim_discard(void);

#endif
