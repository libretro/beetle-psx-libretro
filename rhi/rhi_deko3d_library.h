/* deko3d as the device layer calls it: the frontend's copy, whose
 * connection to the GPU is in the library. Every function of it that is
 * called is listed and weak, so that the core links into a frontend without
 * deko3d too, where rhi_external_set_hw_render refuses and the software
 * renderer runs. nm -u on rhi_lib_deko3d.o has the list. */

#ifndef RHI_DEKO3D_LIBRARY_H
#define RHI_DEKO3D_LIBRARY_H

#include <libretro_deko3d.h>

#define RHI_DEKO3D_LIBRARY(F) \
   F(dkCmdBufAddMemory) F(dkCmdBufBarrier) F(dkCmdBufBindBlendStates) \
   F(dkCmdBufBindColorState) F(dkCmdBufBindColorWriteState) \
   F(dkCmdBufBindDepthStencilState) F(dkCmdBufBindIdxBuffer) \
   F(dkCmdBufBindImageDescriptorSet) F(dkCmdBufBindImages) \
   F(dkCmdBufBindMultisampleState) F(dkCmdBufBindRasterizerState) \
   F(dkCmdBufBindRenderTargets) F(dkCmdBufBindSamplerDescriptorSet) \
   F(dkCmdBufBindShaders) F(dkCmdBufBindStorageBuffers) F(dkCmdBufBindTextures) \
   F(dkCmdBufBindUniformBuffers) F(dkCmdBufBindVtxAttribState) \
   F(dkCmdBufBindVtxBufferState) F(dkCmdBufBindVtxBuffers) F(dkCmdBufBlitImage) \
   F(dkCmdBufClear) F(dkCmdBufClearColor) F(dkCmdBufClearDepthStencil) \
   F(dkCmdBufCopyBufferToImage) F(dkCmdBufCopyImage) F(dkCmdBufCopyImageToBuffer) \
   F(dkCmdBufCreate) F(dkCmdBufDestroy) F(dkCmdBufDiscardDepthStencil) \
   F(dkCmdBufDispatchCompute) F(dkCmdBufDraw) F(dkCmdBufDrawIndexed) \
   F(dkCmdBufFinishList) F(dkCmdBufReplayCmds) F(dkCmdBufSetBlendConst) \
   F(dkCmdBufSetScissors) F(dkCmdBufSetViewportSwizzles) F(dkCmdBufSetViewports) \
   F(dkFenceWait) F(dkImageDescriptorInitialize) F(dkImageInitialize) \
   F(dkImageLayoutGetAlignment) F(dkImageLayoutGetSize) F(dkImageLayoutInitialize) \
   F(dkMemBlockCreate) F(dkMemBlockDestroy) F(dkMemBlockFlushCpuCache) \
   F(dkMemBlockGetCpuAddr) F(dkMemBlockGetGpuAddr) F(dkMultisampleStateSetLocations) \
   F(dkQueueCreate) F(dkQueueDestroy) F(dkQueueFlush) F(dkQueueIsInErrorState) \
   F(dkQueueSignalFence) F(dkQueueSubmitCommands) F(dkQueueWaitIdle) \
   F(dkSamplerDescriptorInitialize) F(dkShaderInitialize) F(dkShaderIsValid)

#pragma weak dkCmdBufAddMemory
#pragma weak dkCmdBufBarrier
#pragma weak dkCmdBufBindBlendStates
#pragma weak dkCmdBufBindColorState
#pragma weak dkCmdBufBindColorWriteState
#pragma weak dkCmdBufBindDepthStencilState
#pragma weak dkCmdBufBindIdxBuffer
#pragma weak dkCmdBufBindImageDescriptorSet
#pragma weak dkCmdBufBindImages
#pragma weak dkCmdBufBindMultisampleState
#pragma weak dkCmdBufBindRasterizerState
#pragma weak dkCmdBufBindRenderTargets
#pragma weak dkCmdBufBindSamplerDescriptorSet
#pragma weak dkCmdBufBindShaders
#pragma weak dkCmdBufBindStorageBuffers
#pragma weak dkCmdBufBindTextures
#pragma weak dkCmdBufBindUniformBuffers
#pragma weak dkCmdBufBindVtxAttribState
#pragma weak dkCmdBufBindVtxBufferState
#pragma weak dkCmdBufBindVtxBuffers
#pragma weak dkCmdBufBlitImage
#pragma weak dkCmdBufClear
#pragma weak dkCmdBufClearColor
#pragma weak dkCmdBufClearDepthStencil
#pragma weak dkCmdBufCopyBufferToImage
#pragma weak dkCmdBufCopyImage
#pragma weak dkCmdBufCopyImageToBuffer
#pragma weak dkCmdBufCreate
#pragma weak dkCmdBufDestroy
#pragma weak dkCmdBufDiscardDepthStencil
#pragma weak dkCmdBufDispatchCompute
#pragma weak dkCmdBufDraw
#pragma weak dkCmdBufDrawIndexed
#pragma weak dkCmdBufFinishList
#pragma weak dkCmdBufReplayCmds
#pragma weak dkCmdBufSetBlendConst
#pragma weak dkCmdBufSetScissors
#pragma weak dkCmdBufSetViewportSwizzles
#pragma weak dkCmdBufSetViewports
#pragma weak dkFenceWait
#pragma weak dkImageDescriptorInitialize
#pragma weak dkImageInitialize
#pragma weak dkImageLayoutGetAlignment
#pragma weak dkImageLayoutGetSize
#pragma weak dkImageLayoutInitialize
#pragma weak dkMemBlockCreate
#pragma weak dkMemBlockDestroy
#pragma weak dkMemBlockFlushCpuCache
#pragma weak dkMemBlockGetCpuAddr
#pragma weak dkMemBlockGetGpuAddr
#pragma weak dkMultisampleStateSetLocations
#pragma weak dkQueueCreate
#pragma weak dkQueueDestroy
#pragma weak dkQueueFlush
#pragma weak dkQueueIsInErrorState
#pragma weak dkQueueSignalFence
#pragma weak dkQueueSubmitCommands
#pragma weak dkQueueWaitIdle
#pragma weak dkSamplerDescriptorInitialize
#pragma weak dkShaderInitialize
#pragma weak dkShaderIsValid

#endif
