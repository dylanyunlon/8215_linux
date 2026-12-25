#ifndef VIDEO_FFCOMPAT_H
#define VIDEO_FFCOMPAT_H

#include <libavutil/avutil.h>

#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(57, 24, 100)
#define HCN_FF_NEW_CHLAYOUT 1
#endif

#endif
