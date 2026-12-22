/* The Direct3D 9 renderer's shaders as bytecode: made by
 * tools/d3d9_asm/build.sh from rhi/shaders_d3d9. Not to be edited. */
static const DWORD rhi_d3d9_code_vs_rect[32] = {
   0xfffe0300ul, 0x0200001ful, 0x80000000ul, 0x900f0000ul, 0x0200001ful, 0x80000005ul,
   0x900f0001ul, 0x0200001ful, 0x80000000ul, 0xe00f0000ul, 0x0200001ful, 0x80000005ul,
   0xe0030001ul, 0x05000051ul, 0xa00f0004ul, 0x00000000ul, 0x3f800000ul, 0x00000000ul,
   0x00000000ul, 0x04000004ul, 0xe0030000ul, 0x90e40000ul, 0xa0e40000ul, 0xa0ee0000ul,
   0x02000001ul, 0xe00c0000ul, 0xa0400004ul, 0x03000005ul, 0xe0030001ul, 0x90e40001ul,
   0xa0e40001ul, 0x0000fffful
};
static const DWORD rhi_d3d9_code_vs_color[31] = {
   0xfffe0300ul, 0x0200001ful, 0x80000000ul, 0x900f0000ul, 0x0200001ful, 0x8000000aul,
   0x900f0001ul, 0x0200001ful, 0x80000000ul, 0xe00f0000ul, 0x0200001ful, 0x8000000aul,
   0xe00f0001ul, 0x05000051ul, 0xa00f0004ul, 0x00000000ul, 0x3f800000ul, 0x00000000ul,
   0x00000000ul, 0x04000004ul, 0xe0030000ul, 0x90e40000ul, 0xa0e40000ul, 0xa0ee0000ul,
   0x02000001ul, 0xe00c0000ul, 0xa0400004ul, 0x02000001ul, 0xe00f0001ul, 0x90e40001ul,
   0x0000fffful
};
static const DWORD rhi_d3d9_code_ps_copy[15] = {
   0xffff0300ul, 0x0200001ful, 0x80000005ul, 0x90030000ul, 0x0200001ful, 0x90000000ul,
   0xa00f0800ul, 0x03000042ul, 0x800f0000ul, 0x90e40000ul, 0xa0e40800ul, 0x02000001ul,
   0x800f0800ul, 0x80e40000ul, 0x0000fffful
};
static const DWORD rhi_d3d9_code_ps_color[8] = {
   0xffff0300ul, 0x0200001ful, 0x8000000aul, 0x900f0000ul, 0x02000001ul, 0x800f0800ul,
   0x90e40000ul, 0x0000fffful
};
static const DWORD rhi_d3d9_code_ps_fill[5] = {
   0xffff0300ul, 0x02000001ul, 0x800f0800ul, 0xa0e40000ul, 0x0000fffful
};
#ifdef RHI_D3D9_SHADER_LIST
static const struct { const char *name; const DWORD *code; unsigned words; } rhi_d3d9_shaders[5] = {
   { "vs_rect", rhi_d3d9_code_vs_rect, sizeof(rhi_d3d9_code_vs_rect) / sizeof(DWORD) },
   { "vs_color", rhi_d3d9_code_vs_color, sizeof(rhi_d3d9_code_vs_color) / sizeof(DWORD) },
   { "ps_copy", rhi_d3d9_code_ps_copy, sizeof(rhi_d3d9_code_ps_copy) / sizeof(DWORD) },
   { "ps_color", rhi_d3d9_code_ps_color, sizeof(rhi_d3d9_code_ps_color) / sizeof(DWORD) },
   { "ps_fill", rhi_d3d9_code_ps_fill, sizeof(rhi_d3d9_code_ps_fill) / sizeof(DWORD) }
};
#endif
