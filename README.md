# HarmonyOS 解码器 P010 → Vulkan External Memory 真机复现与排查

**实测结论**　在 HUAWEI Mate 60（BRA-AL00，HarmonyOS 7.0.0.111，Maleoon 910）上，HEVC Main 10 解码输出的 P010 可直接导入 Vulkan。两次独立运行、每次四个采样点，Y、Cb、Cr 还原到 10 bit 后均与 FFmpeg 软件解码一致。测试没有把解码帧拷到 CPU 再上传，只读回了 GPU 写出的 64 字节采样结果。

**给接手调试的 AI**　先对照下方参数和附录源码，在色彩转换、HDR 处理及显示之前输出原始 vec4。先验证能否读到色度，再排查最终显示。请记录当前代码和实测路径的差异、每个 Vulkan 调用的返回值及四个样本，逐项修改并复测。本次没有检查失败项目的源码，不能确定它出错的具体原因。

## 自动核对采样结果

在仓库根目录使用 Python 3.8+ 和 FFmpeg。第一条命令核对仓库中的历史日志，第二条用于你自己的探针日志。脚本在电脑上运行，不会连接手机或执行 Vulkan。

```sh
python verify.py
python verify.py device.txt --ffmpeg /path/to/ffmpeg
```

[verify.py](verify.py) 每次用 FFmpeg 解码仓库中的 test.hevc，对照每组四个样本的 Y、Cb、Cr。默认日志应输出 8 行 PASS。退出码 0 表示逐码值相同，1 表示分量不匹配，2 表示输入、样本顺序或解码出错。

对比自己的结果时，请使用同一测试帧、下文的 RGB_IDENTITY 设置和采样坐标。device.txt 应为 UTF-8，只保留 CDXP010 标签的完整运行记录，允许带 hilog 前缀。每组按顺序输出 sample 0 至 3，格式见 [results.txt](results.txt)。若仅 Y 符合，先比较 Cr 和 Cb 是固定值还是相互交换，分别排查色度采样和通道映射。

## 1. 先看成功时的数据

测试文件为 512 × 256 的单帧 test.hevc。四个采样点位于画面中线，归一化 x 分别为 0.125、0.375、0.625、0.875，y 为 0.5。左右亮度接近，色度互换。以下是实际解码值，编码前设置的常量不能用作逐码值比对。

| 样本 | Shader 返回的 R、G、B、A | Vulkan 还原 Y、Cb、Cr | FFmpeg Y、Cb、Cr |
|---|---|---|---|
| 0、1 左侧 | 0.67644, 0.50244, 0.32454, 1.00000 | 514, 332, 692 | 514, 332, 692 |
| 2、3 右侧 | 0.32454, 0.49853, 0.67644, 1.00000 | 510, 692, 332 | 510, 692, 332 |

本次使用 **RGB_IDENTITY**。在本次驱动返回的组件映射下，采样结果按 **Cr、Y、Cb、A** 排列。直接看 G 会接近灰色。R 和 B 在左右两侧反向变化，证明两个色度分量都已到达 Shader。

```glsl
vec4 s = textureLod(img, uv, 0.0);
vec3 yCbCr = s.gbr;
ivec3 code10 = ivec3(round(yCbCr * 1023.0));
```

这是归一化采样值，不需要再右移 6 位。该通道顺序用于复现实测的 identity 路径。若已启用 YCbCr 到 RGB 的矩阵转换，不能再套用上述重排。这里未验证最终 RGB 显示、色调映射或 HDR 元数据处理。

## 2. 按顺序复现

### A. 先确认解码器实际输出

使用 OH_VideoDecoder_CreateByMime("video/hevc") 和异步回调，输入完整单帧 HEVC 码流，再送 EOS。探针请求 OH_MD_KEY_PIXEL_FORMAT = 2（NV12），在输出回调对 OH_AVBuffer 调用 OH_AVBuffer_GetNativeBuffer，再用 OH_NativeBuffer_GetConfig 核对。不能只凭请求值或视频源位深判断输出格式。

| 实测项目 | 值 |
|---|---|
| 解码器输出描述 | pixel_format = 2，pixel_format_string = NV12_10bit |
| NativeBuffer | NATIVEBUFFER_PIXEL_FMT_YCBCR_P010 = 35，宽 512，高 256，stride 1024，usage 0x8029 |
| 同一 SDK 的另一种顺序 | YCRCB_P010 = 36，本次未测 |

探针在输出回调内完成 GPU 读回，期间不归还解码帧。移植时使用实际尺寸，区分像素宽度和 stride。若只能取得普通字节缓冲，或实际输出为 8 bit，先解决解码输出路径差异。

### B. 保留驱动返回的 externalFormat

使用 Vulkan 1.1，启用 VK_OHOS_external_memory、VK_EXT_queue_family_foreign 和 samplerYcbcrConversion，选择支持 compute 的队列。移植前检查设备扩展和特性。

通过 vkGetDeviceProcAddr 加载 vkGetNativeBufferPropertiesOHOS。把 VkNativeBufferFormatPropertiesOHOS 接到 VkNativeBufferPropertiesOHOS.pNext，再查询同一帧的 NativeBuffer。实测返回值如下。

```text
format = 0 (VK_FORMAT_UNDEFINED)
externalFormat = 1000156013
formatFeatures = 0x861001
suggestedYcbcrModel = 4
suggestedYcbcrRange = 1
suggestedXChromaOffset = 0
suggestedYChromaOffset = 0
allocationSize = 397312
memoryTypeBits = 0x2
```

**最值得比对的是两条 pNext 链。** 此处 format 为 0，externalFormat 非零。将其作为驱动给出的外部格式标识使用，保留原始值，不强转为 VkFormat，也不要硬编码本机的数字。

```text
VkImageCreateInfo (format = VK_FORMAT_UNDEFINED)
  → VkExternalMemoryImageCreateInfo
      handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OH_NATIVE_BUFFER_BIT_OHOS
  → VkExternalFormatOHOS (externalFormat = f.externalFormat)

VkSamplerYcbcrConversionCreateInfo (format = VK_FORMAT_UNDEFINED)
  → VkExternalFormatOHOS (同一个 externalFormat)
```

图像使用 2D、OPTIMAL、SAMPLED、单 mip、单层、单采样。分配链为 VkMemoryAllocateInfo → VkImportNativeBufferInfoOHOS（原始 NativeBuffer）→ VkMemoryDedicatedAllocateInfo（刚创建的 image）。使用返回的 allocationSize 和允许的内存类型，本次掩码 0x2 对应索引 1。用偏移 0 调用 vkBindImageMemory。不要按宽高推算导入大小。

### C. 在 view 和 sampler 上使用同一个 conversion

- ycbcrModel 显式选 VK_SAMPLER_YCBCR_MODEL_CONVERSION_RGB_IDENTITY。本次没有使用驱动返回的 suggestedYcbcrModel = 4，目的是检查原始分量。
- range、components、x/yChromaOffset 分别取驱动返回的 suggestedYcbcrRange、samplerYcbcrConversionComponents 和两个 suggested 偏移。chromaFilter 为 NEAREST。
- VkImageViewCreateInfo 和 VkSamplerCreateInfo 的 pNext 均挂 VkSamplerYcbcrConversionInfo，引用同一 conversion。view.format 仍取 f.format，view 自身使用 identity swizzle，aspect 取 VK_IMAGE_ASPECT_COLOR_BIT。整个图像用一个 sampler2D 采样，未单独访问 PLANE_0 或 PLANE_1。
- min/mag 使用 NEAREST，三个地址模式均为 CLAMP_TO_EDGE。binding 0 为 COMBINED_IMAGE_SAMPLER，布局中 pImmutableSamplers 指向该 sampler。探针为此类型预留 4 个池描述符。binding 1 为 STORAGE_BUFFER，存放四个 vec4。

### D. 同步和读回

实测 acquire barrier 从 VK_QUEUE_FAMILY_FOREIGN_EXT 转入 compute 队列族，GENERAL → SHADER_READ_ONLY_OPTIMAL，目标访问 SHADER_READ，目标阶段 COMPUTE_SHADER。描述符使用相同的只读布局。创建时 initialLayout 默认值与获取外部帧时 barrier 的 oldLayout 是两个不同字段。

调用 vkCmdDispatch(4, 1, 1)，随后从 COMPUTE_SHADER / SHADER_WRITE 同步到 HOST / HOST_READ，提交后 vkQueueWaitIdle，映射 HOST_VISIBLE | HOST_COHERENT 的输出缓冲。仅此输出缓冲映射到 CPU。

## 3. 按现象定位

| 现象 | 下一步 |
|---|---|
| format 为 0 就直接退出 | 打印 externalFormat，检查查询结构链以及 image 和 conversion 两处外部格式链。 |
| 只有单个通道或只拿到 Y | 检查是否按 R16、单平面或 PLANE_0 建 view。对照 COLOR aspect、完整 conversion、immutable sampler 和 vec4 写回。 |
| R、B 可变化，但画面灰或偏色 | 在显示前读回 vec4，核对 identity 与矩阵转换、通道重排、是否重复转换及色彩范围。 |
| 所有通道为常量、全零或不稳定 | 检查描述符绑定、实际图像尺寸、队列所有权、生产者完成信号、帧是否提前归还和读回同步。 |
| 仅其他设备或其他解码模式失败 | 保存设备、驱动、NativeBuffer 格式和完整查询结果。此测试未覆盖其他 GPU、Surface 输出或受保护内容。 |

## 4. 复测材料与限制

仓库包含 [test.hevc](test.hevc)、[两次实测日志](results.txt)（省略进程信息、时间和指针地址）、[解码入口](probe.cpp)、[Vulkan 代码](gpu.h) 和 [计算着色器](sample.comp)。clip.h 内嵌同一条 HEVC 码流，shader.h 内嵌 SPIR-V。附录也直接收录关键源码，单发本文即可对照。可用以下命令重建着色器、生成软件参考帧和读取设备日志。

```sh
glslangValidator -V sample.comp --vn shader -o shader.h
ffmpeg -i test.hevc -frames:v 1 -pix_fmt yuv420p10le -f rawvideo ref.yuv
hdc shell "hilog -x -T CDXP010"
```

参考帧为小端 16 位容器的平面 Y、Cb、Cr，依次为 512×256、256×128、256×128 个样本。取 Y 坐标 (x,128)，色度坐标 (x/2,64)，x 为 64、192、320、448。不要把 FFmpeg 参考文件按交错 P010 解读。

**集成边界**　原测试在已签名的 HarmonyOS ARM64 应用中运行，链接 native_media_vdec、native_media_core、native_media_codecbase、native_buffer、vulkan、hilog_ndk.z。配套文件为探针源码，不含完整 HAP 工程或签名。探针只跑单帧，固定尺寸，包含进程退出、阻塞等待和简化的错误处理。移植到播放器时请去掉 exit/_exit，检查输入容量、队列与内存类型，按实际生产者协议处理 fence 和所有权交还，GPU 完成后释放导入资源、解除 NativeBuffer 引用并归还解码输出。不要直接把探针作为播放循环。

## 附录　实测源码

### sample.comp

```glsl
#version 450
layout(binding=0) uniform sampler2D img;
layout(binding=1,std430) buffer Out {vec4 result[];};
layout(local_size_x=1) in;
void main(){uint i=gl_GlobalInvocationID.x;result[i]=textureLod(img,vec2((float(i)+0.5)/4.,0.5),0.);}
```

### probe.cpp

```cpp
#include <cstdio>
#include <cstdlib>
#include <multimedia/player_framework/native_avcodec_videodecoder.h>
#include <native_buffer/native_buffer.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_ohos.h>
#include "pre.h"
#define C(x)                                                                   \
  do {                                                                         \
    int r = (x);                                                               \
    if (r) {                                                                   \
      printf("%s => %d\n", #x, r);                                             \
      exit(1);                                                                 \
    }                                                                          \
  } while (0)
void gpu(OH_NativeBuffer *);
void input(OH_AVCodec *d, unsigned i, OH_AVBuffer *b, void *) {
  static int n = 0;
  OH_AVCodecBufferAttr a{};
  if (!n++) {
    a.size = sizeof clip;
    memcpy(OH_AVBuffer_GetAddr(b), clip, a.size);
    printf("bytes %d\n", a.size);
  } else if (n == 2)
    a.flags = AVCODEC_BUFFER_FLAGS_EOS;
  else
    return;
  C(OH_AVBuffer_SetBufferAttr(b, &a));
  C(OH_VideoDecoder_PushInputBuffer(d, i));
}
void output(OH_AVCodec *d, unsigned i, OH_AVBuffer *b, void *) {
  auto p = OH_AVBuffer_GetNativeBuffer(b);
  printf("native %p\n", p);
  if (!p)
    _exit(2);
  OH_NativeBuffer_Config c{};
  OH_NativeBuffer_GetConfig(p, &c);
  printf("%dx%d fmt %d stride %d usage %x\n", c.width, c.height, c.format,
         c.stride, c.usage);
  gpu(p);
  _exit(0);
}
int main() {
  printf("begin");
  auto d = OH_VideoDecoder_CreateByMime("video/hevc");
  OH_AVCodecCallback cb{
      [](OH_AVCodec *, int e, void *) { printf("err %d\n", e); },
      [](OH_AVCodec *, OH_AVFormat *f, void *) {
        puts(OH_AVFormat_DumpInfo(f));
      },
      input, output};
  C(OH_VideoDecoder_RegisterCallback(d, cb, nullptr));
  auto f = OH_AVFormat_CreateVideoFormat("video/hevc", 512, 256);
  OH_AVFormat_SetIntValue(f, OH_MD_KEY_PIXEL_FORMAT, 2);
  C(OH_VideoDecoder_Configure(d, f));
  C(OH_VideoDecoder_Prepare(d));
  C(OH_VideoDecoder_Start(d));
  sleep(20);
  return 0;
}
#include "gpu.h"
```

### gpu.h

```cpp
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
```
