/* ops_vk: runs a compute SPIR-V module (tools/spirv_d3d/tests/ops.comp)
 * on Vulkan and writes its 64x64 R32ui output image raw.
 *   ops_vk <in.spv> <out.raw>
 * The reference side of tools/d3dhost/ops.sh. C89. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

#define CHECK(x) do { if ((x) != VK_SUCCESS) { fprintf(stderr, "ops_vk: failed at line %d\n", __LINE__); return 1; } } while (0)

struct push { unsigned seed; float scale; int offs[2]; unsigned table[4]; };

int main(int argc, char **argv)
{
   VkInstance inst;
   VkPhysicalDevice gpu;
   VkDevice dev;
   VkQueue queue;
   VkInstanceCreateInfo ici;
   VkDeviceCreateInfo dci;
   VkDeviceQueueCreateInfo qci;
   VkImageCreateInfo imi;
   VkImage img;
   VkMemoryRequirements mr;
   VkMemoryAllocateInfo mai;
   VkDeviceMemory mem, bmem;
   VkImageViewCreateInfo ivi;
   VkImageView view;
   VkBufferCreateInfo bi;
   VkBuffer buf;
   VkShaderModuleCreateInfo smi;
   VkShaderModule sm;
   VkDescriptorSetLayoutBinding dslb;
   VkDescriptorSetLayoutCreateInfo dsli;
   VkDescriptorSetLayout dsl;
   VkPushConstantRange pcr;
   VkPipelineLayoutCreateInfo pli;
   VkPipelineLayout pl;
   VkComputePipelineCreateInfo cpi;
   VkPipeline pipe;
   VkDescriptorPoolSize dps;
   VkDescriptorPoolCreateInfo dpi;
   VkDescriptorPool dp;
   VkDescriptorSetAllocateInfo dsa;
   VkDescriptorSet ds;
   VkDescriptorImageInfo dii;
   VkWriteDescriptorSet wds;
   VkCommandPoolCreateInfo cpci;
   VkCommandPool pool;
   VkCommandBufferAllocateInfo cbai;
   VkCommandBuffer cb;
   VkCommandBufferBeginInfo cbbi;
   VkImageMemoryBarrier b;
   VkBufferImageCopy copy;
   VkSubmitInfo si;
   VkPhysicalDeviceMemoryProperties mp;
   struct push pc;
   unsigned count = 1, i, qf = 0, nq = 16;
   VkQueueFamilyProperties qfp[16];
   float prio = 1.0f;
   FILE *f;
   long len;
   unsigned *code;
   void *map;

   if (argc != 3)
      return 1;
   f = fopen(argv[1], "rb");
   if (!f)
      return 1;
   fseek(f, 0, SEEK_END);
   len = ftell(f);
   fseek(f, 0, SEEK_SET);
   code = (unsigned *)malloc((size_t)len);
   if (fread(code, 1, (size_t)len, f) != (size_t)len)
      return 1;
   fclose(f);

   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
   CHECK(vkCreateInstance(&ici, NULL, &inst));
   vkEnumeratePhysicalDevices(inst, &count, &gpu);
   if (!count)
      return 1;
   vkGetPhysicalDeviceQueueFamilyProperties(gpu, &nq, qfp);
   for (i = 0; i < nq; i++)
      if (qfp[i].queueFlags & VK_QUEUE_COMPUTE_BIT)
      {
         qf = i;
         break;
      }
   memset(&qci, 0, sizeof(qci));
   qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
   qci.queueFamilyIndex = qf;
   qci.queueCount = 1;
   qci.pQueuePriorities = &prio;
   memset(&dci, 0, sizeof(dci));
   dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
   dci.queueCreateInfoCount = 1;
   dci.pQueueCreateInfos = &qci;
   CHECK(vkCreateDevice(gpu, &dci, NULL, &dev));
   vkGetDeviceQueue(dev, qf, 0, &queue);
   vkGetPhysicalDeviceMemoryProperties(gpu, &mp);

   memset(&imi, 0, sizeof(imi));
   imi.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
   imi.imageType = VK_IMAGE_TYPE_2D;
   imi.format = VK_FORMAT_R32_UINT;
   imi.extent.width = 64; imi.extent.height = 64; imi.extent.depth = 1;
   imi.mipLevels = 1; imi.arrayLayers = 1;
   imi.samples = VK_SAMPLE_COUNT_1_BIT;
   imi.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
   CHECK(vkCreateImage(dev, &imi, NULL, &img));
   vkGetImageMemoryRequirements(dev, img, &mr);
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = mr.size;
   for (i = 0; i < mp.memoryTypeCount; i++)
      if (mr.memoryTypeBits & (1u << i))
      {
         mai.memoryTypeIndex = i;
         break;
      }
   CHECK(vkAllocateMemory(dev, &mai, NULL, &mem));
   CHECK(vkBindImageMemory(dev, img, mem, 0));
   memset(&ivi, 0, sizeof(ivi));
   ivi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   ivi.image = img;
   ivi.viewType = VK_IMAGE_VIEW_TYPE_2D;
   ivi.format = VK_FORMAT_R32_UINT;
   ivi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   ivi.subresourceRange.levelCount = 1;
   ivi.subresourceRange.layerCount = 1;
   CHECK(vkCreateImageView(dev, &ivi, NULL, &view));

   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bi.size = 64 * 64 * 4;
   bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
   CHECK(vkCreateBuffer(dev, &bi, NULL, &buf));
   vkGetBufferMemoryRequirements(dev, buf, &mr);
   mai.allocationSize = mr.size;
   for (i = 0; i < mp.memoryTypeCount; i++)
      if ((mr.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags &
               (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
            (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
      {
         mai.memoryTypeIndex = i;
         break;
      }
   CHECK(vkAllocateMemory(dev, &mai, NULL, &bmem));
   CHECK(vkBindBufferMemory(dev, buf, bmem, 0));

   memset(&smi, 0, sizeof(smi));
   smi.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
   smi.codeSize = (size_t)len;
   smi.pCode = code;
   CHECK(vkCreateShaderModule(dev, &smi, NULL, &sm));
   memset(&dslb, 0, sizeof(dslb));
   dslb.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
   dslb.descriptorCount = 1;
   dslb.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
   memset(&dsli, 0, sizeof(dsli));
   dsli.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   dsli.bindingCount = 1;
   dsli.pBindings = &dslb;
   CHECK(vkCreateDescriptorSetLayout(dev, &dsli, NULL, &dsl));
   pcr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
   pcr.offset = 0;
   pcr.size = sizeof(pc);
   memset(&pli, 0, sizeof(pli));
   pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   pli.setLayoutCount = 1;
   pli.pSetLayouts = &dsl;
   pli.pushConstantRangeCount = 1;
   pli.pPushConstantRanges = &pcr;
   CHECK(vkCreatePipelineLayout(dev, &pli, NULL, &pl));
   memset(&cpi, 0, sizeof(cpi));
   cpi.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
   cpi.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   cpi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
   cpi.stage.module = sm;
   cpi.stage.pName = "main";
   cpi.layout = pl;
   CHECK(vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, NULL, &pipe));

   dps.type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
   dps.descriptorCount = 1;
   memset(&dpi, 0, sizeof(dpi));
   dpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   dpi.maxSets = 1;
   dpi.poolSizeCount = 1;
   dpi.pPoolSizes = &dps;
   CHECK(vkCreateDescriptorPool(dev, &dpi, NULL, &dp));
   memset(&dsa, 0, sizeof(dsa));
   dsa.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   dsa.descriptorPool = dp;
   dsa.descriptorSetCount = 1;
   dsa.pSetLayouts = &dsl;
   CHECK(vkAllocateDescriptorSets(dev, &dsa, &ds));
   dii.sampler = VK_NULL_HANDLE;
   dii.imageView = view;
   dii.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
   memset(&wds, 0, sizeof(wds));
   wds.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   wds.dstSet = ds;
   wds.descriptorCount = 1;
   wds.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
   wds.pImageInfo = &dii;
   vkUpdateDescriptorSets(dev, 1, &wds, 0, NULL);

   memset(&cpci, 0, sizeof(cpci));
   cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   cpci.queueFamilyIndex = qf;
   CHECK(vkCreateCommandPool(dev, &cpci, NULL, &pool));
   memset(&cbai, 0, sizeof(cbai));
   cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cbai.commandPool = pool;
   cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cbai.commandBufferCount = 1;
   CHECK(vkAllocateCommandBuffers(dev, &cbai, &cb));
   memset(&cbbi, 0, sizeof(cbbi));
   cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   CHECK(vkBeginCommandBuffer(cb, &cbbi));
   memset(&b, 0, sizeof(b));
   b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   b.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
   b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
   b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.image = img;
   b.subresourceRange = ivi.subresourceRange;
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
   pc.seed = 12345; pc.scale = 0.37f; pc.offs[0] = 3; pc.offs[1] = -4;
   pc.table[0] = 11; pc.table[1] = 22; pc.table[2] = 33; pc.table[3] = 44;
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
   vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
   vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
   vkCmdDispatch(cb, 8, 8, 1);
   b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
   b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
   b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
   memset(&copy, 0, sizeof(copy));
   copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   copy.imageSubresource.layerCount = 1;
   copy.imageExtent = imi.extent;
   vkCmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &copy);
   CHECK(vkEndCommandBuffer(cb));
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &cb;
   CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
   CHECK(vkQueueWaitIdle(queue));
   CHECK(vkMapMemory(dev, bmem, 0, 64 * 64 * 4, 0, &map));
   f = fopen(argv[2], "wb");
   if (!f)
      return 1;
   fwrite(map, 1, 64 * 64 * 4, f);
   fclose(f);
   return 0;
}
