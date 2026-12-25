#!/bin/sh
# A checksum of what the Metal renderer's shaders are made from: the
# Vulkan renderer's SPIR-V modules, in modules.h's order, and the tools
# that translate them. The last line of prebuilt/metal_shaders.h has it.
cd "$(dirname "$0")/../.."
V=rhi/shaders_vulkan/prebuilt
echo "/* made of: $(for m in $(sed -n 's/^VK_SPIRV_MODULE([a-z0-9_]*, "\(.*\)")$/\1/p' $V/modules.h); do
   cat "$V/$m"; done | cat - rhi/shaders_metal/fill.frag.spvasm tools/spirv_air/gen_air.py tools/spirv_d3d/spv_lower.c | cksum) */"
