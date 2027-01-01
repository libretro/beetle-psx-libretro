#ifndef LIBRETRO_CORE_OPTIONS_H__
#define LIBRETRO_CORE_OPTIONS_H__

#include <stdlib.h>
#include <string.h>

#include <libretro.h>
#include <retro_inline.h>

#ifndef HAVE_NO_LANGEXTRA
#include <encodings/rzstd.h>
#include "libretro_core_options_intl_z.h"
#endif

#include "libretro_options.h"
#include "rhi/rhi_resolution.h"

/*
 ********************************
 * VERSION: 2.0
 ********************************
 *
 * - 2.0: Add support for core options v2 interface
 * - 1.3: Move translations to libretro_core_options_intl.h
 *        - libretro_core_options_intl.h includes BOM and utf-8
 *          fix for MSVC 2010-2013
 *        - Added HAVE_NO_LANGEXTRA flag to disable translations
 *          on platforms/compilers without BOM support
 * - 1.2: Use core options v1 interface when
 *        RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION is >= 1
 *        (previously required RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION == 1)
 * - 1.1: Support generation of core options v0 retro_core_option_value
 *        arrays containing options with a single value
 * - 1.0: First commit
*/

#ifdef __cplusplus
extern "C" {
#endif

/*
 ********************************
 * Core Option Definitions
 ********************************
*/

/* RETRO_LANGUAGE_ENGLISH */

/* Default language:
 * - All other languages must include the same keys and values
 * - Will be used as a fallback in the event that frontend language
 *   is not available
 * - Will be used as a fallback for any missing entries in
 *   frontend language definition */

struct retro_core_option_v2_category option_cats_us[] = {
   {
      "system",
      "System",
      "Change system and overclocking options."
   },
   {
      "video",
      "Video",
      "Change aspect ratio, display cropping, video filter and frame skipping settings."
   },
   {
      "pgxp",
      "PGXP (Precision Geometry Transform Pipeline)",
      "These options control enhancements which can improve graphics compared to the original console. PGXP can get rid of warping textures and Z-fighting issues."
   },
   {
      "osd",
      "On-Screen Display",
      "Change notifications being shown on-screen."
   },
   {
      "input",
      "Input",
      "Change light gun, mouse and neGcon settings."
   },
   {
      "memcards",
      "Memory Card",
      "Change virtual memory card related settings."
   },
   {
      "hacks",
      "Emulation Hacks",
      "Change emulation accuracy settings affecting low-level performance and compatibility."
   },
   { NULL, NULL, NULL },
};

struct retro_core_option_v2_definition option_defs_us[] = {
   {
      BEETLE_OPT(cpu_freq_scale),
      "CPU Frequency Scaling (Overclock)",
      NULL,
      "Overclock (or underclock) the emulated PSX CPU. Overclocking can eliminate slowdown and improve frame rates in certain games at the expense of increased performance requirements. Note that some games have an internal frame rate limiter and may not benefit from overclocking. May cause certain effects to animate faster than intended in some titles when overclocked.",
      NULL,
      "system",
      {
         { "50%",           NULL },
         { "60%",           NULL },
         { "70%",           NULL },
         { "80%",           NULL },
         { "90%",           NULL },
         { "100%",          "100% (Native)" },
         { "110%",          NULL },
         { "120%",          NULL },
         { "130%",          NULL },
         { "140%",          NULL },
         { "150%",          NULL },
         { "160%",          NULL },
         { "170%",          NULL },
         { "180%",          NULL },
         { "190%",          NULL },
         { "200%",          NULL },
         { "210%",          NULL },
         { "220%",          NULL },
         { "230%",          NULL },
         { "240%",          NULL },
         { "250%",          NULL },
         { "260%",          NULL },
         { "270%",          NULL },
         { "280%",          NULL },
         { "290%",          NULL },
         { "300%",          NULL },
         { "310%",          NULL },
         { "320%",          NULL },
         { "330%",          NULL },
         { "340%",          NULL },
         { "350%",          NULL },
         { "360%",          NULL },
         { "370%",          NULL },
         { "380%",          NULL },
         { "390%",          NULL },
         { "400%",          NULL },
         { "410%",          NULL },
         { "420%",          NULL },
         { "430%",          NULL },
         { "440%",          NULL },
         { "450%",          NULL },
         { "460%",          NULL },
         { "470%",          NULL },
         { "480%",          NULL },
         { "490%",          NULL },
         { "500%",          NULL },
         { "510%",          NULL },
         { "520%",          NULL },
         { "530%",          NULL },
         { "540%",          NULL },
         { "550%",          NULL },
         { "560%",          NULL },
         { "570%",          NULL },
         { "580%",          NULL },
         { "590%",          NULL },
         { "600%",          NULL },
         { "610%",          NULL },
         { "620%",          NULL },
         { "630%",          NULL },
         { "640%",          NULL },
         { "650%",          NULL },
         { "660%",          NULL },
         { "670%",          NULL },
         { "680%",          NULL },
         { "690%",          NULL },
         { "700%",          NULL },
         { "710%",          NULL },
         { "720%",          NULL },
         { "730%",          NULL },
         { "740%",          NULL },
         { "750%",          NULL },
         { "760%",          NULL },
         { "770%",          NULL },
         { "780%",          NULL },
         { "790%",          NULL },
         { "800%",          NULL },
         { "810%",          NULL },
         { "820%",          NULL },
         { "830%",          NULL },
         { "840%",          NULL },
         { "850%",          NULL },
         { "860%",          NULL },
         { "870%",          NULL },
         { "880%",          NULL },
         { "890%",          NULL },
         { "900%",          NULL },
         { "910%",          NULL },
         { "920%",          NULL },
         { "930%",          NULL },
         { "940%",          NULL },
         { "950%",          NULL },
         { "960%",          NULL },
         { "970%",          NULL },
         { "980%",          NULL },
         { "990%",          NULL },
         { "1000%",         NULL },
         { NULL, NULL },
      },
      "100%"
   },
   {
      BEETLE_OPT(enable_8mb_ram),
      "Enable 8 MB RAM (Restart Required)",
      NULL,
      "Expand main RAM from 2 MB to 8 MB for compatible software. Reload content to apply this option.",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(gpu_overclock),
      "GPU Rasterizer Overclock",
      NULL,
      "Enable overclocking of the 2D rasterizer contained within the emulated PSX's GPU. Does not improve 3D rendering, and in general has little effect.",
      NULL,
      "system",
      {
         { "1x(native)", "1x (Native)" },
         { "2x",         NULL },
         { "4x",         NULL },
         { "8x",         NULL },
         { "16x",        NULL },
         { "32x",        NULL },
         { NULL, NULL },
      },
      "1x(native)"
   },
   {
      BEETLE_OPT(gte_overclock),
      "GTE Overclock",
      NULL,
      "Lower all emulated GTE (CPU coprocessor for 3D graphics) operations to a constant one-cycle latency. For games that make heavy use of the GTE, this can greatly improve frame rate and frame time stability.",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
#ifndef EMSCRIPTEN
   {
      BEETLE_OPT(cd_access_method),
      "CD Access Method",
      NULL,
      "'Synchronous' mimics original hardware. 'Asynchronous' can reduce stuttering on devices with slow storage. 'Pre-Cache' loads the entire disk image into memory when launching content, which may improve in-game loading times at the cost of an initial delay at startup. 'Pre-Cache' may cause issues on systems with low RAM, and will fall back to 'Synchronous' for physical media. Restart required.",
      NULL,
      "system",
      {
         { "sync",     "Synchronous" },
         { "async",    "Asynchronous" },
         { "precache", "Pre-Cache" },
         { NULL, NULL },
      },
      "sync"
   },
#endif
   {
      BEETLE_OPT(cd_fastload),
      "CD Loading Speed",
      NULL,
      "Values higher than '2x (Native)' can greatly reduce in-game loading times, but may introduce timing errors. Some games may not function properly above a certain value.",
      NULL,
      "system",
      {
         { "2x(native)", "2x (Native)" },
         { "4x",          NULL },
         { "6x",          NULL },
         { "8x",          NULL },
         { "10x",         NULL },
         { "12x",         NULL },
         { "14x",         NULL },
         { NULL, NULL },
      },
      "2x(native)"
   },
   {
      BEETLE_OPT(skip_bios),
      "Skip BIOS",
      NULL,
      "Skip the PlayStation BIOS boot animation normally displayed when loading content. Note: Enabling this causes compatibility issues with a number of games (PAL copy protected games, Saga Frontier, etc.).",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(override_bios),
      "Override BIOS",
      NULL,
      "Override the standard region specific BIOS with a region-free one if found. Restart required.",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "psxonpsp", "PSP PS1 BIOS" },
         { "ps1_rom",  "PS3 PS1 BIOS" },
         { "openbios", "OpenBIOS"     },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(region),
      "System Region",
      NULL,
      "Sets the fallback region used when content cannot be auto-detected (e.g. raw PS-X EXE files). Disc-based games still use the region embedded on the disc. Restart required.",
      NULL,
      "system",
      {
         { "auto",   "Auto" },
         { "ntsc-j", "NTSC-J (Japan)" },
         { "ntsc-u", "NTSC-U (North America)" },
         { "pal",    "PAL (Europe)" },
         { NULL, NULL },
      },
      "auto"
   },
   {
      BEETLE_OPT(internal_resolution),
      "Internal GPU Resolution",
      NULL,
      "Resolutions higher than '1x (Native)' improve fidelity of 3D models at the expense of increased performance requirements. 2D elements are generally unaffected by this setting.",
      NULL,
      "video",
      {
         { "1x(native)", "1x (Native)" },
         { "2x",         NULL },
         { "4x",         NULL },
         { "8x",         NULL },
         { "16x",        NULL },
         { NULL, NULL },
      },
      "1x(native)"
   },
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN)
   {
      BEETLE_OPT(renderer),
      "Renderer",
      NULL,
      "The software renderer is the most accurate but has steep performance requirements when running at increased internal GPU resolutions. The hardware renderers, while less accurate, improve performance over the software renderer at increased internal resolutions and enable various graphical enhancements. 'Hardware (Auto)' automatically selects the renderer of the current libretro frontend video driver: Vulkan, OpenGL, on Windows Direct3D, or on macOS, iOS and tvOS Metal. If the provided video driver is none of these, or is not OpenGL 3.3-compatible, then the core will fall back to the software renderer. Restart required.",
      NULL,
      "video",
      {
         { "hardware",    "Hardware (Auto)" },
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES)
         { "hardware_gl", "Hardware (OpenGL)" },
#endif
#if defined(HAVE_DEKO3D)
         { "hardware_deko3d", "Hardware (deko3d)" },
#elif defined(HAVE_VULKAN) && !defined(RHI_METAL_ALONE)
         { "hardware_vk", "Hardware (Vulkan)" },
#endif
#if defined(HAVE_METAL)
         { "hardware_metal", "Hardware (Metal)" },
#endif
#if defined(HAVE_D3D12)
         { "hardware_d3d12", "Hardware (Direct3D 12)" },
#endif
#if defined(HAVE_D3D11)
         { "hardware_d3d11", "Hardware (Direct3D 11)" },
#endif
#if defined(HAVE_D3D9)
         { "hardware_d3d9", "Hardware (Direct3D 9)" },
#endif
         { "software",    "Software" },
         { NULL, NULL },
      },
      "hardware"
   },
   {
      BEETLE_OPT(renderer_software_fb),
      "Software Framebuffer",
      NULL,
      "Keeps a native-resolution copy of VRAM drawn by the software renderer alongside the hardware renderer, on the GPU Thread where it can run. The game's reads of VRAM and savestates then come from that copy, exactly as the hardware would give them. Disabled, they are read back from the GPU, which stalls emulation and, at an upscaled internal resolution, gives the game downscaled pixels that can show as graphical errors. Disabling only saves time where the GPU Thread does not run: on a single fast core, with a light gun connected, or where the CPU's cores are not reported, unless a lane count is chosen. Leave enabled if unsure.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "enabled"
   },
   {
      BEETLE_OPT(gpu_thread),
      "GPU Thread",
      NULL,
      "Draws the software renderer's picture, and the Software Framebuffer under the hardware renderers, on a thread of its own when the CPU has two or more fast cores. 'Enabled' also splits upscaled pictures across the fast cores left over, in bands of rows; a number of lanes splits every picture across that many threads. With a light gun connected, or where the CPU's cores are not reported, 'Enabled' keeps drawing on the emulation thread; a number of lanes starts the threads anyway. The picture and the emulated timing are the same either way.",
      NULL,
      "video",
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { "1",        "1 Lane" },
         { "2",        "2 Lanes" },
         { "3",        "3 Lanes" },
         { "4",        "4 Lanes" },
         { "6",        "6 Lanes" },
         { "8",        "8 Lanes" },
         { NULL, NULL },
      },
      "enabled"
   },
   {
      BEETLE_OPT(color_format),
      "Color Format",
      NULL,
      "Selects the output color depth. '24-bit (Standard)' is the historical 8-bit-per-channel output. '30-bit Color (HDR)' outputs 10-bit-per-channel, PQ-encoded Rec.2020 (HDR10) for display on an HDR-capable screen: the renderer already carries more than 8 bits of internal precision, so this both reduces banding on upscaled gradients and lets emissive content sit above SDR white. '64-bit Color (HDR, scRGB)' outputs 16-bit floating point, linear Rec.709 (scRGB): the same picture as 30-bit HDR without the 10-bit PQ quantisation, and colours outside Rec.709 carried as negative values rather than through a Rec.2020 container; it falls back to 30-bit HDR when the frontend does not offer scRGB input. Takes effect with the Vulkan and OpenGL hardware renderers and requires frontend HDR support; it falls back to 24-bit on the Software renderer or when the frontend cannot present HDR. Restart required.",
      NULL,
      "video",
      {
         { "24bit",       "24-bit (Standard)" },
         { "30bit_hdr",   "30-bit Color (HDR)" },
         { "64bit_scrgb", "64-bit Color (HDR, scRGB)" },
         { NULL, NULL },
      },
      "24bit"
   },
   {
      BEETLE_OPT(hdr_display_transform),
      "Display Transform (Tone Curve)",
      NULL,
      "How the picture is mapped onto the HDR display, and how highlights use the headroom between paper white and the display's peak. 'Reinhard (Soft Knee)' is the reference: everything up to paper white matches 24-bit output exactly and only over-white highlights ease toward the peak. 'Exponential Knee' is the same knee with a faster shoulder. The filmic curves reshape the whole range: ACES, Hejl and Unreal lift mid-tones (mid grey from 0.18 to about 0.33) for a brighter filmic look, GT and Hable stay close to the reference, and Lottes is far darker and contrastier in exchange for the longest highlight range. Each is pinned so paper white stays paper white and is carried to the display peak by a shoulder. 'ACES 2.0 Tone Scale' is that curve alone, per channel; 'ACES 2.0 (Full Output Transform)' is the whole transform - appearance model, chroma compression and gamut compression - which desaturates bright colours toward white instead of letting one channel clip, and decides luminance itself from the display's peak. AgX and Khronos PBR Neutral likewise work on the whole colour. Only on the hardware renderers' HDR output ('Color Format' set to 30-bit or scRGB); no effect on the Software renderer or in 24-bit mode.",
      NULL,
      "video",
      {
         { "reinhard", "Reinhard (Soft Knee)" },
         { "knee_exp", "Exponential Knee" },
         { "rplain", "Reinhard (Plain)" },
         { "rext", "Reinhard (Extended, White 4)" },
         { "jodie", "Reinhard-Jodie (Hue-Preserving)" },
         { "devlin", "Reinhard-Devlin (Classic)" },
         { "aces", "ACES (Narkowicz)" },
         { "acesfit", "ACES Fitted (Hill)" },
         { "aces2", "ACES 2.0 Tone Scale" },
         { "aces2full", "ACES 2.0 (Full Output Transform)" },
         { "hejl", "Hejl (Filmic)" },
         { "filmicalu", "Filmic ALU (Hejl 2015)" },
         { "filmiclog", "Filmic (Sobotka)" },
         { "hable", "Hable (Uncharted 2)" },
         { "hable2017", "Hable (2017 Piecewise)" },
         { "lottes", "Lottes (AMD)" },
         { "gt", "GT (Uchimura)" },
         { "unreal", "Unreal" },
         { "neutral", "Khronos PBR Neutral" },
         { "agx", "AgX" },
         { "drago", "Drago (Logarithmic)" },
         { "expo", "Exponential" },
         { "tumblin", "Tumblin-Rushmeier (Classic)" },
         { "ward", "Ward (Classic, Linear)" },
         { "schlick", "Schlick (Classic)" },
         { NULL, NULL },
      },
      "reinhard"
   },
   {
      BEETLE_OPT(hdr_peak),
      "HDR Display Peak Luminance",
      NULL,
      "Overrides the peak brightness the frontend reports, which every Display Transform curve carries highlights up to. 'Display' takes the peak the panel itself reports, when the frontend knows it. ACES 2.0 (Full) is parameterised by this single number and re-solves its tables when it moves, so it retargets the whole transform rather than just scaling the output. Leave on Auto unless the frontend reports nothing or your display's real peak differs from what it claims. Only on the hardware renderers' HDR output ('Color Format' set to 30-bit or scRGB); no effect on the Software renderer or in 24-bit mode.",
      NULL,
      "video",
      {
         { "auto", "Auto (ask the frontend)" },
         { "display", "Display (the panel's reported peak)" },
         { "400", "400 nits" },
         { "600", "600 nits" },
         { "1000", "1000 nits" },
         { "1500", "1500 nits" },
         { "2000", "2000 nits" },
         { "4000", "4000 nits" },
         { NULL, NULL },
      },
      "auto"
   },
   {
      BEETLE_OPT(hdr_expansion),
      "HDR Expansion",
      NULL,
      "PlayStation content is standard range, so without expansion only additive blending ever rises above paper white. Expansion lifts the top of the range into the HDR headroom so bright areas read brighter than white; mid-tones below the knee never move. 'Inverse Tonemap' expands each channel on its own and over-saturates bright colours; 'Hue-Preserving' expands the brightest channel and scales the others with it, so a highlight brightens along its own colour. Applies with every Display Transform curve except the Soft and Exponential Knees. Only on the hardware renderers' HDR output ('Color Format' set to 30-bit or scRGB); no effect on the Software renderer or in 24-bit mode.",
      NULL,
      "video",
      {
         { "disabled", "None" },
         { "inverse", "Inverse Tonemap (Basic Expansion)" },
         { "hue", "Hue-Preserving Expansion" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(hdr_highlight_hue),
      "Highlight Hue Preservation",
      NULL,
      "Keeps the hue of saturated highlights under the per-channel Display Transform curves. Without it a bright colour clips one channel at a time and its hue slides toward whichever channel survives - a hot orange goes yellow, then white. With it the colour is mixed toward an achromatic peak by however much that peak was compressed, so it desaturates along its own hue. ACES 2.0 (Full), AgX and Khronos PBR Neutral already do this. Only on the hardware renderers' HDR output ('Color Format' set to 30-bit or scRGB); no effect on the Software renderer or in 24-bit mode.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled", NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(hdr_aces2_surround),
      "ACES 2.0: Surround",
      NULL,
      "The viewing-environment compensation of the full ACES 2.0 transform: dim is the reference assumption, dark suits a lights-off room, average a bright one. Changing it re-solves the transform tables. Only affects 'ACES 2.0 (Full Output Transform)'.",
      NULL,
      "video",
      {
         { "dark", NULL },
         { "dim", NULL },
         { "average", NULL },
         { NULL, NULL },
      },
      "dim"
   },
   {
      BEETLE_OPT(hdr_aces2_gamut),
      "ACES 2.0: Limiting Gamut",
      NULL,
      "Which gamut the full ACES 2.0 transform compresses colour toward. Its gamut compression pulls out-of-range colour onto a boundary, so the boundary should be the one the display actually has. 'Auto' takes the display's own primaries when the frontend reports them, else P3-D65, which most HDR displays are close to. Leaving this at Rec.2020 on a P3 panel means the compression stops short and the panel clips the difference itself. Only affects 'ACES 2.0 (Full Output Transform)'.",
      NULL,
      "video",
      {
         { "auto", "Auto (the display's, else P3-D65)" },
         { "rec2020", "Rec.2020 (widest)" },
         { "p3", "P3-D65 (most HDR displays)" },
         { "rec709", "Rec.709 (SDR gamut)" },
         { NULL, NULL },
      },
      "auto"
   },
   {
      BEETLE_OPT(hdr_agx_look),
      "AgX: Look",
      NULL,
      "A grade applied only under the AgX Display Transform. Punchy is the official higher-contrast, higher-saturation look - contrast 1.35 and saturation 1.4 - applied to the transform's output.",
      NULL,
      "video",
      {
         { "default", NULL },
         { "punchy", NULL },
         { NULL, NULL },
      },
      "default"
   },
   {
      BEETLE_OPT(hdr_gt_toe),
      "GT: Toe",
      NULL,
      "Where the GT (Uchimura) curve's linear section starts. Everything below is the toe, so a larger value gives a longer, softer approach out of black and slightly darker mid-tones. Only affects the GT Display Transform.",
      NULL,
      "video",
      {
         { "0.10", "0.10 (short toe)" },
         { "0.16", "0.16" },
         { "0.22", "0.22 (default)" },
         { "0.30", "0.30" },
         { "0.40", "0.40 (long toe)" },
         { NULL, NULL },
      },
      "0.22"
   },
   {
      BEETLE_OPT(hdr_gt_linear),
      "GT: Linear Length",
      NULL,
      "How long the GT (Uchimura) curve's straight middle section runs before its shoulder begins. A shorter section starts compressing highlights earlier. Only affects the GT Display Transform.",
      NULL,
      "video",
      {
         { "0.20", "0.20 (early shoulder)" },
         { "0.30", "0.30" },
         { "0.40", "0.40 (default)" },
         { "0.50", "0.50" },
         { "0.70", "0.70 (late shoulder)" },
         { NULL, NULL },
      },
      "0.40"
   },
   {
      BEETLE_OPT(hdr_filmiclog_contrast),
      "Filmic: Contrast",
      NULL,
      "Which of Troy Sobotka's seven Filmic contrast curves the 'Filmic (Sobotka)' Display Transform uses, from lifted shadows to crushed ones. Each is its own authored lookup. Only affects the Filmic (Sobotka) Display Transform.",
      NULL,
      "video",
      {
         { "verylow", "Very Low (most shadow detail)" },
         { "low", "Low" },
         { "medium", "Medium" },
         { "base", "Base (default)" },
         { "medhigh", "Medium High" },
         { "high", "High" },
         { "veryhigh", "Very High (most crushed)" },
         { NULL, NULL },
      },
      "base"
   },
   {
      BEETLE_OPT(hdr_filmiclog_range),
      "Filmic: Highlight Range",
      NULL,
      "How many stops above mid grey the 'Filmic (Sobotka)' Display Transform's log encode reaches before it saturates. More stops keep very bright content separable at the cost of a flatter image. Only affects the Filmic (Sobotka) Display Transform.",
      NULL,
      "video",
      {
         { "4", "4 stops (Blender default)" },
         { "6", "6 stops (saturates at 64)" },
         { "8", "8 stops (saturates at 256)" },
         { "10", "10 stops (saturates at 1024)" },
         { NULL, NULL },
      },
      "4"
   },
   {
      BEETLE_OPT(hdr_bloom),
      "HDR Bloom",
      NULL,
      "Multi-band bloom for the HDR outputs (Hardware renderers, 30-bit HDR or 16-bit scRGB colour format). Bright content is extracted in linear light, blurred at two scales - a tight core and a wide haze - and added before the Display Transform, so the glow genuinely exceeds paper white and lands in the HDR headroom. Firefly-compressed at extraction so a single bright texel cannot make the halo flicker. 'Disabled' (default) leaves the picture as before.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "subtle",   "Subtle" },
         { "standard", "Standard" },
         { "intense",  "Intense" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(hdr_bloom_select),
      "HDR Bloom: Selection",
      NULL,
      "What counts as a highlight for 'HDR Bloom'. 'Classic' keeps the 0.70 threshold the bloom was tuned against. 'Curve Knee' derives it from the active Display Transform: Neutral's 0.76 start of compression, or GT's solved shoulder start, so the bloom picks exactly the pixels the curve will compress. Other curves keep 0.70.",
      NULL,
      "video",
      {
         { "classic", "Classic" },
         { "knee",    "Curve Knee" },
         { NULL, NULL },
      },
      "classic"
   },
   {
      BEETLE_OPT(hdr_bloom_range),
      "HDR Bloom: Range",
      NULL,
      "How much brightness the bloom extraction may carry. The bright pass limits what it extracts so one hot texel cannot flicker the halo; 'Standard' caps every extraction below 1.0, so very bright and moderately bright sources bloom alike. 'Wide' and 'Widest' keep the anti-flicker property but let a brighter source bloom brighter. Shows most with Additive Overbright and a curve with headroom, such as ACES 2.0 or Filmic.",
      NULL,
      "video",
      {
         { "standard", "Standard (clamped)" },
         { "wide",     "Wide (4x)" },
         { "widest",   "Widest (16x)" },
         { NULL, NULL },
      },
      "standard"
   },
   {
      BEETLE_OPT(hdr_bloom_convolution),
      "HDR Bloom: Convolution",
      NULL,
      "Replaces the bloom's two fixed blur scales with a six-octave pyramid accumulated back up with a tent filter - an approximation of one wide, heavy-tailed point spread. Glow carries much further and fades out smoothly instead of stopping at the blur kernel's edge. Total bloom energy is the same, so cores are softer and spill wider. Needs 'HDR Bloom'.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(hdr_halation),
      "HDR Halation",
      NULL,
      "Warms the bloom around bright areas toward red-orange, the way film does: light passing through the emulsion scatters off the base and comes back reddened. Tints the existing bloom rather than adding a pass, so it needs 'HDR Bloom'. Pairs naturally with the Filmic Display Transform but is not tied to it.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "subtle",   "Subtle" },
         { "strong",   "Strong" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(hdr_chromatic),
      "HDR Chromatic Aberration",
      NULL,
      "Splits red and blue slightly apart toward the edges of the frame, as a lens does when it focuses different wavelengths at different magnifications. Grows with the square of the distance from the centre, so the middle stays clean and only the corners fringe. The offset is a fixed fraction of the frame, so it looks the same at every internal resolution. Applies to the HDR outputs.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "subtle",   "Subtle" },
         { "strong",   "Strong" },
         { "heavy",    "Heavy" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(hdr_post_compact),
      "HDR Post: Compact Intermediates",
      NULL,
      "Stores the images the HDR post effects work on - the full-size scene and the bloom chain - as packed 32-bit floats (11/11/10 bits) instead of 64-bit half floats, halving the memory traffic of the effects. Worth it on integrated and mobile GPUs, where that traffic is a real share of the frame. The picture changes slightly: a few 10-bit HDR output steps at most, up to about six in blue in dim bloom glow. Only matters while HDR Bloom or HDR Chromatic Aberration is on, on the HDR outputs.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(src_primaries),
      "Source Colour Primaries",
      NULL,
      "Selects the chromaticities the game's colours are interpreted against. PSX content was not authored on a modern Rec.709 display, and which real colours a given RGB value stands for depends on the monitor it was made on. This is independent of 'Analog Video Cable' - primaries belong to the authoring display, not the wire - so it applies to RGB output as well. 'Rec.709' (default) leaves the picture matching the 24-bit path. 'SMPTE-C' is the NTSC-era studio standard and shifts colour by around 6%. 'EBU' is the PAL equivalent and differs from Rec.709 in green alone, by about 4%. 'NTSC 1953' is the original FCC standard, dramatically wider - its green sits 40% outside Rec.709 and is only representable at all on a wide-gamut HDR display. 'Auto' picks SMPTE-C or EBU from the disc region. Works in 24-bit mode too, though every option maps some colours outside Rec.709 and a standard display clips those - 'NTSC 1953' in particular only shows properly on a wide-gamut HDR screen.",
      NULL,
      "video",
      {
         { "off",      "Rec.709 (Match 24-bit)" },
         { "auto",     "Auto (By Region)" },
         { "smptec",   "SMPTE-C (NTSC Studio)" },
         { "ebu",      "EBU (PAL)" },
         { "ntsc1953", "NTSC 1953 (Wide)" },
         { NULL, NULL },
      },
      "off"
   },
   {
      BEETLE_OPT(black_setup),
      "NTSC Black Setup",
      NULL,
      "Simulates a mismatch in where black sits in the signal. NTSC-M, as used in North America, places black 7.5 IRE above blanking; NTSC-J in Japan and PAL everywhere else place it at 0. A console and television from the same market cancel out and look correct, so this does nothing by default - it only matters when a disc crossed between them, which is the better documented difference between NTSC-J and NTSC-M hardware. 'Lifted' reads a North American signal without the compensation, raising black to about 7.5% so the picture looks washed out. 'Crushed' reads a Japanese signal as though it carried the pedestal, clipping everything below 7.5% to black and raising contrast. Only affects 'Analog Video Cable' modes other than RGB, which carries no pedestal, and has no effect on PAL discs.",
      NULL,
      "video",
      {
         { "off",     "Matched (No Shift)" },
         { "lifted",  "Lifted (NTSC-M Signal, 0 IRE Display)" },
         { "crushed", "Crushed (NTSC-J Signal, 7.5 IRE Display)" },
         { NULL, NULL },
      },
      "off"
   },
   {
      BEETLE_OPT(phase_error),
      "Analog Carrier Phase Error",
      NULL,
      "Misaligns the decoder's colour carrier by the given number of degrees, as a mistuned or drifting television would be. Zero on a direct cable; a real effect over RF, where the modulator and channel introduce it. The two systems fail very differently, which is the point: on NTSC the whole picture shifts hue and stays shifted, while on PAL the error lands opposite on alternate lines and the decoder's delay line averages most of it back out, trading a little saturation for it. Only affects 'Analog Video Cable' modes other than RGB.",
      NULL,
      "video",
      {
         { "0",  "Off" },
         { "5",  "5 degrees" },
         { "10", "10 degrees" },
         { "25", "25 degrees" },
         { "45", "45 degrees" },
         { NULL, NULL },
      },
      "0"
   },
   {
      BEETLE_OPT(video_cable),
      "Analog Video Cable",
      NULL,
      "Simulates the cable between the console and the television, including the colour encoding and the television's decoder. 'No Simulation' switches the chain off entirely and hands the framebuffer straight to the display (default). 'RGB (SCART)' is the sharpest output the PSX could produce: the multi-out carries analog RGB, so nothing is modulated and none of the encoding artifacts below can occur - but it is still an analog wire, so it is band-limited by the console's video amplifier and the set's input stage rather than being infinitely sharp. 'S-Video' band-limits colour heavily but keeps luma and colour on separate wires, so fine detail stays clean. 'Composite' sums them onto one wire, which the decoder then has to pull apart again, costing luma detail and adding colour smearing and rainbow fringing on fine patterns. 'RF' models an external modulator - the console itself has none, only a DC jack to power one - narrowing luma further and adding the beat pattern the sound carrier makes against the colour subcarrier, which is strongest on saturated colour. Works at any internal resolution: the extra samples are resolved down before the signal is generated, so higher settings act as supersampling into the cable rather than a wider signal, and the output still carries the sub-pixel detail the decoder produces. Supported by the Vulkan and OpenGL renderers, and ignored by the Software renderer. On OpenGL the filter that removes 'hanging dots' - the fine dotted pattern along horizontal colour edges - needs GL 4.3 or GLES 3.1; on an older driver the simulation still runs, but 'Composite' and 'RF' will show those dots. Applies immediately; no restart needed.",
      NULL,
      "video",
      {
         { "off",       "No Simulation" },
         { "rgb",       "RGB (SCART)" },
         { "svideo",    "S-Video" },
         { "composite", "Composite" },
         { "rf",        "RF" },
         { NULL, NULL },
      },
      "off"
   },
   {
      BEETLE_OPT(hdr_sdr_gamma),
      "Reference Display Gamma",
      NULL,
      "Selects the display gamma the console's output is assumed to be viewed through. Used in two places: to linearise the picture before re-encoding it for HDR, and to decide what 'average' means when supersampled or multisampled samples are combined - those estimate how much light a pixel emits, so they are averaged as light rather than as stored values. This decides whether HDR lands at the same brightness the standard path did on your screen - it does not change accuracy, only the match between the two. 'BT.1886 (Gamma 2.4)' is the default and matches the frontend's own SDR-to-HDR conversion and a TV-like reference. 'Gamma 2.2' suits a PC monitor tracking sRGB's nominal gamma. 'sRGB (Piecewise)' matches how Windows composites standard content onto an HDR desktop and lifts shadow detail. If HDR looks dimmer or more contrasty than 24-bit on the same display, try 'Gamma 2.2' or 'sRGB (Piecewise)'. Has no effect on the Software renderer.",
      NULL,
      "video",
      {
         { "bt1886",  "BT.1886 (Gamma 2.4)" },
         { "gamma22", "Gamma 2.2" },
         { "srgb",    "sRGB (Piecewise)" },
         { NULL, NULL },
      },
      "bt1886"
   },
   {
      BEETLE_OPT(hdr_overbright),
      "HDR Additive Overbright",
      NULL,
      "Controls whether additive and subtractive blend sources may exceed reference white on the hardware-renderer HDR path, when 'Color Format' is set to '30-bit Color (HDR)'. On the OpenGL renderer this affects additive sources only. 'Off' clamps each source to reference white before blending (matching real hardware), so highlights only rise above white where translucent layers stack - accurate and controlled. 'On' lets bright modulated sources push additive/subtractive effects roughly twice as hard for punchier single-layer glow (lasers, lightning, flames), at the cost of accuracy. Opaque surfaces are clamped either way. No effect on the Software renderer or in 24-bit mode.",
      NULL,
      "video",
      {
         { "clamped", "Off (Reference White Sources)" },
         { "hot",     "On (Boosted Sources)" },
         { NULL, NULL },
      },
      "clamped"
   },
   {
      BEETLE_OPT(hdr_multipass),
      "HDR True Multi-Pass Blending",
      NULL,
      "Selects how subtractive semi-transparency is blended on the Vulkan HDR path, when 'Color Format' is set to '30-bit Color (HDR)'. Both settings floor the result at zero exactly as real hardware does. 'Off' uses fixed-function blending followed by a single cheap floor pass per batch - hardware-accurate at almost no cost. 'On' instead routes every subtractive primitive through the same per-primitive programmable blend path used for mask-tested draws; this additionally lets 'HDR Additive Overbright' boost subtractive sources (deeper single-layer cuts), at a per-primitive synchronisation cost that can add up in subtractive-heavy scenes such as drop shadows and screen fades. No effect on the OpenGL/Software renderers or in 24-bit mode.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
#endif
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN) || defined(HAVE_D3D9)
   {
      BEETLE_OPT(depth),
      "Internal Color Depth",
      NULL,
      "'Native (Unexpanded)' uses PS1 color limits. '16 bpp' expands the color range to full white and preserves extra shades from enhancements. '32 bpp' uses more color shades for smoother gradients. Active HDR overrides this setting.",
      NULL,
      "video",
      {
         { "native",        "Native (Unexpanded)" },
         { "16bpp(native)", "16 bpp" },
         { "32bpp",         "32 bpp" },
         { NULL, NULL },
      },
      "16bpp(native)"
   },
#endif
   {
      BEETLE_OPT(dither_mode),
      "Dithering Pattern",
      NULL,
      "'1x (Native)' keeps PS1 dither resolution; 'Internal Resolution' uses internal-resolution dithering. Disabled in HDR.",
      NULL,
      "video",
      {
         { "1x(native)",          "1x (Native)" },
         { "internal resolution", "Internal Resolution" },
         { "disabled",            NULL },
         { NULL, NULL },
      },
      "1x(native)"
   },
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN)
   {
      BEETLE_OPT(scaled_uv_offset),
      "Texture UV Offset",
      NULL,
      "Sample textures for 3D polygons at an offset for higher than 1x internal resolution. Reduces texture seams but may cause unintended graphical glitches.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "enabled"
   },
#endif
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN)
   {
      BEETLE_OPT(filter),
      "Texture Filtering",
      NULL,
      "'Nearest' emulates original hardware. 'Bilinear' and '3-Point' are smoothing filters, which reduce pixelation via blurring. 'SABR', 'xBR', and 'JINC2' are upscaling filters that may improve texture fidelity/sharpness at the expense of increased performance requirements. Only supported by the hardware renderers.",
      NULL,
      "video",
      {
         { "nearest",  "Nearest" },
         { "SABR",     NULL },
         { "xBR",      NULL },
         { "bilinear", "Bilinear" },
         { "3-point",  "3-Point" },
         { "JINC2",    NULL },
         { NULL, NULL },
      },
      "nearest"
   },
   {
      BEETLE_OPT(filter_exclude_sprite),
      "Exclude Sprites from Filtering",
      NULL,
      "Do not apply texture filtering to sprites. Prevents seams in various games with 2D sprite-rendered backgrounds. Use together with Adaptive Smoothing or another post-processing filter for best effect.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "opaque", "Opaque Only" },
         { "all", "Opaque and Semi-Transparent" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(filter_exclude_2d_polygon),
      "Exclude 2D Polygons from Filtering",
      NULL,
      "Do not apply texture filtering to 2D polygons. 2D polygons are detected with a heuristic and there may be glitches. Use together with Adaptive Smoothing or another post-processing filter for best effect.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "opaque", "Opaque Only" },
         { "all", "Opaque and Semi-Transparent" },
         { NULL, NULL },
      },
      "disabled"
   },
#endif
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN) || defined(HAVE_D3D9)
   {
      BEETLE_OPT(adaptive_smoothing),
      "Adaptive Smoothing",
      NULL,
      "Smooth out 2D artwork and UI elements without blurring 3D rendered objects. Has an effect above 1x internal resolution. Supported by all hardware renderers but Direct3D 9.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(super_sampling),
      "Supersampling (Downsample to Native Resolution)",
      NULL,
      "Downsample rendered content from upscaled internal resolution down to native resolution. Combining this with higher internal resolution multipliers allows for games to be displayed with anti-aliased 3D objects at native low resolution. Produces best results when applied to titles that mix 2D and 3D elements (e.g. 3D characters on pre-rendered backgrounds), and works well in conjunction with CRT shaders. Supported by all hardware renderers. Note: 'Dithering Pattern' is recommended to be disabled when enabling this option.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(msaa),
      "Multi-Sampled Anti Aliasing",
      NULL,
      "MSAA improves the appearance of 3D objects. Supported by the Vulkan, Direct3D, Metal and desktop OpenGL renderers.",
      NULL,
      "video",
      {
         { "1x",  NULL },
         { "2x",  NULL },
         { "4x",  NULL },
         { "8x",  NULL },
         { "16x", NULL },
         { NULL, NULL },
      },
      "1x"
   },
   {
      BEETLE_OPT(mdec_yuv),
      "MDEC YUV Chroma Filter",
      NULL,
      "Improve the quality of FMV playback by reducing 'macroblocking' artifacts (squares/jagged edges). Supported by the OpenGL, Vulkan, Direct3D and Metal renderers.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(track_textures),
      "Track Textures",
      NULL,
      "Prerequisite for texture dumping and replacement. Will probably crash in most games.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
#ifdef TEXTURE_DUMPING_ENABLED
   {
      BEETLE_OPT(dump_textures),
      "Dump Textures",
      NULL,
      "Dump used textures to <cd>-texture-dump/",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(hd_dump_mode),
      "HD Dump Mode",
      NULL,
      "How dumped textures are laid out (experimental). 'Upload-rect' (default) dumps each tracked upload to <cd>-texture-dump/ (matches stock Beetle). 'Page-aligned' dumps whole VRAM texture pages to <cd>-texture-dump-pages/ for cleaner tiles. 'Both' dumps to both folders simultaneously, so a single playthrough collects both pack types (folders stay separate; pick which to edit afterwards). Page packs are NOT interchangeable with upload-rect packs (the hash covers a different region).",
      NULL,
      "video",
      {
         { "upload_rect",  "Upload-rect (match master)" },
         { "page_aligned", "Page-aligned (experimental)" },
         { "both",         "Both (dump to both folders)" },
         { NULL, NULL },
      },
      "upload_rect"
   },
#endif
   {
      BEETLE_OPT(replace_textures),
      "Replace Textures",
      NULL,
      "Replace textures using HD versions from <cd>-texture-replacements/",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(texture_directory),
      "HD Texture Folder",
      NULL,
      "Where texture dump and replacement folders are kept. 'Content directory' (default) keeps them next to the game image (current behaviour). 'System directory' / 'Save directory' put them under RetroArch's configured System or Save folder instead - one central location for every game's packs (set those paths in Settings > Directory). Each game still gets its own '<name>-texture-dump' / '-replacements' subfolder, so games never collide. Changing this re-scans replacements from the new folder.",
      NULL,
      "video",
      {
         { "content", "Content directory (default)" },
         { "system",  "System directory" },
         { "save",    "Save directory" },
         { NULL, NULL },
      },
      "content"
   },
   {
      BEETLE_OPT(hd_replacement_mode),
      "HD Replacement Mode",
      NULL,
      "Where replacement textures are looked up (experimental). 'Upload-rect' (default) matches per-upload textures from <cd>-texture-replacements/ (matches stock Beetle). 'Page-aligned' matches whole VRAM pages from <cd>-texture-replacements-pages/. Independent of HD Dump Mode; page packs are NOT interchangeable with upload-rect packs.",
      NULL,
      "video",
      {
         { "upload_rect",  "Upload-rect (match master)" },
         { "page_aligned", "Page-aligned (experimental)" },
         { NULL, NULL },
      },
      "upload_rect"
   },
   {
      BEETLE_OPT(hd_replacement_fallback),
      "HD Replacement Cross-Mode Fallback",
      NULL,
      "On an HD texture miss in the active HD Replacement Mode, also check the OTHER mode's folder before falling back to native. Works both ways: an upload-rect pack can fill gaps from a page-aligned pack and vice-versa, without converting packs. Best with the Lazy caching method.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(reduce_palette_range),
      "HD Reduce Palette Range",
      NULL,
      "Opt-in. When dumping/replacing HD textures, hash only the palette (CLUT) entries the texture actually uses instead of the whole CLUT. This makes a texture's hash ignore unused palette entries that games often leave as garbage or rewrite over time, so one replacement keeps matching across those variations - fewer dumps and far better match coverage (most useful for 8bpp textures). Filenames are unchanged in format and remain loadable; old full-palette packs still match with this enabled (the matcher falls back to the full-palette hash when no reduced file is present). Applies to both the upload-rect and page-aligned paths. Re-dump a game to benefit.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(hd_caching_method),
      "HD Texture Caching Method",
      NULL,
      "How HD replacement textures are loaded. 'Eager' prefetches all palette variants of a texture when it is uploaded (matches stock Beetle). 'Lazy' loads each texture+palette only when first drawn, in the background (leaner; brief pop-in possible on first use). 'Lazy (synchronous)' also loads on first use but blocks the renderer until ready (no pop-in, but may briefly stutter when many new textures appear at once). Both use the VRAM/RAM caches and budgets below.",
      NULL,
      "video",
      {
         { "eager",     "Eager (match master)" },
         { "lazy",      "Lazy (async, on demand)" },
         { "lazy_sync", "Lazy (synchronous, no pop-in)" },
         { NULL, NULL },
      },
      "eager"
   },
   {
      BEETLE_OPT(hd_cache_vram_budget),
      "HD Texture VRAM Cache Budget",
      NULL,
      "Maximum VRAM used to keep uploaded HD replacement textures resident. Higher keeps more textures ready (smoother) but can exhaust VRAM on smaller GPUs and cause slowdown; lower it if you see stutter. Only used with Replace Textures.",
      NULL,
      "video",
      {
         { "256",  "256 MB" },
         { "512",  "512 MB" },
         { "1024", "1 GB" },
         { "1536", "1.5 GB" },
         { "2048", "2 GB" },
         { "3072", "3 GB" },
         { "4096", "4 GB" },
         { "6144", "6 GB" },
         { "8192", "8 GB" },
         { NULL, NULL },
      },
      "3072"
   },
   {
      BEETLE_OPT(hd_cache_ram_budget),
      "HD Texture RAM Cache Budget",
      NULL,
      "Maximum system RAM used to keep decoded HD replacement textures, so they don't have to be re-read from disk. Only used with Replace Textures.",
      NULL,
      "video",
      {
         { "256",  "256 MB" },
         { "512",  "512 MB" },
         { "1024", "1 GB" },
         { "2048", "2 GB" },
         { "4096", "4 GB" },
         { "8192", "8 GB" },
         { NULL, NULL },
      },
      "2048"
   },
#endif
   {
      BEETLE_OPT(pgxp_mode),
      "PGXP Operation Mode",
      NULL,
      "Render 3D objects with subpixel precision, minimizing distortion and jitter of 3D objects seen on original hardware due to the usage of fixed point vertex coordinates. 'Memory Only' mode has minimal compatibility issues and is recommended for general use. 'Memory + CPU (Buggy)' mode can reduce jitter even further but has high performance requirements and may cause various geometry errors.",
      NULL,
      "pgxp",
      {
         { "disabled",     NULL },
         { "memory only",  "Memory Only" },
         { "memory + CPU", "Memory + CPU (Buggy)" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(pgxp_2d_tol),
      "PGXP 2D Geometry Tolerance",
      NULL,
      "Hide more glaring errors in PGXP operations: the value specifies the tolerance in which PGXP values will be kept in case of geometries without proper depth information.",
      NULL,
      "pgxp",
      {
         { "disabled", NULL },
         { "0px", NULL },
         { "1px", NULL },
         { "2px", NULL },
         { "3px", NULL },
         { "4px", NULL },
         { "5px", NULL },
         { "6px", NULL },
         { "7px", NULL },
         { "8px", NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(pgxp_nclip),
      "PGXP Primitive Culling",
      NULL,
      "Use PGXP's NCLIP implementation. Improves appearance by reducing holes in geometries with PGXP coordinates. Known to cause some games to lock up in various circumstances.",
      NULL,
      "pgxp",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN)
   {
      BEETLE_OPT(pgxp_vertex),
      "PGXP Vertex Cache",
      NULL,
      "Cache PGXP-enhanced vertex positions for re-use across polygon draws. Can potentially improve object alignment and reduce visible seams when rendering textures, but false positives when querying the cache may produce graphical glitches. It is currently recommended to leave this option disabled. This option is applied only when PGXP Operation Mode is enabled. Only supported by the hardware renderers.",
      NULL,
      "pgxp",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
#endif
   {
      BEETLE_OPT(pgxp_texture),
      "PGXP Perspective Correct Texturing",
      NULL,
      "Replace native PSX affine texture mapping with perspective correct texture mapping. Eliminates position-dependent distortion and warping of textures, resulting in properly aligned textures. This option is applied only when PGXP Operation Mode is enabled. Supported by the hardware renderers and the software renderer.",
      NULL,
      "pgxp",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(pgxp_depth_buffer),
      "PGXP Depth Buffer (Restart)",
      NULL,
      "Preserve matching transform precision and test opaque textured 3D geometry against PGXP depth with the hardware renderers. Can reduce overlapping polygons and disappearing surfaces. Transparent and 2D drawing retain their normal order. Requires PGXP Perspective Correct Texturing. May affect games that rely on polygon drawing order.",
      NULL,
      "pgxp",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(display_internal_fps),
      "Display Internal FPS",
      NULL,
      "Display the internal frame rate at which the emulated PlayStation system is rendering content. Note: Requires onscreen notifications to be enabled in the libretro frontend.",
      NULL,
      "osd",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(display_osd),
      "Display OSD Messages",
      NULL,
      "Display OSD messages generated by the core.",
      NULL,
      "osd",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "enabled"
   },
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN)
   {
      BEETLE_OPT(display_vram),
      "Display Full VRAM (Debug)",
      NULL,
      "Visualize the entire emulated console's VRAM. Only supported by the OpenGL and Vulkan hardware renderers. Note: This is for debugging purposes, and should normally be disabled.",
      NULL,
      "osd",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
#endif
   {
      BEETLE_OPT(analog_calibration),
      "Analog Self-Calibration",
      NULL,
      "Enable dynamic calibration of analog inputs when the device is set to DualShock, Analog Controller, Analog Joystick, or neGcon. Maximum registered input values are monitored in real time and used to scale analog coordinates passed to the emulator. This should be used for games such as Mega Man Legends 2 that expect larger values than what modern controllers provide. For best results, analog sticks should be rotated at full extent to tune the calibration algorithm each time content is loaded.",
      NULL,
      "input",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(analog_toggle),
      "DualShock Analog Mode Toggle",
      NULL,
      "When the input device type is DualShock, this option allows the emulated DualShock to be toggled between DIGITAL and ANALOG mode like original hardware. Mode can also be toggled by using the selected button combination.",
      NULL,
      "input",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { "enabled-analog", "Default-Analog" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(analog_toggle_combo),
      "DualShock Analog Mode Combo",
      NULL,
      "The button combination that will be used to toggle between DIGITAL and ANALOG mode for the emulated DualShock.",
      NULL,
      "input",
      {
         { "l1+l2+r1+r2+start+select", "L1 + L2 + R1 + R2 + Start + Select" },
         { "l1+r1+select",             "L1 + R1 + Select" },
         { "l1+r1+start",              "L1 + R1 + Start" },
         { "l1+r1+l3",                 "L1 + R1 + L3" },
         { "l1+r1+r3",                 "L1 + R1 + R3" },
         { "l2+r2+select",             "L2 + R2 + Select" },
         { "l2+r2+start",              "L2 + R2 + Start" },
         { "l2+r2+l3",                 "L2 + R2 + L3" },
         { "l2+r2+r3",                 "L2 + R2 + R3" },
         { "l3+r3",                    "L3 + R3" },
         { NULL, NULL },
      },
      "l1+r1+select"
   },
   {
      BEETLE_OPT(analog_toggle_hold),
      "DualShock Analog Mode Combo Hold Delay",
      NULL,
      "Hold time for the analog mode combo buttons.",
      NULL,
      "input",
      {
         { "0", "0 Second Delay" },
         { "1", "1 Second Delay" },
         { "2", "2 Second Delay" },
         { "3", "3 Second Delay" },
         { "4", "4 Second Delay" },
         { "5", "5 Second Delay" },
         { NULL, NULL },
      },
      "1"
   },
   {
      BEETLE_OPT(enable_multitap_port1),
      "Multitap on Port 1",
      NULL,
      "Enable multitap functionality on port 1.",
      NULL,
      "input",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(enable_multitap_port2),
      "Multitap on Port 2",
      NULL,
      "Enable multitap functionality on port 2.",
      NULL,
      "input",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(gun_input_mode),
      "Gun Input Mode",
      NULL,
      "Use mouse-controlled 'Light Gun' or 'Touchscreen' input when device type is set to 'Guncon/G-Con 45' or 'Justifier'.",
      NULL,
      "input",
      {
         { "lightgun",    "Light Gun" },
         { "touchscreen", "Touchscreen" },
         { NULL, NULL },
      },
      "lightgun"
   },
   // Shouldn't the gun_input_mode just be Mouse vs. Touchscreen?
   {
      BEETLE_OPT(gun_cursor),
      "Gun Cursor",
      NULL,
      "Draw a cursor on screen while using the 'Guncon/G-Con 45' and 'Justifier' input device types.",
      NULL,
      "input",
      {
         { "off",   "disabled" },
         { "cross", "Cross" },
         { "dot",   "Dot" },
         { NULL, NULL },
      },
      "cross"
   },
   {
      BEETLE_OPT(crosshair_color_p1),
      "Gun Crosshair Color: Port 1",
      NULL,
      "Light gun crosshair color for port 1.",
      NULL,
      "input",
      {
         { "red",    "Red" },
         { "blue",   "Blue" },
         { "green",  "Green" },
         { "orange", "Orange" },
         { "yellow", "Yellow" },
         { "cyan",   "Cyan" },
         { "pink",   "Pink" },
         { "purple", "Purple" },
         { "black",  "Black" },
         { "white",  "White" },
         { NULL, NULL },
      },
      "red"
   },
   {
      BEETLE_OPT(crosshair_color_p2),
      "Gun Crosshair Color: Port 2",
      NULL,
      "Light gun crosshair color for port 2.",
      NULL,
      "input",
      {
         { "blue",   "Blue" },
         { "red",    "Red" },
         { "green",  "Green" },
         { "orange", "Orange" },
         { "yellow", "Yellow" },
         { "cyan",   "Cyan" },
         { "pink",   "Pink" },
         { "purple", "Purple" },
         { "black",  "Black" },
         { "white",  "White" },
         { NULL, NULL },
      },
      "blue"
   },
   {
      BEETLE_OPT(mouse_sensitivity),
      "Mouse Sensitivity",
      NULL,
      "Responsiveness of the 'Mouse' input device type.",
      NULL,
      "input",
      {
         { "5%",   NULL },
         { "10%",  NULL },
         { "15%",  NULL },
         { "20%",  NULL },
         { "25%",  NULL },
         { "30%",  NULL },
         { "35%",  NULL },
         { "40%",  NULL },
         { "45%",  NULL },
         { "50%",  NULL },
         { "55%",  NULL },
         { "60%",  NULL },
         { "65%",  NULL },
         { "70%",  NULL },
         { "75%",  NULL },
         { "80%",  NULL },
         { "85%",  NULL },
         { "90%",  NULL },
         { "95%",  NULL },
         { "100%", NULL },
         { "105%", NULL },
         { "110%", NULL },
         { "115%", NULL },
         { "120%", NULL },
         { "125%", NULL },
         { "130%", NULL },
         { "135%", NULL },
         { "140%", NULL },
         { "145%", NULL },
         { "150%", NULL },
         { "155%", NULL },
         { "160%", NULL },
         { "165%", NULL },
         { "170%", NULL },
         { "175%", NULL },
         { "180%", NULL },
         { "185%", NULL },
         { "190%", NULL },
         { "195%", NULL },
         { "200%", NULL },
         { NULL, NULL },
      },
      "100%"
   },
   {
      BEETLE_OPT(negcon_response),
      "neGcon Twist Response",
      NULL,
      "Left analog stick response type when simulating the 'twist' action of emulated 'neGcon' input devices. Analog stick displacement may be mapped to neGcon rotation angle either linearly, quadratically or cubically. 'Quadratic' allows for greater precision than 'Linear' when making small movements. 'Cubic' further increases small movement precision, but 'exaggerates' larger movements. Note: 'Linear' is only recommended when using racing wheel peripherals. Conventional controllers implement analog input in a manner fundamentally different from the neGcon 'twist' mechanism, such that linear mapping over-amplifies small movements, impairing fine control. In most cases, 'Quadratic' provides the closest approximation of real hardware.",
      NULL,
      "input",
      {
         { "linear",    "Linear" },
         { "quadratic", "Quadratic" },
         { "cubic",     "Cubic" },
         { NULL, NULL },
      },
      "linear"
   },
   {
      BEETLE_OPT(negcon_deadzone),
      "neGcon Twist Deadzone",
      NULL,
      "Left analog stick deadzone when simulating the 'twist' action of emulated 'neGcon' input devices. Used to eliminate controller drift. Note: Most neGcon-compatible titles provide in-game options for setting a 'twist' deadzone value. To avoid loss of precision, the in-game deadzone should *always* be set to zero. Any required adjustments should *only* be applied via this core option. This is particularly important when 'neGcon Twist Response' is set to 'Quadratic' or 'Cubic'.",
      NULL,
      "input",
      {
         { "0%",  NULL },
         { "5%",  NULL },
         { "10%", NULL },
         { "15%", NULL },
         { "20%", NULL },
         { "25%", NULL },
         { "30%", NULL },
         { NULL, NULL },
      },
      "0%"
   },
   {
      BEETLE_OPT(use_mednafen_memcard0_method),
      "Memory Card Method",
      NULL,
      "Save data format used for the left memory card slot. 'Mednafen' may be used for compatibility with the stand-alone version of Mednafen. When used with Beetle PSX, Libretro (.srm) and Mednafen (.mcr) saves have internally identical formats and can be converted between one another via renaming. Restart required.",
      NULL,
      "memcards",
      {
         { "libretro", "Libretro" },
         { "mednafen", "Mednafen" },
         { NULL, NULL },
      },
      "libretro"
   },
   {
      BEETLE_OPT(enable_memcard1),
      "Memory Card Slot 2",
      NULL,
      "Emulate a second memory card in the right memory card slot. Note: Some games require this option to be disabled for correct operation (e.g. Codename Tenka). Note: Memory Card Slot 2 uses the Mednafen (.mcr) save format. Restart required.",
      NULL,
      "memcards",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(shared_memory_cards),
      "Shared Memory Cards",
      NULL,
      "Use shared memory cards instead of separate cards for each content. Note: if 'Memory Card Method' is set to 'Libretro', only memory card slot 2 will be affected. Restart required.",
      NULL,
      "memcards",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(memcard_left_index),
      "Memory Card Slot 1 Index",
      NULL,
      "Memory card currently loaded in the left slot. This option will only work if Memory Card Method is set to Mednafen.",
      NULL,
      "memcards",
      {
         { "0",  "0 (Default)" },
         { "1",  NULL },
         { "2",  NULL },
         { "3",  NULL },
         { "4",  NULL },
         { "5",  NULL },
         { "6",  NULL },
         { "7",  NULL },
         { "8",  NULL },
         { "9",  NULL },
         { "10", NULL },
         { "11", NULL },
         { "12", NULL },
         { "13", NULL },
         { "14", NULL },
         { "15", NULL },
         { "16", NULL },
         { "17", NULL },
         { "18", NULL },
         { "19", NULL },
         { "20", NULL },
         { "21", NULL },
         { "22", NULL },
         { "23", NULL },
         { "24", NULL },
         { "25", NULL },
         { "26", NULL },
         { "27", NULL },
         { "28", NULL },
         { "29", NULL },
         { "30", NULL },
         { "31", NULL },
         { "32", NULL },
         { "33", NULL },
         { "34", NULL },
         { "35", NULL },
         { "36", NULL },
         { "37", NULL },
         { "38", NULL },
         { "39", NULL },
         { "40", NULL },
         { "41", NULL },
         { "42", NULL },
         { "43", NULL },
         { "44", NULL },
         { "45", NULL },
         { "46", NULL },
         { "47", NULL },
         { "48", NULL },
         { "49", NULL },
         { "50", NULL },
         { "51", NULL },
         { "52", NULL },
         { "53", NULL },
         { "54", NULL },
         { "55", NULL },
         { "56", NULL },
         { "57", NULL },
         { "58", NULL },
         { "59", NULL },
         { "60", NULL },
         { "61", NULL },
         { "62", NULL },
         { "63", NULL },
         { NULL, NULL },
      },
      "0"
   },
   {
      BEETLE_OPT(memcard_right_index),
      "Memory Card Slot 2 Index",
      NULL,
      "Memory card currently loaded in the right slot. This option will only work if Memory Card Slot 2 is enabled.",
      NULL,
      "memcards",
      {
         { "0",  NULL },
         { "1",  "1 (Default)" },
         { "2",  NULL },
         { "3",  NULL },
         { "4",  NULL },
         { "5",  NULL },
         { "6",  NULL },
         { "7",  NULL },
         { "8",  NULL },
         { "9",  NULL },
         { "10", NULL },
         { "11", NULL },
         { "12", NULL },
         { "13", NULL },
         { "14", NULL },
         { "15", NULL },
         { "16", NULL },
         { "17", NULL },
         { "18", NULL },
         { "19", NULL },
         { "20", NULL },
         { "21", NULL },
         { "22", NULL },
         { "23", NULL },
         { "24", NULL },
         { "25", NULL },
         { "26", NULL },
         { "27", NULL },
         { "28", NULL },
         { "29", NULL },
         { "30", NULL },
         { "31", NULL },
         { "32", NULL },
         { "33", NULL },
         { "34", NULL },
         { "35", NULL },
         { "36", NULL },
         { "37", NULL },
         { "38", NULL },
         { "39", NULL },
         { "40", NULL },
         { "41", NULL },
         { "42", NULL },
         { "43", NULL },
         { "44", NULL },
         { "45", NULL },
         { "46", NULL },
         { "47", NULL },
         { "48", NULL },
         { "49", NULL },
         { "50", NULL },
         { "51", NULL },
         { "52", NULL },
         { "53", NULL },
         { "54", NULL },
         { "55", NULL },
         { "56", NULL },
         { "57", NULL },
         { "58", NULL },
         { "59", NULL },
         { "60", NULL },
         { "61", NULL },
         { "62", NULL },
         { "63", NULL },
         { NULL, NULL },
      },
      "1"
   },
   {
      BEETLE_OPT(line_render),
      "Line-to-Quad Hack",
      NULL,
      "Some games (e.g. Doom, Hexen, Soul Blade, etc.) draw horizontal lines by stretching single-pixel-high triangles across the screen, which are rasterized as a row of pixels on original hardware. This hack detects these small triangles and converts them to quads as required, allowing them to be displayed properly on the hardware renderers and at upscaled internal resolutions. 'Aggressive' is required for some titles (e.g. Dark Forces, Duke Nukem) but may otherwise introduce graphical glitches. Leave at 'Default' if unsure.",
      NULL,
      "hacks",
      {
         { "default",    "Default" },
         { "aggressive", "Aggressive" },
         { "disabled",   NULL },
         { NULL, NULL },
      },
      "default"
   },
   {
      BEETLE_OPT(widescreen_hint),
      "Widescreen (Hint)",
      NULL,
      "Shows games wider at the chosen aspect ratio. A game with a widescreen patch of its own in the Patch Manager uses it where that patch's Widescreen is set to Auto; any other game is widened by the Widescreen Mode Hack, which renders 3D content anamorphically and stretches 2D elements horizontally. See Widescreen Mode Type.",
      NULL,
      "hacks",
      {
         { "disabled",        "OFF" },
         { "enabled (16:9)",  NULL },
         { "enabled (16:10)", NULL },
         { "enabled (21:9)",  NULL },
         { "enabled (32:9)",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(widescreen_mode_type),
      "Widescreen Mode Type",
      NULL,
      "How Widescreen (Hint) widens a game. Auto uses the game's own widescreen patch where the Patch Manager has one, and the Widescreen Mode Hack for any other game. Hack uses the Widescreen Mode Hack for every game, but for one whose widescreen patch is set to an aspect ratio of its own.",
      NULL,
      "hacks",
      {
         { "auto", "Auto" },
         { "hack", "Hack" },
         { NULL, NULL },
      },
      "auto"
   },
   {
      BEETLE_OPT(spu_silent_voice),
      "SPU Silent Voice Optimization",
      NULL,
      "Skip the per-sample processing of voices whose envelope has fully released. Audio output is identical; the optimization automatically disables itself while the SPU IRQ is in use. Saves roughly 5-10% of frame time. Disable for fully accurate SPU register state.",
      NULL,
      "hacks",
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL },
      },
      "enabled"
   },
#if defined(HAVE_LIGHTREC)
   {
      BEETLE_OPT(cpu_dynarec),
      "CPU Dynarec",
      NULL,
      "Dynamically recompile CPU instructions to native instructions. Much faster than interpreter, but CPU timing is less accurate, and may have bugs.",
      NULL,
      "hacks",
      {
         { "disabled", "Disabled (Beetle Interpreter)" },
         { "execute",  "Max Performance" },
         { "run_interpreter", "Lightrec Interpreter" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(dynarec_invalidate),
      "Dynarec Code Invalidation",
      NULL,
      "Some games require 'Full' invalidation, some require 'DMA Only'.",
      NULL,
      "hacks",
      {
         { "full", "Full" },
         { "dma",  "DMA Only (Slightly Faster)" },
         { NULL, NULL },
      },
      "full"
   },
   {
      BEETLE_OPT(dynarec_op_cycles),
      "Dynarec Cycles Per Instruction",
      NULL,
      "Cycles the dynarec charges per CPU instruction. '2' is faster, but the emulated CPU appears half-speed to games that pace themselves against it - set '1' for games whose CD streaming stalls or hangs under the dynarec (e.g. Parasite Eve 2). The '1' setting charges memory accesses two cycles and everything else one, close to the real CPU.",
      NULL,
      "hacks",
      {
         { "2", "2 (Default)" },
         { "1", "1 (Accurate, Fixes Parasite Eve 2 etc.)" },
         { NULL, NULL },
      },
      "2"
   },
   {
      BEETLE_OPT(dynarec_eventcycles),
      "Dynarec DMA/GPU/MDEC/Timer Event Cycles",
      NULL,
      "Max cycles run by CPU before a GPU/DMA/MDEC/Timer Update is checked, higher number will be faster, has much less impact on beetle interpreter than dynarec.",
      NULL,
      "hacks",
      {
         { "128",  "128 (Default)" },
         { "256",  NULL },
         { "384",  NULL },
         { "512",  NULL },
         { "640",  NULL },
         { "768",  NULL },
         { "896",  NULL },
         { "1024", NULL },
         { "1152", NULL },
         { "1280", NULL },
         { "1408", NULL },
         { "1536", NULL },
         { "1664", NULL },
         { "1792", NULL },
         { "1920", NULL },
         { "2048", NULL },
         { NULL, NULL },
      },
      "128"
   },
   {
      BEETLE_OPT(dynarec_spu_samples),
      "Dynarec SPU Samples",
      NULL,
      "Max SPU samples to run before a SPU Update is checked, higher number will be faster, but will cause sound glitches in some games with anything other than 1.",
      NULL,
      "hacks",
      {
         { "1",  "1 (Default)" },
         { "4",  NULL },
         { "16", NULL },
         { NULL, NULL },
      },
      "1"
   },
   {
      BEETLE_OPT(dynarec_spgp_opt),
      "Dynarec SP GP Hit RAM Optimization",
      NULL,
      "Enabled will generate faster code, but potentially crash, by assuming sp and gp registers always point to ram, disabled is more widely compatible",
      NULL,
      "hacks",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
#endif
   {
      BEETLE_OPT(compatibility_settings),
      "Compatibility Settings",
      NULL,
      "Apply compatibility settings per game and per setting. Disable to allow user-selected settings to override them.",
      NULL,
      "hacks",
      {
         { "enabled",  "Enabled (Recommended)" },
         { "disabled", "Disabled (Allow Overrides)" },
         { NULL, NULL },
      },
      "enabled"
   },
   {
      BEETLE_OPT(core_timing_fps),
      "Core-Reported FPS Timing",
      NULL,
      "Automatic Toggling allows the core to switch between progressive and interlaced rates.",
      NULL,
      "video",
      {
         { "auto_toggle",       "Automatic Toggling" },
         { "force_progressive", "Force Progressive Rate" },
         { "force_interlaced",  "Force Interlaced Rate" },
      },
      "auto_toggle"
   },
   {
      BEETLE_OPT(deinterlacer),
      "Deinterlace Method",
      NULL,
      "'Weave' shows both fields on the same frame for full high resolution still image, 'Bob' sacrificies resolution clarity for motion clarity. 'Bob (Offset)' is Bob with the current field doubled into the full surface height with a one-line offset between fields, preserving the libretro output resolution while keeping Bob-style smooth motion. 'FastMAD (Motion Adaptive)' weaves still pixels and vertically-interpolates moving pixels per-pixel, full output height with neither weave's comb on motion nor bob's halved resolution. 'Off' makes the software renderer match the hardware (Vulkan/OpenGL) renderer behaviour by rasterising to all VRAM lines every frame and deferring scanout to the end of the frame, eliminating comb-on-motion in interlaced games. Note: programs that DMA to VRAM during scanout (some demos using >512-line PAL framebuffer-wrap tricks), or that update moving sprites via CPU-to-VRAM image transfers tied to the displayed field (e.g. Pro Pinball), may show stale rows or sprite ghosting under 'Off'; use 'Weave', 'Bob', 'Bob (Offset)', or 'FastMAD' for those.",
      NULL,
      "video",
      {
         { "weave",      "Weave" },
         { "bob",        "Bob" },
         { "bob_offset", "Bob (Offset)" },
         { "fastmad",    "FastMAD (Motion Adaptive)" },
         { "off",        "Off" },
         { NULL, NULL },
      },
      "weave"
   },
   {
      BEETLE_OPT(frame_duping),
      "Frame Duping",
      NULL,
      "Let the frontend repeat the previous frame when the game has nothing new to display, instead of the core sending it again. With the frontend's 'Skip Duplicate Frames', those repeats are not presented, so the display receives the game's own frame rate (for frame generation and interpolation tools).",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(pal_video_timing_override),
      "PAL Video Timing Override",
      NULL,
      "Due to different standards, PAL games often appear slowed down compared to the American or Japanese NTSC releases. This option can be used to override PAL timings in order to attempt to run these games with the NTSC framerate.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(aspect_ratio),
      "Core Aspect Ratio",
      NULL,
      "This setting is ignored when the Widescreen Mode Hack or Display Full VRAM options are enabled.",
      NULL,
      "video",
      {
         { "corrected", "Corrected" },
         { "uncorrected", "Uncorrected" },
         { "4:3",  "Force 4:3" },
         { "ntsc", "Force NTSC" },
         { "16:9", "Force 16:9" },
      },
      "corrected"
   },
   {
      BEETLE_OPT(crop_overscan),
      "Crop Overscan",
      NULL,
      "Full native image or no borders.",
      NULL,
      "video",
      {
         { "disabled", "Disabled" },
         { "static",   "Horizontal" },
         { "smart",    "Horizontal + Vertical" },
         { NULL, NULL },
      },
      "smart"
   },
   {
      BEETLE_OPT(image_crop),
      "Additional Cropping",
      NULL,
      "Reduce the width of the cropped image by the specified number of pixels.",
      NULL,
      "video",
      {
         { "disabled", "0" },
         { "1px",      NULL },
         { "2px",      NULL },
         { "3px",      NULL },
         { "4px",      NULL },
         { "5px",      NULL },
         { "6px",      NULL },
         { "7px",      NULL },
         { "8px",      NULL },
         { "9px",      NULL },
         { "10px",     NULL },
         { "11px",     NULL },
         { "12px",     NULL },
         { "13px",     NULL },
         { "14px",     NULL },
         { "15px",     NULL },
         { "16px",     NULL },
         { "17px",     NULL },
         { "18px",     NULL },
         { "19px",     NULL },
         { "20px",     NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      BEETLE_OPT(image_offset),
      "Offset Cropped Image",
      NULL,
      "Offset horizontally to the right (positive) or left (negative) by the specified number of pixels. May be used to correct alignment issues. Only supported by the software renderer.",
      NULL,
      "video",
      {
         { "-12px",    NULL },
         { "-11px",    NULL },
         { "-10px",    NULL },
         { "-9px",     NULL },
         { "-8px",     NULL },
         { "-7px",     NULL },
         { "-6px",     NULL },
         { "-5px",     NULL },
         { "-4px",     NULL },
         { "-3px",     NULL },
         { "-2px",     NULL },
         { "-1px",     NULL },
         { "disabled", "0" },
         { "+1px",     NULL },
         { "+2px",     NULL },
         { "+3px",     NULL },
         { "+4px",     NULL },
         { "+5px",     NULL },
         { "+6px",     NULL },
         { "+7px",     NULL },
         { "+8px",     NULL },
         { "+9px",     NULL },
         { "+10px",    NULL },
         { "+11px",    NULL },
         { "+12px",    NULL },
         { NULL, NULL },
      },
      "disabled"
   },
#if defined(HAVE_OPENGL) || defined(HAVE_OPENGLES) || defined(HAVE_VULKAN)
   {
      BEETLE_OPT(image_offset_cycles),
      "Horizontal Image Offset (GPU Cycles)",
      NULL,
      "Positive values move image to the right, negative values move image to the left. Only supported by the hardware renderers.",
      NULL,
      "video",
      {
         { "-40",      NULL },
         { "-39",      NULL },
         { "-38",      NULL },
         { "-37",      NULL },
         { "-36",      NULL },
         { "-35",      NULL },
         { "-34",      NULL },
         { "-33",      NULL },
         { "-32",      NULL },
         { "-31",      NULL },
         { "-30",      NULL },
         { "-29",      NULL },
         { "-28",      NULL },
         { "-27",      NULL },
         { "-26",      NULL },
         { "-25",      NULL },
         { "-24",      NULL },
         { "-23",      NULL },
         { "-22",      NULL },
         { "-21",      NULL },
         { "-20",      NULL },
         { "-19",      NULL },
         { "-18",      NULL },
         { "-17",      NULL },
         { "-16",      NULL },
         { "-15",      NULL },
         { "-14",      NULL },
         { "-13",      NULL },
         { "-12",      NULL },
         { "-11",      NULL },
         { "-10",      NULL },
         { "-9",       NULL },
         { "-8",       NULL },
         { "-7",       NULL },
         { "-6",       NULL },
         { "-5",       NULL },
         { "-4",       NULL },
         { "-3",       NULL },
         { "-2",       NULL },
         { "-1",       NULL },
         { "0",        "0" },
         { "+1",       NULL },
         { "+2",       NULL },
         { "+3",       NULL },
         { "+4",       NULL },
         { "+5",       NULL },
         { "+6",       NULL },
         { "+7",       NULL },
         { "+8",       NULL },
         { "+9",       NULL },
         { "+10",      NULL },
         { "+11",      NULL },
         { "+12",      NULL },
         { "+13",      NULL },
         { "+14",      NULL },
         { "+15",      NULL },
         { "+16",      NULL },
         { "+17",      NULL },
         { "+18",      NULL },
         { "+19",      NULL },
         { "+20",      NULL },
         { "+21",      NULL },
         { "+22",      NULL },
         { "+23",      NULL },
         { "+24",      NULL },
         { "+25",      NULL },
         { "+26",      NULL },
         { "+27",      NULL },
         { "+28",      NULL },
         { "+29",      NULL },
         { "+30",      NULL },
         { "+31",      NULL },
         { "+32",      NULL },
         { "+33",      NULL },
         { "+34",      NULL },
         { "+35",      NULL },
         { "+36",      NULL },
         { "+37",      NULL },
         { "+38",      NULL },
         { "+39",      NULL },
         { "+40",      NULL },
         { NULL, NULL},
      },
      "0"
   },
#endif
   {
      BEETLE_OPT(initial_scanline),
      "Initial Scan Line - NTSC",
      NULL,
      "First displayed scan line when running NTSC content. Values greater than zero will reduce the height of output images by cropping pixels from the topmost edge. May be used to counteract letterboxing.",
      NULL,
      "video",
      {
         { "0",  "0 (Default)" },
         { "1",  NULL },
         { "2",  NULL },
         { "3",  NULL },
         { "4",  NULL },
         { "5",  NULL },
         { "6",  NULL },
         { "7",  NULL },
         { "8",  NULL },
         { "9",  NULL },
         { "10", NULL },
         { "11", NULL },
         { "12", NULL },
         { "13", NULL },
         { "14", NULL },
         { "15", NULL },
         { "16", NULL },
         { "17", NULL },
         { "18", NULL },
         { "19", NULL },
         { "20", NULL },
         { "21", NULL },
         { "22", NULL },
         { "23", NULL },
         { "24", NULL },
         { "25", NULL },
         { "26", NULL },
         { "27", NULL },
         { "28", NULL },
         { "29", NULL },
         { "30", NULL },
         { "31", NULL },
         { "32", NULL },
         { "33", NULL },
         { "34", NULL },
         { "35", NULL },
         { "36", NULL },
         { "37", NULL },
         { "38", NULL },
         { "39", NULL },
         { "40", NULL },
         { NULL, NULL },
      },
      "0"
   },
   {
      BEETLE_OPT(last_scanline),
      "Last Scan Line - NTSC",
      NULL,
      "Last displayed scan line when running NTSC content. Values less than 239 will reduce the height of output images by cropping pixels from the bottommost edge. May be used to counteract letterboxing.",
      NULL,
      "video",
      {
         { "210", NULL },
         { "211", NULL },
         { "212", NULL },
         { "213", NULL },
         { "214", NULL },
         { "215", NULL },
         { "216", NULL },
         { "217", NULL },
         { "218", NULL },
         { "219", NULL },
         { "220", NULL },
         { "221", NULL },
         { "222", NULL },
         { "223", NULL },
         { "224", NULL },
         { "225", NULL },
         { "226", NULL },
         { "227", NULL },
         { "228", NULL },
         { "229", NULL },
         { "230", NULL },
         { "231", NULL },
         { "232", NULL },
         { "233", NULL },
         { "234", NULL },
         { "235", NULL },
         { "236", NULL },
         { "237", NULL },
         { "238", NULL },
         { "239", "239 (Default)" },
         { NULL, NULL },
      },
      "239"
   },
   {
      BEETLE_OPT(initial_scanline_pal),
      "Initial Scan Line - PAL",
      NULL,
      "First displayed scan line when running PAL content. Values greater than zero will reduce the height of output images by cropping pixels from the topmost edge. May be used to counteract letterboxing.",
      NULL,
      "video",
      {
         { "0",  "0 (Default)" },
         { "1",  NULL },
         { "2",  NULL },
         { "3",  NULL },
         { "4",  NULL },
         { "5",  NULL },
         { "6",  NULL },
         { "7",  NULL },
         { "8",  NULL },
         { "9",  NULL },
         { "10", NULL },
         { "11", NULL },
         { "12", NULL },
         { "13", NULL },
         { "14", NULL },
         { "15", NULL },
         { "16", NULL },
         { "17", NULL },
         { "18", NULL },
         { "19", NULL },
         { "20", NULL },
         { "21", NULL },
         { "22", NULL },
         { "23", NULL },
         { "24", NULL },
         { "25", NULL },
         { "26", NULL },
         { "27", NULL },
         { "28", NULL },
         { "29", NULL },
         { "30", NULL },
         { "31", NULL },
         { "32", NULL },
         { "33", NULL },
         { "34", NULL },
         { "35", NULL },
         { "36", NULL },
         { "37", NULL },
         { "38", NULL },
         { "39", NULL },
         { "40", NULL },
         { NULL, NULL },
      },
      "0"
   },
   {
      BEETLE_OPT(last_scanline_pal),
      "Last Scan Line - PAL",
      NULL,
      "Last displayed scan line when running PAL content. Values below 287 will reduce the height of output images by cropping pixels from the bottommost edge. May be used to counteract letterboxing.",
      NULL,
      "video",
      {
         { "230", NULL },
         { "231", NULL },
         { "232", NULL },
         { "233", NULL },
         { "234", NULL },
         { "235", NULL },
         { "236", NULL },
         { "237", NULL },
         { "238", NULL },
         { "239", NULL },
         { "240", NULL },
         { "241", NULL },
         { "242", NULL },
         { "243", NULL },
         { "244", NULL },
         { "245", NULL },
         { "246", NULL },
         { "247", NULL },
         { "248", NULL },
         { "249", NULL },
         { "250", NULL },
         { "251", NULL },
         { "252", NULL },
         { "253", NULL },
         { "254", NULL },
         { "255", NULL },
         { "256", NULL },
         { "257", NULL },
         { "258", NULL },
         { "259", NULL },
         { "260", NULL },
         { "261", NULL },
         { "262", NULL },
         { "263", NULL },
         { "264", NULL },
         { "265", NULL },
         { "266", NULL },
         { "267", NULL },
         { "268", NULL },
         { "269", NULL },
         { "270", NULL },
         { "271", NULL },
         { "272", NULL },
         { "273", NULL },
         { "274", NULL },
         { "275", NULL },
         { "276", NULL },
         { "277", NULL },
         { "278", NULL },
         { "279", NULL },
         { "280", NULL },
         { "281", NULL },
         { "282", NULL },
         { "283", NULL },
         { "284", NULL },
         { "285", NULL },
         { "286", NULL },
         { "287", "287 (Default)" },
         { NULL, NULL },
      },
      "287"
   },
   { NULL, NULL, NULL, NULL, NULL, NULL, {{0}}, NULL },
};

struct retro_core_options_v2 options_us = {
   option_cats_us,
   option_defs_us
};

/*
 ********************************
 * Functions
 ********************************
*/

#ifndef HAVE_NO_LANGEXTRA
/* The frontend's language's definitions: the English definition of each
 * option a language translates, with its text in that language, NULL
 * where it has none, and the language's categories. Built once as the
 * options are registered, from the language's text, decoded from
 * libretro_core_options_intl_z.h (tools/core_options/pack.c): its
 * categories (key, desc, info), an empty string, then per option its key
 * without the BEETLE_OPT() prefix, desc, desc_categorized, info and
 * info_categorized, then value, label pairs, then an empty string; then
 * an empty string. Every field ends in a NUL; "\1" is NULL. */
static struct retro_core_option_v2_definition
      core_option_defs_local[sizeof(option_defs_us) / sizeof(option_defs_us[0])];
static struct retro_core_option_v2_category
      core_option_cats_local[BEETLE_OPTIONS_TR_CATS_MAX + 1];
static char core_options_tr_text[BEETLE_OPTIONS_TR_RAW_MAX];
static struct retro_core_options_v2 core_options_local;

/* The next field of a language's text at *p */
static const char *core_options_tr_field(const char **p)
{
   const char *field = *p;
   *p += strlen(field) + 1;
   return (field[0] == '\1' && !field[1]) ? NULL : field;
}

/* The text of language, decoded, or NULL when it has none */
static const char *core_options_tr_decode(unsigned language)
{
   size_t wrote = 0;

   if (language >= sizeof(beetle_options_tr_lang) / sizeof(beetle_options_tr_lang[0])
         || !beetle_options_tr_lang[language].raw)
      return NULL;
   if (rzstd_decode((uint8_t*)core_options_tr_text,
            sizeof(core_options_tr_text),
            beetle_options_tr_z + beetle_options_tr_lang[language].offset,
            beetle_options_tr_lang[language].size, &wrote) != RZSTD_PROCESS_END
         || wrote != beetle_options_tr_lang[language].raw)
      return NULL;
   return core_options_tr_text;
}

static struct retro_core_options_v2 *core_options_build_local(unsigned language)
{
   const size_t prefix = sizeof(BEETLE_OPT_PREFIX) - 1;
   const char *p       = core_options_tr_decode(language);
   size_t count        = 0;

   if (!p)
      return NULL;
   while (*p)
   {
      struct retro_core_option_v2_category *cat = &core_option_cats_local[count++];
      cat->key  = core_options_tr_field(&p);
      cat->desc = core_options_tr_field(&p);
      cat->info = core_options_tr_field(&p);
   }
   p++;
   memset(&core_option_cats_local[count], 0, sizeof(core_option_cats_local[count]));

   count = 0;
   while (*p)
   {
      struct retro_core_option_v2_definition *def = &core_option_defs_local[count];
      const char *key   = core_options_tr_field(&p);
      const char *desc  = core_options_tr_field(&p);
      const char *desc_categorized = core_options_tr_field(&p);
      const char *info  = core_options_tr_field(&p);
      const char *info_categorized = core_options_tr_field(&p);
      const char *pairs = p;
      size_t i, v;

      /* past the pairs to the next option */
      while (*p)
      {
         p += strlen(p) + 1;
         p += strlen(p) + 1;
      }
      p++;
      /* an option this build does not have is left out */
      for (i = 0; option_defs_us[i].key; i++)
         if (!strcmp(option_defs_us[i].key + prefix, key))
            break;
      if (!option_defs_us[i].key)
         continue;
      count++;
      *def                  = option_defs_us[i];
      def->desc             = desc;
      def->desc_categorized = desc_categorized;
      def->info             = info;
      def->info_categorized = info_categorized;
      for (v = 0; def->values[v].value; v++)
      {
         const char *q = pairs;
         def->values[v].label = NULL;
         while (*q)
         {
            const char *value = core_options_tr_field(&q);
            const char *label = core_options_tr_field(&q);
            if (!strcmp(value, def->values[v].value))
            {
               def->values[v].label = label;
               break;
            }
         }
      }
   }
   memset(&core_option_defs_local[count], 0, sizeof(core_option_defs_local[count]));
   core_options_local.categories  = core_option_cats_local;
   core_options_local.definitions = core_option_defs_local;
   return &core_options_local;
}
#endif

/* Handles configuration/setting of core options.
 * Should be called as early as possible - ideally inside
 * retro_set_environment(), and no later than retro_load_game()
 * > We place the function body in the header to avoid the
 *   necessity of adding more .c files (i.e. want this to
 *   be as painless as possible for core devs)
 */

static INLINE void libretro_register_core_options(retro_environment_t environ_cb,
      bool *categories_supported)
{
   unsigned version  = 0;
#ifndef HAVE_NO_LANGEXTRA
   unsigned language = 0;
#endif

   if (!environ_cb || !categories_supported)
      return;

   *categories_supported = false;

   if (!environ_cb(RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION, &version))
      version = 0;

   if (version >= 2)
   {
#ifndef HAVE_NO_LANGEXTRA
      struct retro_core_options_v2_intl core_options_intl;

      core_options_intl.us    = &options_us;
      core_options_intl.local = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_LANGUAGE, &language))
         core_options_intl.local = core_options_build_local(language);

      *categories_supported = environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL,
            &core_options_intl);
#else
      *categories_supported = environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2,
            &options_us);
#endif
   }
   else
   {
      size_t i, j;
      size_t option_index              = 0;
      size_t num_options               = 0;
      struct retro_core_option_definition
            *option_v1_defs_us         = NULL;
#ifndef HAVE_NO_LANGEXTRA
      size_t num_options_intl          = 0;
      struct retro_core_option_v2_definition
            *option_defs_intl          = NULL;
      struct retro_core_option_definition
            *option_v1_defs_intl       = NULL;
      struct retro_core_options_intl
            core_options_v1_intl;
#endif
      struct retro_variable *variables = NULL;
      char **values_buf                = NULL;

      /* Determine total number of options */
      while (true)
      {
         if (option_defs_us[num_options].key)
            num_options++;
         else
            break;
      }

      if (version >= 1)
      {
         /* Allocate US array */
         option_v1_defs_us = (struct retro_core_option_definition *)
               calloc(num_options + 1, sizeof(struct retro_core_option_definition));

         /* Copy parameters from option_defs_us array */
         for (i = 0; i < num_options; i++)
         {
            struct retro_core_option_v2_definition *option_def_us = &option_defs_us[i];
            struct retro_core_option_value *option_values         = option_def_us->values;
            struct retro_core_option_definition *option_v1_def_us = &option_v1_defs_us[i];
            struct retro_core_option_value *option_v1_values      = option_v1_def_us->values;

            option_v1_def_us->key           = option_def_us->key;
            option_v1_def_us->desc          = option_def_us->desc;
            option_v1_def_us->info          = option_def_us->info;
            option_v1_def_us->default_value = option_def_us->default_value;

            /* Values must be copied individually... */
            while (option_values->value)
            {
               option_v1_values->value = option_values->value;
               option_v1_values->label = option_values->label;

               option_values++;
               option_v1_values++;
            }
         }

#ifndef HAVE_NO_LANGEXTRA
         if (environ_cb(RETRO_ENVIRONMENT_GET_LANGUAGE, &language))
         {
            struct retro_core_options_v2 *local = core_options_build_local(language);
            if (local)
               option_defs_intl = local->definitions;
         }

         if (option_defs_intl)
         {
            /* Determine number of intl options */
            while (true)
            {
               if (option_defs_intl[num_options_intl].key)
                  num_options_intl++;
               else
                  break;
            }

            /* Allocate intl array */
            option_v1_defs_intl = (struct retro_core_option_definition *)
                  calloc(num_options_intl + 1, sizeof(struct retro_core_option_definition));

            /* Copy parameters from option_defs_intl array */
            for (i = 0; i < num_options_intl; i++)
            {
               struct retro_core_option_v2_definition *option_def_intl = &option_defs_intl[i];
               struct retro_core_option_value *option_values           = option_def_intl->values;
               struct retro_core_option_definition *option_v1_def_intl = &option_v1_defs_intl[i];
               struct retro_core_option_value *option_v1_values        = option_v1_def_intl->values;

               option_v1_def_intl->key           = option_def_intl->key;
               option_v1_def_intl->desc          = option_def_intl->desc;
               option_v1_def_intl->info          = option_def_intl->info;
               option_v1_def_intl->default_value = option_def_intl->default_value;

               /* Values must be copied individually... */
               while (option_values->value)
               {
                  option_v1_values->value = option_values->value;
                  option_v1_values->label = option_values->label;

                  option_values++;
                  option_v1_values++;
               }
            }
         }

         core_options_v1_intl.us    = option_v1_defs_us;
         core_options_v1_intl.local = option_v1_defs_intl;

         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL, &core_options_v1_intl);
#else
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS, option_v1_defs_us);
#endif
      }
      else
      {
         /* Allocate arrays */
         variables  = (struct retro_variable *)calloc(num_options + 1,
               sizeof(struct retro_variable));
         values_buf = (char **)calloc(num_options, sizeof(char *));

         if (!variables || !values_buf)
            goto error;

         /* Copy parameters from option_defs_us array */
         for (i = 0; i < num_options; i++)
         {
            const char *key                        = option_defs_us[i].key;
            const char *desc                       = option_defs_us[i].desc;
            const char *default_value              = option_defs_us[i].default_value;
            struct retro_core_option_value *values = option_defs_us[i].values;
            size_t buf_len                         = 3;
            size_t default_index                   = 0;

            values_buf[i] = NULL;

            if (desc)
            {
               size_t num_values = 0;

               /* Determine number of values */
               while (true)
               {
                  if (values[num_values].value)
                  {
                     /* Check if this is the default value */
                     if (default_value)
                        if (strcmp(values[num_values].value, default_value) == 0)
                           default_index = num_values;

                     buf_len += strlen(values[num_values].value);
                     num_values++;
                  }
                  else
                     break;
               }

               /* Build values string */
               if (num_values > 0)
               {
                  buf_len += num_values - 1;
                  buf_len += strlen(desc);
                  buf_len += 3; /* "; " separator (2 bytes) + null terminator (1 byte) */

                  values_buf[i] = (char *)calloc(buf_len, sizeof(char));
                  if (!values_buf[i])
                     goto error;

                  strlcpy(values_buf[i], desc, buf_len);
                  strlcat(values_buf[i], "; ", buf_len);

                  /* Default value goes first */
                  strlcat(values_buf[i], values[default_index].value, buf_len);

                  /* Add remaining values */
                  for (j = 0; j < num_values; j++)
                  {
                     if (j != default_index)
                     {
                        strlcat(values_buf[i], "|", buf_len);
                        strlcat(values_buf[i], values[j].value, buf_len);
                     }
                  }
               }
            }

            variables[option_index].key   = key;
            variables[option_index].value = values_buf[i];
            option_index++;
         }

         /* Set variables */
         environ_cb(RETRO_ENVIRONMENT_SET_VARIABLES, variables);
      }

error:
      /* Clean up */

      if (option_v1_defs_us)
      {
         free(option_v1_defs_us);
         option_v1_defs_us = NULL;
      }

#ifndef HAVE_NO_LANGEXTRA
      if (option_v1_defs_intl)
      {
         free(option_v1_defs_intl);
         option_v1_defs_intl = NULL;
      }
#endif

      if (values_buf)
      {
         for (i = 0; i < num_options; i++)
         {
            if (values_buf[i])
            {
               free(values_buf[i]);
               values_buf[i] = NULL;
            }
         }

         free(values_buf);
         values_buf = NULL;
      }

      if (variables)
      {
         free(variables);
         variables = NULL;
      }
   }
}

#ifdef __cplusplus
}
#endif

/* Temporarily supply these values to the existing registration paths. The
 * frontend copies them during registration, just as it does for v0/v1. */
static struct retro_core_option_v2_definition *libretro_resolution_options(
      struct retro_core_options_v2 *options,
      struct retro_core_option_v2_definition *original)
{
   struct retro_core_option_v2_definition *def;
   unsigned scale, i, index = 0;

   if (!options)
      return NULL;

   for (def = options->definitions; def->key; def++)
   {
      if (strcmp(def->key, BEETLE_OPT(internal_resolution)) != 0)
         continue;

      *original = *def;
      memset(def->values, 0, sizeof(def->values));
      for (scale = 1; scale <= PSX_MAX_RESOLUTION_SCALE; scale++)
      {
         const char *value = psx_resolution_value[scale];
         def->values[index].value = value;
         for (i = 0; original->values[i].value; i++)
         {
            if (strcmp(original->values[i].value, value) == 0)
            {
               def->values[index].label = original->values[i].label;
               break;
            }
         }
         index++;
      }
      return def;
   }

   return NULL;
}

static void libretro_set_core_options(retro_environment_t environ_cb,
      bool *categories_supported)
{
   struct retro_core_option_v2_definition original_us;
   /* (the language's definitions are built from these as they are
    * registered, so they have the same values) */
   struct retro_core_option_v2_definition *us = libretro_resolution_options(
         &options_us, &original_us);

   libretro_register_core_options(environ_cb, categories_supported);

   if (us)
      *us = original_us;
}

#endif
