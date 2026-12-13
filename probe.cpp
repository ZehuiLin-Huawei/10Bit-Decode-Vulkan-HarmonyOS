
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

