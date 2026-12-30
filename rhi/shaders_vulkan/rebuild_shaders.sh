#!/bin/bash

# Prebuilds the shaders.
GLSLC="$(which glslc)"
if [ $? -ne 0 ]; then
	echo "=== Cannot find glslc (shaderc project) on your system. Cannot rebuild prebuilt shaders! ==="
	exit 1
fi

set -x

mkdir -p prebuilt

"$GLSLC" -o prebuilt/reduce_cached_color.comp.inc -mfmt=c reduce_cached_color.comp

# Primitives shaders
"$GLSLC" -o prebuilt/flat.vert.inc -mfmt=c primitive.vert
"$GLSLC" -o prebuilt/flat.unscaled.vert.inc -mfmt=c -DUNSCALED primitive.vert
"$GLSLC" -o prebuilt/flat.frag.inc -mfmt=c primitive.frag
"$GLSLC" -o prebuilt/textured.vert.inc -mfmt=c -DTEXTURED primitive.vert
"$GLSLC" -o prebuilt/textured.unscaled.vert.inc -mfmt=c -DTEXTURED -DUNSCALED primitive.vert
"$GLSLC" -o prebuilt/textured.frag.inc -mfmt=c -DTEXTURED primitive.frag
"$GLSLC" -o prebuilt/textured.unscaled.frag.inc -mfmt=c -DTEXTURED -DUNSCALED primitive.frag
"$GLSLC" -o prebuilt/textured.msaa.frag.inc -mfmt=c -DTEXTURED -DMSAA primitive.frag
"$GLSLC" -o prebuilt/textured.msaa.unscaled.frag.inc -mfmt=c -DTEXTURED -DMSAA -DUNSCALED primitive.frag

# HDR ceiling-before-subtract variants (same coverage, output 1.0, MIN-blended)
"$GLSLC" -o prebuilt/flat.ceiling.frag.inc -mfmt=c -DCEILING primitive.frag
"$GLSLC" -o prebuilt/textured.ceiling.frag.inc -mfmt=c -DTEXTURED -DCEILING primitive.frag
"$GLSLC" -o prebuilt/textured.ceiling.unscaled.frag.inc -mfmt=c -DTEXTURED -DUNSCALED -DCEILING primitive.frag
"$GLSLC" -o prebuilt/textured.ceiling.msaa.frag.inc -mfmt=c -DTEXTURED -DMSAA -DCEILING primitive.frag
"$GLSLC" -o prebuilt/textured.ceiling.msaa.unscaled.frag.inc -mfmt=c -DTEXTURED -DMSAA -DUNSCALED -DCEILING primitive.frag

# Feedback shaders
"$GLSLC" -o prebuilt/feedback.frag.inc -mfmt=c -DTEXTURED primitive_feedback.frag
"$GLSLC" -o prebuilt/feedback.unscaled.frag.inc -mfmt=c -DTEXTURED -DUNSCALED primitive_feedback.frag
"$GLSLC" -o prebuilt/feedback.flat.frag.inc -mfmt=c primitive_feedback.frag
"$GLSLC" -o prebuilt/feedback.msaa.frag.inc -mfmt=c -DTEXTURED -DMSAA primitive_feedback.frag
"$GLSLC" -o prebuilt/feedback.msaa.resolved.frag.inc -mfmt=c -DTEXTURED -DMSAA -DSINGLE_SAMPLE_TEXTURE primitive_feedback.frag
"$GLSLC" -o prebuilt/feedback.msaa.unscaled.frag.inc -mfmt=c -DTEXTURED -DMSAA -DUNSCALED primitive_feedback.frag
"$GLSLC" -o prebuilt/feedback.msaa.flat.frag.inc -mfmt=c -DMSAA primitive_feedback.frag

# Zero-floor pass (HDR fixed-function subtractive; see floor.frag)
"$GLSLC" -o prebuilt/floor.frag.inc -mfmt=c floor.frag

# Resolve shaders
"$GLSLC" -o prebuilt/resolve.scaled.comp.inc -mfmt=c -DSCALED resolve.comp
"$GLSLC" -o prebuilt/resolve.msaa.scaled.comp.inc -mfmt=c -DSCALED -DMSAA resolve.comp
"$GLSLC" -o prebuilt/resolve.unscaled.comp.inc -mfmt=c -DUNSCALED resolve.comp
"$GLSLC" -o prebuilt/resolve.msaa.unscaled.comp.inc -mfmt=c -DUNSCALED -DMSAA resolve.comp

# Quads
"$GLSLC" -o prebuilt/quad.vert.inc -mfmt=c quad.vert

"$GLSLC" -o prebuilt/unscaled.quad.frag.inc -mfmt=c -DUNSCALED quad.frag
"$GLSLC" -o prebuilt/scaled.quad.frag.inc -mfmt=c -DSCALED quad.frag
"$GLSLC" -o prebuilt/bpp24.quad.frag.inc -mfmt=c -DUNSCALED -DBPP24 quad.frag
"$GLSLC" -o prebuilt/bpp24.yuv.quad.frag.inc -mfmt=c -DUNSCALED -DBPP24 -DBPP24_YUV quad.frag

# HDR10 (30-bit Color) output variants of the display quad. PQ-encoded
# Rec.2020 absolute luminance; selected by the rhi only when the "Color
# Format = 30-bit (HDR)" path is engaged on Vulkan (psx_hdr_active).
"$GLSLC" -o prebuilt/hdr.scaled.quad.frag.inc -mfmt=c -DHDR -DSCALED quad.frag
"$GLSLC" -o prebuilt/hdr.unscaled.quad.frag.inc -mfmt=c -DHDR -DUNSCALED quad.frag
"$GLSLC" -o prebuilt/hdr.bpp24.quad.frag.inc -mfmt=c -DHDR -DUNSCALED -DBPP24 quad.frag
"$GLSLC" -o prebuilt/hdr.bpp24.yuv.quad.frag.inc -mfmt=c -DHDR -DUNSCALED -DBPP24 -DBPP24_YUV quad.frag

# Temporal upscaler motion vector pass
"$GLSLC" -o prebuilt/upscaler_motion.vert.inc -mfmt=c upscaler_motion.vert
"$GLSLC" -o prebuilt/upscaler_motion.frag.inc -mfmt=c upscaler_motion.frag
# (Vulkan's own, included as they are: not in modules.h, nor in the packs)
"$GLSLC" -o prebuilt/upscaler_texels.vert.inc -mfmt=c upscaler_texels.vert
"$GLSLC" -o prebuilt/upscaler_texels.frag.inc -mfmt=c upscaler_texels.frag

# Copy VRAM shaders
"$GLSLC" -o prebuilt/copy_vram.comp.inc -mfmt=c copy_vram.comp
"$GLSLC" -o prebuilt/copy_vram.masked.comp.inc -mfmt=c -DMASKED copy_vram.comp
"$GLSLC" -o prebuilt/readback_pack.comp.inc -mfmt=c readback_pack.comp

# Blit VRAM shaders
"$GLSLC" -o prebuilt/blit_vram.scaled.comp.inc -mfmt=c -DSCALED blit_vram.comp
"$GLSLC" -o prebuilt/blit_vram.masked.scaled.comp.inc -mfmt=c -DSCALED -DMASKED blit_vram.comp
"$GLSLC" -o prebuilt/blit_vram.cached.scaled.comp.inc -mfmt=c -DSCALED blit_vram_cached.comp
"$GLSLC" -o prebuilt/blit_vram.cached.masked.scaled.comp.inc -mfmt=c -DSCALED -DMASKED blit_vram_cached.comp

"$GLSLC" -o prebuilt/blit_vram.msaa.scaled.comp.inc -mfmt=c -DMSAA -DSCALED blit_vram.comp
"$GLSLC" -o prebuilt/blit_vram.msaa.masked.scaled.comp.inc -mfmt=c -DMSAA -DSCALED -DMASKED blit_vram.comp
"$GLSLC" -o prebuilt/blit_vram.msaa.cached.scaled.comp.inc -mfmt=c -DMSAA -DSCALED blit_vram_cached.comp
"$GLSLC" -o prebuilt/blit_vram.msaa.cached.masked.scaled.comp.inc -mfmt=c -DMSAA -DSCALED -DMASKED blit_vram_cached.comp

# 16-bit-float (HDR) twins of the scaled-framebuffer storage writers. Used only
# when the wide HDR render target (R16G16B16A16_SFLOAT) is active; -DHDR16 flips
# the storage image format qualifier to rgba16f. SDR builds are unaffected.
"$GLSLC" -o prebuilt/resolve.hdr16.scaled.comp.inc -mfmt=c -DSCALED -DHDR16 resolve.comp
"$GLSLC" -o prebuilt/resolve.hdr16.msaa.scaled.comp.inc -mfmt=c -DSCALED -DMSAA -DHDR16 resolve.comp
"$GLSLC" -o prebuilt/resolve.part.scaled.comp.inc -mfmt=c -DSCALED -DPART resolve.comp
"$GLSLC" -o prebuilt/resolve.part.msaa.scaled.comp.inc -mfmt=c -DSCALED -DPART -DMSAA resolve.comp
"$GLSLC" -o prebuilt/resolve.part.hdr16.scaled.comp.inc -mfmt=c -DSCALED -DPART -DHDR16 resolve.comp
"$GLSLC" -o prebuilt/resolve.part.hdr16.msaa.scaled.comp.inc -mfmt=c -DSCALED -DPART -DMSAA -DHDR16 resolve.comp
"$GLSLC" -o prebuilt/resolve.hdr16.unscaled.comp.inc -mfmt=c -DUNSCALED -DHDR16 resolve.comp
"$GLSLC" -o prebuilt/resolve.hdr16.msaa.unscaled.comp.inc -mfmt=c -DUNSCALED -DMSAA -DHDR16 resolve.comp
"$GLSLC" -o prebuilt/msaa_resolve_weighted.comp.inc -mfmt=c -DHDR16 msaa_resolve_weighted.comp
"$GLSLC" -o prebuilt/msaa_resolve_weighted.sdr.comp.inc -mfmt=c msaa_resolve_weighted.comp
"$GLSLC" -o prebuilt/resolve.texels.comp.inc -mfmt=c -DTEXELS msaa_resolve_weighted.comp
"$GLSLC" -o prebuilt/resolve.texels.hdr16.comp.inc -mfmt=c -DTEXELS -DHDR16 msaa_resolve_weighted.comp
# The multisampled framebuffer's copies and fill as draws, for a device
# that cannot store to a multisampled image (device_can_store_multisampled)
"$GLSLC" -o prebuilt/msaa_rect.vert.inc -mfmt=c msaa_rect.vert
"$GLSLC" -o prebuilt/msaa_blit.frag.inc -mfmt=c msaa_blit.frag
"$GLSLC" -o prebuilt/msaa_blit.masked.frag.inc -mfmt=c -DMASKED msaa_blit.frag
"$GLSLC" -o prebuilt/msaa_fill.frag.inc -mfmt=c msaa_fill.frag
# A scaled image copy as a draw, for a device layer with no image blit
# (device_can_blit_images)
"$GLSLC" -o prebuilt/blit.vert.inc -mfmt=c blit.vert
"$GLSLC" -o prebuilt/blit.frag.inc -mfmt=c blit.frag
"$GLSLC" -o prebuilt/blit_vram.hdr16.scaled.comp.inc -mfmt=c -DSCALED -DHDR16 blit_vram.comp
"$GLSLC" -o prebuilt/blit_vram.hdr16.masked.scaled.comp.inc -mfmt=c -DSCALED -DMASKED -DHDR16 blit_vram.comp
"$GLSLC" -o prebuilt/blit_vram.hdr16.msaa.scaled.comp.inc -mfmt=c -DMSAA -DSCALED -DHDR16 blit_vram.comp
"$GLSLC" -o prebuilt/blit_vram.hdr16.msaa.masked.scaled.comp.inc -mfmt=c -DMSAA -DSCALED -DMASKED -DHDR16 blit_vram.comp
"$GLSLC" -o prebuilt/blit_vram.hdr16.cached.scaled.comp.inc -mfmt=c -DSCALED -DHDR16 blit_vram_cached.comp
"$GLSLC" -o prebuilt/blit_vram.hdr16.cached.masked.scaled.comp.inc -mfmt=c -DSCALED -DMASKED -DHDR16 blit_vram_cached.comp
"$GLSLC" -o prebuilt/blit_vram.hdr16.msaa.cached.scaled.comp.inc -mfmt=c -DMSAA -DSCALED -DHDR16 blit_vram_cached.comp
"$GLSLC" -o prebuilt/blit_vram.hdr16.msaa.cached.masked.scaled.comp.inc -mfmt=c -DMSAA -DSCALED -DMASKED -DHDR16 blit_vram_cached.comp

"$GLSLC" -o prebuilt/blit_vram.unscaled.comp.inc -mfmt=c -DUNSCALED blit_vram.comp
"$GLSLC" -o prebuilt/blit_vram.masked.unscaled.comp.inc -mfmt=c -DUNSCALED -DMASKED blit_vram.comp
"$GLSLC" -o prebuilt/blit_vram.cached.unscaled.comp.inc -mfmt=c -DUNSCALED blit_vram_cached.comp
"$GLSLC" -o prebuilt/blit_vram.cached.masked.unscaled.comp.inc -mfmt=c -DUNSCALED -DMASKED blit_vram_cached.comp

# Mipmap shaders
"$GLSLC" -o prebuilt/mipmap.vert.inc -mfmt=c mipmap.vert
"$GLSLC" -o prebuilt/mipmap.shifted.vert.inc -mfmt=c -DSHIFT_QUAD mipmap.vert
"$GLSLC" -o prebuilt/mipmap.resolve.frag.inc -mfmt=c mipmap_resolve.frag
"$GLSLC" -o prebuilt/hdr.mipmap.resolve.frag.inc -mfmt=c -DHDR mipmap_resolve.frag
"$GLSLC" -o prebuilt/mipmap.energy.first.frag.inc -mfmt=c -DFIRST_PASS mipmap_energy.frag
"$GLSLC" -o prebuilt/mipmap.energy.frag.inc -mfmt=c mipmap_energy.frag
"$GLSLC" -o prebuilt/mipmap.energy.blur.frag.inc -mfmt=c mipmap_blur.frag

# Analog video path (composite / S-Video). Region is compile-time: the
# subcarrier, colour space, modulation axes and comb gain all differ.
"$GLSLC" -o prebuilt/analog.vert.inc -mfmt=c analog.vert
"$GLSLC" -o prebuilt/analog.downsample.frag.inc -mfmt=c analog_downsample.frag
"$GLSLC" -o prebuilt/analog.encode.frag.inc -mfmt=c analog_encode.frag
"$GLSLC" -o prebuilt/analog.encode.pal.frag.inc -mfmt=c -DPAL analog_encode.frag
"$GLSLC" -o prebuilt/analog.comb.frag.inc -mfmt=c analog_comb.frag
"$GLSLC" -o prebuilt/analog.comb.pal.frag.inc -mfmt=c -DPAL analog_comb.frag
"$GLSLC" -o prebuilt/analog.demod.frag.inc -mfmt=c analog_demod.frag
"$GLSLC" -o prebuilt/analog.demod.pal.frag.inc -mfmt=c -DPAL analog_demod.frag
"$GLSLC" -o prebuilt/analog.notch.comp.inc -mfmt=c analog_notch.comp
"$GLSLC" -o prebuilt/analog.notch.pal.comp.inc -mfmt=c -DPAL analog_notch.comp
"$GLSLC" -o prebuilt/analog.rgb.frag.inc -mfmt=c analog_rgb.frag
"$GLSLC" -o prebuilt/analog.rgb.pal.frag.inc -mfmt=c -DPAL analog_rgb.frag
"$GLSLC" -o prebuilt/analog.resolve.frag.inc -mfmt=c analog_resolve.frag
"$GLSLC" -o prebuilt/analog.resolve.hdr.frag.inc -mfmt=c -DHDR analog_resolve.frag

# HDR post effects: the bloom stages and the composite that applies them,
# the chromatic aberration and the encode. See hdr_bloom.frag / hdr_post.frag.
"$GLSLC" -o prebuilt/hdr.bloom.bright.frag.inc -mfmt=c -DBRIGHT hdr_bloom.frag
"$GLSLC" -o prebuilt/hdr.bloom.blur.frag.inc -mfmt=c -DBLUR hdr_bloom.frag
"$GLSLC" -o prebuilt/hdr.bloom.down.frag.inc -mfmt=c -DDOWN hdr_bloom.frag
"$GLSLC" -o prebuilt/hdr.bloom.down.karis.frag.inc -mfmt=c -DDOWN -DKARIS hdr_bloom.frag
"$GLSLC" -o prebuilt/hdr.bloom.up.frag.inc -mfmt=c -DUP hdr_bloom.frag
"$GLSLC" -o prebuilt/hdr.post.frag.inc -mfmt=c -DHDR hdr_post.frag

# analog_yc.frag is the trap's bypass branch as a fragment shader, used by the
# GL backend below the compute floor. Vulkan does not run it (its compute trap
# handles the same case internally), but it includes analog.h, so compile it
# here to keep it from rotting.
"$GLSLC" -o /dev/null analog_yc.frag
"$GLSLC" -o /dev/null -DPAL analog_yc.frag

# GL translations of the analog chain. Generated from the sources above rather
# than forked, so the two backends cannot drift apart; regenerated here so a
# change to the signal math lands on both.
( cd ../shaders_gl && ./gen_analog_gl.py )

# Offline verification harness (tools/analog). Compiled here purely so that an
# incompatible change to analog.h breaks the build instead of silently
# disabling the check - which is what happened when the band-pass was removed.
"$GLSLC" -o /dev/null ../../tools/analog/reference_chain.comp
"$GLSLC" -o /dev/null -DPAL ../../tools/analog/reference_chain.comp

# Module info. Each prebuilt module is stripped of debug instructions (names,
# source text: nothing reads them), then its hash and its descriptor, push
# constant and spec constant layout are written beside it as <name>.info.inc
# and compiled in; the core does not parse or hash SPIR-V. CI checks both.
CC="${CC:-cc}"
SPIRV_LAYOUT="$(mktemp -d)/spirv_layout"
"$CC" -O2 -o "$SPIRV_LAYOUT" ../../tools/spirv_layout/spirv_layout.c || exit 1
for inc in prebuilt/*.inc; do
	case "$inc" in *.info.inc|*/spirv_pack.inc) continue ;; esac
	"$SPIRV_LAYOUT" --strip "$inc" || exit 1
	"$SPIRV_LAYOUT" "$inc" "${inc%.inc}.info.inc" || exit 1
done
rm -f "$SPIRV_LAYOUT"

# The modules the renderer uses, packed into one zstd frame (modules.h)
sh ../../tools/spirv_pack/pack.sh || exit 1
