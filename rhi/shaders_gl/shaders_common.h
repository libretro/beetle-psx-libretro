#ifndef _SHADERS_COMMON
#define _SHADERS_COMMON

#ifdef HAVE_OPENGLES3
#define GLSL_VERTEX(src) "#version 300 es\n" #src
#define GLSL_FRAGMENT(src) "#version 300 es\n#ifdef GL_ES\nprecision highp int;\n#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n#endif\n" #src
#else
#define GLSL_VERTEX(src) "#version 330 core\n" #src
#define GLSL_FRAGMENT(src) "#version 330 core\n" #src
#endif
/* Drawing on the target from a copy of it: the copy is multisampled with the
 * target, and a program put together with GLSL_PER_SAMPLE (gl_shader_with)
 * runs for each sample on its own. */
#define GLSL_COPY_SAMPLER \
   "\n#ifndef COPY_SAMPLER\n#define COPY_SAMPLER sampler2D\n#define COPY_SAMPLE 0\n#endif\n"
#define GLSL_PER_SAMPLE \
   "#extension GL_ARB_sample_shading : require\n" \
   "#define COPY_SAMPLER sampler2DMS\n#define COPY_SAMPLE gl_SampleID\n"
#define STRINGIZE(src) #src

#endif
