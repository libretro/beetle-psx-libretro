#ifndef LIBRETRO_OPTIONS_H__
#define LIBRETRO_OPTIONS_H__

#ifdef HAVE_OPENGLES3
#define MEDNAFEN_CORE_RENDERER "-GLES3"
#else
#define MEDNAFEN_CORE_RENDERER ""
#endif

#define MEDNAFEN_CORE_SETVERSION "0.9.44.1"

#define MEDNAFEN_CORE_NAME_MODULE "psx"
#ifdef HAVE_HW
#define MEDNAFEN_CORE_NAME "Beetle PSX HW"
#define MEDNAFEN_CORE_VERSION MEDNAFEN_CORE_SETVERSION MEDNAFEN_CORE_RENDERER
#else
#define MEDNAFEN_CORE_NAME "Beetle PSX"
#define MEDNAFEN_CORE_VERSION MEDNAFEN_CORE_SETVERSION
#endif
#define MEDNAFEN_CORE_EXTENSIONS "exe|cue|toc|ccd|m3u|pbp|chd|bin|img|iso"
#define MEDNAFEN_CORE_GEOMETRY_BASE_W 320
#define MEDNAFEN_CORE_GEOMETRY_BASE_H 240
#define MEDNAFEN_CORE_GEOMETRY_MAX_W 700
#define MEDNAFEN_CORE_GEOMETRY_MAX_H 576
#define MEDNAFEN_CORE_GEOMETRY_ASPECT_RATIO (4.0 / 3.0)

/* BEETLE_OPT_PREFIX "x" is BEETLE_OPT(x) as a bare string literal, to
 * join to others (libretro_core_options_intl.h) */
#ifdef HAVE_HW
#define BEETLE_OPT_PREFIX "beetle_psx_hw_"
#else
#define BEETLE_OPT_PREFIX "beetle_psx_"
#endif
#define BEETLE_OPT(_o) (BEETLE_OPT_PREFIX # _o)

#endif
