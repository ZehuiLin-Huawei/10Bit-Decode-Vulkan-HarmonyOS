#include "shader.h"
#define V(t, n)                                                                \
  Vk##t n {}
void gpu(OH_NativeBuffer *p) {
  printf("P010 enums %d %d", NATIVEBUFFER_PIXEL_FMT_YCBCR_P010,
         NATIVEBUFFER_PIXEL_FMT_YCRCB_P010);
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.apiVersion = VK_API_VERSION_1_1;
  VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ic.pApplicationInfo = &app;
  VkInstance ins;
  C(vkCreateInstance(&ic, 0, &ins));
  uint32_t n = 1;
  VkPhysicalDevice ph;
  C(vkEnumeratePhysicalDevices(ins, &n, &ph));
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(ph, &props);
  printf("gpu %s", props.deviceName);
  VkQueueFamilyProperties fam[32];
  n = 32;
  vkGetPhysicalDeviceQueueFamilyProperties(ph, &n, fam);
  unsigned q = 0;
  while (q < n && !(fam[q].queueFlags & VK_QUEUE_COMPUTE_BIT))
    q++;
  float one = 1;
  VkDeviceQueueCreateInfo qi{
      VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, 0, 0, q, 1, &one};
  VkPhysicalDeviceSamplerYcbcrConversionFeatures y{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES, 0,
      1};
  const char *ext[] = {"VK_OHOS_external_memory",
                       "VK_EXT_queue_family_foreign"};
  VkDeviceCreateInfo dc{
      VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &y, 0, 1, &qi, 0, 0, 2, ext};
  VkDevice d;
  C(vkCreateDevice(ph, &dc, 0, &d));
  VkQueue queue;
  vkGetDeviceQueue(d, q, 0, &queue);
  VkNativeBufferFormatPropertiesOHOS f{
      VK_STRUCTURE_TYPE_NATIVE_BUFFER_FORMAT_PROPERTIES_OHOS};
  VkNativeBufferPropertiesOHOS a{
      VK_STRUCTURE_TYPE_NATIVE_BUFFER_PROPERTIES_OHOS, &f};
  auto get = (PFN_vkGetNativeBufferPropertiesOHOS)vkGetDeviceProcAddr(
      d, "vkGetNativeBufferPropertiesOHOS");
  if (!get) {
    printf("no get");
    return;
  }
  C(get(d, p, &a));
  printf("format %u ext %llu features %x model %d range %d offsets %d %d size "
         "%llu bits %x",
         f.format, (unsigned long long)f.externalFormat, f.formatFeatures,
         f.suggestedYcbcrModel, f.suggestedYcbcrRange, f.suggestedXChromaOffset,
         f.suggestedYChromaOffset, (unsigned long long)a.allocationSize,
         a.memoryTypeBits);
  VkExternalFormatOHOS ef{VK_STRUCTURE_TYPE_EXTERNAL_FORMAT_OHOS, 0,
                          f.externalFormat};
  void *extra = f.format ? nullptr : &ef;
  VkExternalMemoryImageCreateInfo ex{
      VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, extra,
      VK_EXTERNAL_MEMORY_HANDLE_TYPE_OH_NATIVE_BUFFER_BIT_OHOS};
  VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                       &ex,
                       0,
                       VK_IMAGE_TYPE_2D,
                       f.format,
                       {512, 256, 1},
                       1,
                       1,
                       VK_SAMPLE_COUNT_1_BIT,
                       VK_IMAGE_TILING_OPTIMAL,
                       VK_IMAGE_USAGE_SAMPLED_BIT};
  VkImage im;
  C(vkCreateImage(d, &ii, 0, &im));
  VkMemoryDedicatedAllocateInfo ded{
      VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, 0, im};
  VkImportNativeBufferInfoOHOS imp{
      VK_STRUCTURE_TYPE_IMPORT_NATIVE_BUFFER_INFO_OHOS, &ded, p};
  VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &imp,
                          a.allocationSize,
                          (unsigned)__builtin_ctz(a.memoryTypeBits)};
  VkDeviceMemory mem;
  C(vkAllocateMemory(d, &ma, 0, &mem));
  C(vkBindImageMemory(d, im, mem, 0));
  VkSamplerYcbcrConversionCreateInfo ci{
      VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO,
      extra,
      f.format,
      VK_SAMPLER_YCBCR_MODEL_CONVERSION_RGB_IDENTITY,
      f.suggestedYcbcrRange,
      f.samplerYcbcrConversionComponents,
      f.suggestedXChromaOffset,
      f.suggestedYChromaOffset,
      VK_FILTER_NEAREST};
  VkSamplerYcbcrConversionInfo cv{
      VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO};
  C(vkCreateSamplerYcbcrConversion(d, &ci, 0, &cv.conversion));
  VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                           &cv,
                           0,
                           im,
                           VK_IMAGE_VIEW_TYPE_2D,
                           f.format,
                           {},
                           range};
  VkImageView view;
  C(vkCreateImageView(d, &vi, 0, &view));
  VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, &cv};
  si.addressModeU = si.addressModeV = si.addressModeW =
      VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  VkSampler sampler;
  C(vkCreateSampler(d, &si, 0, &sampler));
  VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, 0, 0, 64,
                        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
  VkBuffer out;
  C(vkCreateBuffer(d, &bi, 0, &out));
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(d, out, &req);
  VkPhysicalDeviceMemoryProperties mp;
  vkGetPhysicalDeviceMemoryProperties(ph, &mp);
  unsigned k = 0;
  for (; k < mp.memoryTypeCount; k++)
    if ((req.memoryTypeBits & (1u << k)) &&
        (mp.memoryTypes[k].propertyFlags & 6) == 6)
      break;
  if (k == mp.memoryTypeCount) {
    printf("no coherent memory");
    return;
  }
  ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, req.size, k};
  VkDeviceMemory om;
  C(vkAllocateMemory(d, &ma, 0, &om));
  C(vkBindBufferMemory(d, out, om, 0));
  VkDescriptorSetLayoutBinding bindings[] = {
      {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_COMPUTE_BIT, &sampler},
      {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}};
  VkDescriptorSetLayoutCreateInfo li{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, 0, 0, 2, bindings};
  VkDescriptorSetLayout layout;
  C(vkCreateDescriptorSetLayout(d, &li, 0, &layout));
  VkDescriptorPoolSize sizes[] = {{bindings[0].descriptorType, 4},
                                  {bindings[1].descriptorType, 1}};
  VkDescriptorPoolCreateInfo pi{
      VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, 0, 0, 1, 2, sizes};
  VkDescriptorPool pool;
  C(vkCreateDescriptorPool(d, &pi, 0, &pool));
  VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                 0, pool, 1, &layout};
  VkDescriptorSet set;
  C(vkAllocateDescriptorSets(d, &ai, &set));
  VkDescriptorImageInfo di{sampler, view,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorBufferInfo db{out, 0, 64};
  VkWriteDescriptorSet writes[] = {
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, 0, 0, 1,
       bindings[0].descriptorType, &di},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, 1, 0, 1,
       bindings[1].descriptorType, 0, &db}};
  vkUpdateDescriptorSets(d, 2, writes, 0, 0);
  VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                0, 0, 1, &layout};
  VkPipelineLayout pipelineLayout;
  C(vkCreatePipelineLayout(d, &pl, 0, &pipelineLayout));
  VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, 0, 0,
                              sizeof(shader), shader};
  VkShaderModule module;
  C(vkCreateShaderModule(d, &sm, 0, &module));
  VkComputePipelineCreateInfo cp{
      VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      0,
      0,
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0,
       VK_SHADER_STAGE_COMPUTE_BIT, module, "main"},
      pipelineLayout};
  VkPipeline pipeline;
  C(vkCreateComputePipelines(d, 0, 1, &cp, 0, &pipeline));
  VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, 0, 0,
                              q};
  VkCommandPool cmb;
  C(vkCreateCommandPool(d, &pci, 0, &cmb));
  VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                 0, cmb, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
  VkCommandBuffer cmd;
  C(vkAllocateCommandBuffers(d, &ca, &cmd));
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  C(vkBeginCommandBuffer(cmd, &begin));
  VkImageMemoryBarrier acquire{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                               0,
                               0,
                               VK_ACCESS_SHADER_READ_BIT,
                               VK_IMAGE_LAYOUT_GENERAL,
                               di.imageLayout,
                               VK_QUEUE_FAMILY_FOREIGN_EXT,
                               q,
                               im,
                               range};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, 0, 0, 0, 1,
                       &acquire);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout,
                          0, 1, &set, 0, 0);
  vkCmdDispatch(cmd, 4, 1, 1);
  VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER, 0,
                       VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                       VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, 0, 0, 0);
  C(vkEndCommandBuffer(cmd));
  VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &cmd};
  C(vkQueueSubmit(queue, 1, &sub, 0));
  C(vkQueueWaitIdle(queue));
  void *data;
  C(vkMapMemory(d, om, 0, 64, 0, &data));
  float *v = (float *)data;
  for (int j = 0; j < 16; j += 4)
    printf("sample %d: %.5f %.5f %.5f %.5f", j / 4, v[j], v[j + 1], v[j + 2],
           v[j + 3]);
}
