#include "jpeg_turbo_codec.hpp"

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <vector>

#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
#include <jpeglib.h>
#endif

namespace kphoto {

#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
namespace {

struct JpegErrorMgr {
    jpeg_error_mgr pub;
    jmp_buf setjmp_buffer;
    char message[JMSG_LENGTH_MAX];
};

void jpeg_error_exit_cb(j_common_ptr cinfo) {
    auto* myerr = reinterpret_cast<JpegErrorMgr*>(cinfo->err);
    (*cinfo->err->format_message)(cinfo, myerr->message);
    longjmp(myerr->setjmp_buffer, 1);
}

void jpeg_output_message_cb(j_common_ptr) {
    // Suppress stderr spam for minor recoverable JPEG warnings
}

std::vector<uint8_t> downsample_rgba8_bilinear(const uint8_t* src, uint32_t sw, uint32_t sh, uint32_t dw, uint32_t dh) {
    std::vector<uint8_t> dst(static_cast<size_t>(dw) * dh * 4u);
    const float sx = static_cast<float>(sw) / static_cast<float>(dw);
    const float sy = static_cast<float>(sh) / static_cast<float>(dh);

    for (uint32_t y = 0; y < dh; ++y) {
        const float fy = (static_cast<float>(y) + 0.5f) * sy - 0.5f;
        const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, static_cast<int>(sh - 1));
        const int y1 = std::min(y0 + 1, static_cast<int>(sh - 1));
        const float wy = std::clamp(fy - static_cast<float>(y0), 0.0f, 1.0f);

        const uint8_t* row0 = src + static_cast<size_t>(y0) * sw * 4u;
        const uint8_t* row1 = src + static_cast<size_t>(y1) * sw * 4u;
        uint8_t* drow = dst.data() + static_cast<size_t>(y) * dw * 4u;

        for (uint32_t x = 0; x < dw; ++x) {
            const float fx = (static_cast<float>(x) + 0.5f) * sx - 0.5f;
            const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, static_cast<int>(sw - 1));
            const int x1 = std::min(x0 + 1, static_cast<int>(sw - 1));
            const float wx = std::clamp(fx - static_cast<float>(x0), 0.0f, 1.0f);

            const uint8_t* p00 = row0 + static_cast<size_t>(x0) * 4u;
            const uint8_t* p10 = row0 + static_cast<size_t>(x1) * 4u;
            const uint8_t* p01 = row1 + static_cast<size_t>(x0) * 4u;
            const uint8_t* p11 = row1 + static_cast<size_t>(x1) * 4u;

            const float w00 = (1.0f - wx) * (1.0f - wy);
            const float w10 = wx * (1.0f - wy);
            const float w01 = (1.0f - wx) * wy;
            const float w11 = wx * wy;

            for (int c = 0; c < 4; ++c) {
                const float v = p00[c] * w00 + p10[c] * w10 + p01[c] * w01 + p11[c] * w11;
                drow[x * 4u + c] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(v)), 0, 255));
            }
        }
    }
    return dst;
}

class JpegTurboCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "libjpeg-turbo"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Jpeg;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions& opt, DecodedImage& out) const override {
        return decode_jpeg_turbo_memory(bytes, opt.max_dimension, out.buffer, out.original_width, out.original_height, out.error_message);
    }
};

} // namespace

bool decode_jpeg_turbo_memory(std::span<const uint8_t> bytes,
                              uint32_t max_dimension,
                              std::shared_ptr<ktui::ImageBuffer>& out_buf,
                              uint32_t& out_w,
                              uint32_t& out_h,
                              std::string& out_err) {
    if (bytes.size() < 4) {
        out_err = "JPEG 数据过短";
        return false;
    }

    jpeg_decompress_struct cinfo{};
    JpegErrorMgr jerr{};
    jerr.message[0] = '\0';

    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpeg_error_exit_cb;
    jerr.pub.output_message = jpeg_output_message_cb;

    std::vector<uint8_t> pixels;
    std::vector<uint8_t> cmyk_row;

    if (setjmp(jerr.setjmp_buffer)) {
        jpeg_destroy_decompress(&cinfo);
        out_err = jerr.message[0] ? std::string("JPEG 解码失败：") + jerr.message : "JPEG 解码失败";
        return false;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, bytes.data(), static_cast<unsigned long>(bytes.size()));

    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        out_err = "无效的 JPEG 文件头";
        return false;
    }

    const uint32_t src_max = std::max<uint32_t>(cinfo.image_width, cinfo.image_height);
    if (cinfo.image_width == 0 || cinfo.image_height == 0 ||
        static_cast<uint64_t>(cinfo.image_width) * cinfo.image_height > 256ULL * 1024ULL * 1024ULL) {
        jpeg_destroy_decompress(&cinfo);
        out_err = "JPEG 尺寸超出安全范围";
        return false;
    }

    // Use libjpeg-turbo fast SIMD DCT downscaling when larger than max_dimension
    if (max_dimension > 0 && src_max > max_dimension) {
        unsigned int best_num = 1;
        for (unsigned int num = 7; num >= 1; --num) {
            const uint32_t scaled = (src_max * num + 7u) / 8u;
            if (scaled <= max_dimension) {
                best_num = num;
                break;
            }
        }
        cinfo.scale_num = best_num;
        cinfo.scale_denom = 8;
    }

    const bool is_cmyk = (cinfo.jpeg_color_space == JCS_CMYK || cinfo.jpeg_color_space == JCS_YCCK);
    cinfo.out_color_space = is_cmyk ? JCS_CMYK : JCS_EXT_RGBA;
    cinfo.dct_method = JDCT_ISLOW;

    jpeg_start_decompress(&cinfo);

    const uint32_t w = cinfo.output_width;
    const uint32_t h = cinfo.output_height;
    if (w == 0 || h == 0) {
        jpeg_destroy_decompress(&cinfo);
        out_err = "JPEG 输出尺寸无效";
        return false;
    }

    const size_t row_stride = static_cast<size_t>(w) * 4u;
    pixels.resize(static_cast<size_t>(h) * row_stride);

    if (is_cmyk) {
        cmyk_row.resize(row_stride);
        JSAMPROW row_ptr = cmyk_row.data();
        while (cinfo.output_scanline < h) {
            const uint32_t y = cinfo.output_scanline;
            jpeg_read_scanlines(&cinfo, &row_ptr, 1);
            uint8_t* dst = pixels.data() + static_cast<size_t>(y) * row_stride;
            for (uint32_t x = 0; x < w; ++x) {
                // Adobe CMYK JPEGs store inverted CMYK values (0 = 100% ink, 255 = 0% ink)
                const uint32_t c = cmyk_row[x * 4u + 0];
                const uint32_t m = cmyk_row[x * 4u + 1];
                const uint32_t yv = cmyk_row[x * 4u + 2];
                const uint32_t k = cmyk_row[x * 4u + 3];
                dst[x * 4u + 0] = static_cast<uint8_t>((c * k + 127u) / 255u);
                dst[x * 4u + 1] = static_cast<uint8_t>((m * k + 127u) / 255u);
                dst[x * 4u + 2] = static_cast<uint8_t>((yv * k + 127u) / 255u);
                dst[x * 4u + 3] = 255u;
            }
        }
    } else {
        while (cinfo.output_scanline < h) {
            uint8_t* dst = pixels.data() + static_cast<size_t>(cinfo.output_scanline) * row_stride;
            JSAMPROW rows[4];
            const uint32_t remain = std::min<uint32_t>(4u, h - cinfo.output_scanline);
            for (uint32_t i = 0; i < remain; ++i) {
                rows[i] = dst + static_cast<size_t>(i) * row_stride;
            }
            jpeg_read_scanlines(&cinfo, rows, remain);
        }
    }

    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);

    uint32_t final_w = w;
    uint32_t final_h = h;
    if (max_dimension > 0 && std::max(w, h) > max_dimension) {
        const double scale = static_cast<double>(max_dimension) / static_cast<double>(std::max(w, h));
        final_w = std::max<uint32_t>(1u, static_cast<uint32_t>(std::lround(w * scale)));
        final_h = std::max<uint32_t>(1u, static_cast<uint32_t>(std::lround(h * scale)));
        pixels = downsample_rgba8_bilinear(pixels.data(), w, h, final_w, final_h);
    }

    out_w = final_w;
    out_h = final_h;
    out_buf = ktui::ImageBuffer::from_rgba8(final_w, final_h, std::move(pixels));
    return out_buf && out_buf->valid();
}

std::unique_ptr<IImageCodec> create_jpeg_turbo_codec() {
    return std::make_unique<JpegTurboCodec>();
}

#else

bool decode_jpeg_turbo_memory(std::span<const uint8_t>, uint32_t, std::shared_ptr<ktui::ImageBuffer>&, uint32_t&, uint32_t&, std::string& out_err) {
    out_err = "libjpeg-turbo 未启用";
    return false;
}

std::unique_ptr<IImageCodec> create_jpeg_turbo_codec() {
    return nullptr;
}

#endif

} // namespace kphoto
