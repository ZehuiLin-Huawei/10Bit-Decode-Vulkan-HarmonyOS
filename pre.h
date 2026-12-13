#include "clip.h"
#include <cstring>
#include <hilog/log.h>
void logprobe(const char *fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  OH_LOG_Print(LOG_APP, LOG_ERROR, 0x1234, "CDXP010", "%{public}s", buf);
}
#define printf logprobe
#define puts(x) logprobe("%s", x)
