/* Drawing routines, slice 1 (gpu_raster.h: the drawing routines of
 * each drawing mode are compiled in four files besides gpu.c so that a
 * build compiles them at once) */
#define GPU_DRAW_PART 1
#define GPU_DRAW_SLICE_1(x) x
#include "gpu_raster.h"
