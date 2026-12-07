#ifndef RHI_VULKAN_LIMITS_H
#define RHI_VULKAN_LIMITS_H

/* Limits of the Vulkan renderer's resource layouts. Shared with
 * tools/spirv_layout, which refuses a prebuilt shader past any of them
 * when it writes the shader's .info.inc, so a shader the renderer
 * cannot hold fails its build rather than going wrong at run time. */

enum { VULKAN_NUM_DESCRIPTOR_SETS = 4 };
enum { VULKAN_NUM_BINDINGS = 16 };
enum { VULKAN_NUM_ATTACHMENTS = 8 };
enum { VULKAN_NUM_VERTEX_ATTRIBS = 16 };
enum { VULKAN_NUM_VERTEX_BUFFERS = 4 };
enum { VULKAN_PUSH_CONSTANT_SIZE = 128 };
/* Grown from 8 for SpecConstIndex_PreciseColor (constant_id 8). A
 * constant set past this bound would be an out-of-bounds write into the
 * static state. */
enum { VULKAN_NUM_SPEC_CONSTANTS = 13 };

#endif
