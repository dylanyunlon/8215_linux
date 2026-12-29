#ifndef VIDEO_CONVERT_H
#define VIDEO_CONVERT_H

#include <stdint.h>
#include <vector>

enum {
    VCONV_RGB565 = 1,
    VCONV_BGRA = 2
};

class YuvConverter {
public:
    YuvConverter();
    void set_force_scalar(bool on) { force_scalar_ = on; }
    static bool has_neon();
    bool convert(const uint8_t *y, int ystride, const uint8_t *u, int ustride, const uint8_t *v,
                 int vstride, int src_w, int src_h, bool full_range, bool bt709, uint8_t *dst,
                 int dst_stride, int dst_w, int dst_h, int out_format);

private:
    bool convert_neon(const uint8_t *y, int ystride, const uint8_t *u, int ustride, const uint8_t *v,
                      int vstride, int src_w, int src_h, bool full_range, bool bt709, uint8_t *dst,
                      int dst_stride, int dst_w, int dst_h, int out_format);
    std::vector<int> xs_;
    std::vector<uint8_t> row_;
    int cached_src_w_;
    int cached_dst_w_;
    bool force_scalar_;
};

#endif
