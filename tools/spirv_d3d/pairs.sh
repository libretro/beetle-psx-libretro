#!/bin/sh
# Prints the vertex/fragment module pairs the renderer builds programs
# from ("flat.vert flat.frag", one a line, sorted): D3D12 links each pair
# (DXIL signatures must agree register for register), so the DXIL is made
# per pair. Read from rhi/rhi_lib_vulkan.c's program requests: the first
# module a request names is the vertex shader, every other one (a choice
# made at run time names two) a fragment shader drawn with it.
cd "$(dirname "$0")/../.."
M=rhi/shaders_vulkan/prebuilt/modules.h
file_of() { sed -n "s/^VK_SPIRV_MODULE($1, \"\(.*\)\.inc\")$/\1/p" "$M"; }
tr '\n' ' ' < rhi/rhi_lib_vulkan.c |
   grep -o 'device_request_program_graphics_code([^;]*;' |
   while read -r call; do
      set -- $(echo "$call" | grep -o 'VK_SPIRV([a-z0-9_]*)' |
         sed 's/VK_SPIRV(\(.*\))/\1/')
      [ $# -ge 2 ] || continue
      v=$(file_of "$1")
      shift
      for f in "$@"; do
         echo "$v $(file_of "$f")"
      done
   done | sort -u
