/* probe: rhi/rhi_lib_vulkan.c as another backend includes it, with no
 * device layer behind it. It must compile; the static functions it uses
 * and does not define are what a device layer has to supply
 * (tools/rhi_seam/api.sh keeps device_api.txt to that list). */
#define RHI_DEVICE_LAYER_EXTERNAL
#include "../../rhi/rhi_lib_vulkan.c"
