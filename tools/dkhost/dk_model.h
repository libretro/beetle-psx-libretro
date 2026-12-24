#ifndef DK_MODEL_H
#define DK_MODEL_H
/* What dkhost asks of the deko3d it runs on besides deko3d's own calls:
 * dk_model.c has these, and null_gpu.c for the real library. */
#include <deko3d.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Rules of the API broken so far */
unsigned dk_model_errors(void);
/* Whether a fence was signalled by a submission that has been flushed */
int dk_model_fence_flushed(const DkFence *fence);
unsigned dk_model_image_flags(const DkImage *image);
/* A frame's texels, bottom row last, four floats each. False when the
 * image is gone or there are no texels to be had. */
int dk_model_image_read(const DkImage *image, unsigned width, unsigned height, float *rgba);
#ifdef __cplusplus
}
#endif
#endif
