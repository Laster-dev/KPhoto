#include "heif_avif_codec.hpp"
#include "exif_parser.hpp"
#include "icc_profile.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#if defined(KPHOTO_HAS_HEIF_AVIF)
#include <libheif/heif.h>
#endif

namespace kphoto {

#if defined(KPHOTO_HAS_HEIF_AVIF)
namespace {

uint32_t rd32be(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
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

class HeifAvifCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "libheif"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Heif || fmt == ImageFormat::Avif;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions& opt, DecodedImage& out) const override {
        if (bytes.size() < 12) {
            out.error_message = "HEIF/AVIF 文件过短";
            return false;
        }

        heif_context* ctx = heif_context_alloc();
        if (!ctx) {
            out.error_message = "无法分配 libheif 上下文";
            return false;
        }

        heif_error err = heif_context_read_from_memory_without_copy(ctx, bytes.data(), bytes.size(), nullptr);
        if (err.code != heif_error_Ok) {
            out.error_message = err.message ? std::string("HEIF/AVIF 解析失败：") + err.message : "HEIF/AVIF 解析失败";
            heif_context_free(ctx);
            return false;
        }

        heif_image_handle* handle = nullptr;
        err = heif_context_get_primary_image_handle(ctx, &handle);
        if (err.code != heif_error_Ok || !handle) {
            out.error_message = err.message ? std::string("无法获取主图像：") + err.message : "无法获取 HEIF/AVIF 主图像";
            heif_context_free(ctx);
            return false;
        }

        // Extract EXIF metadata if present
        heif_item_id exif_id = 0;
        if (heif_image_handle_get_list_of_metadata_block_IDs(handle, "Exif", &exif_id, 1) == 1) {
            const size_t exif_sz = heif_image_handle_get_metadata_size(handle, exif_id);
            if (exif_sz > 10 && exif_sz <= 16u * 1024u * 1024u) {
                std::vector<uint8_t> exif_buf(exif_sz);
                if (heif_image_handle_get_metadata(handle, exif_id, exif_buf.data()).code == heif_error_Ok) {
                    // ISO/IEC 23008-12 Exif block starts with 4-byte BE offset to TIFF header
                    const uint32_t tiff_off = rd32be(exif_buf.data());
                    const size_t start = 4u + static_cast<size_t>(tiff_off);
                    if (start + 8 <= exif_buf.size()) {
                        out.exif = parse_exif_from_image(
                            std::span<const uint8_t>(exif_buf.data() + start, exif_buf.size() - start),
                            ImageFormat::Tiff);
                    }
                }
            }
        }

        // Extract embedded ICC profile if present
        std::vector<uint8_t> icc_bytes;
        const heif_color_profile_type prof_type = heif_image_handle_get_color_profile_type(handle);
        if (prof_type == heif_color_profile_type_prof || prof_type == heif_color_profile_type_rICC) {
            const size_t icc_sz = heif_image_handle_get_raw_color_profile_size(handle);
            if (icc_sz > 0 && icc_sz <= 16u * 1024u * 1024u) {
                icc_bytes.resize(icc_sz);
                if (heif_image_handle_get_raw_color_profile(handle, icc_bytes.data()).code != heif_error_Ok) {
                    icc_bytes.clear();
                }
            }
        }

        heif_image* himg = nullptr;
        err = heif_decode_image(handle, &himg, heif_colorspace_RGB, heif_chroma_interleaved_RGBA, nullptr);
        if (err.code != heif_error_Ok || !himg) {
            out.error_message = err.message ? std::string("HEIF/AVIF 解码失败：") + err.message : "HEIF/AVIF 解码失败";
            heif_image_handle_release(handle);
            heif_context_free(ctx);
            return false;
        }

        const int iw = heif_image_get_width(himg, heif_channel_interleaved);
        const int ih = heif_image_get_height(himg, heif_channel_interleaved);
        int stride = 0;
        const uint8_t* plane = heif_image_get_plane_readonly(himg, heif_channel_interleaved, &stride);
        if (!plane || iw <= 0 || ih <= 0 || stride < iw * 4) {
            out.error_message = "HEIF/AVIF 像素平面无效";
            heif_image_release(himg);
            heif_image_handle_release(handle);
            heif_context_free(ctx);
            return false;
        }

        const uint32_t w = static_cast<uint32_t>(iw);
        const uint32_t h = static_cast<uint32_t>(ih);
        std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u);
        for (uint32_t y = 0; y < h; ++y) {
            std::memcpy(rgba.data() + static_cast<size_t>(y) * w * 4u,
                        plane + static_cast<size_t>(y) * static_cast<size_t>(stride),
                        static_cast<size_t>(w) * 4u);
        }

        heif_image_release(himg);
        heif_image_handle_release(handle);
        heif_context_free(ctx);

        uint32_t final_w = w;
        uint32_t final_h = h;
        if (opt.max_dimension > 0 && std::max(w, h) > opt.max_dimension) {
            const double scale = static_cast<double>(opt.max_dimension) / static_cast<double>(std::max(w, h));
            final_w = std::max<uint32_t>(1u, static_cast<uint32_t>(std::lround(w * scale)));
            final_h = std::max<uint32_t>(1u, static_cast<uint32_t>(std::lround(h * scale)));
            rgba = downsample_rgba8_bilinear(rgba.data(), w, h, final_w, final_h);
        }

        out.original_width = final_w;
        out.original_height = final_h;
        out.buffer = ktui::ImageBuffer::from_rgba8(final_w, final_h, std::move(rgba));
        if (!out.buffer || !out.buffer->valid()) {
            out.error_message = "无法创建 HEIF/AVIF 图像缓冲";
            return false;
        }

        if (opt.apply_icc_profile && !icc_bytes.empty()) {
            out.icc_applied = apply_icc_profile_to_buffer(
                *out.buffer, icc_bytes, {}, out.icc_profile_name);
        }
        return true;
    }
};

} // namespace

std::unique_ptr<IImageCodec> create_heif_avif_codec() {
    return std::make_unique<HeifAvifCodec>();
}

#else

std::unique_ptr<IImageCodec> create_heif_avif_codec() {
    return nullptr;
}

#endif

} // namespace kphoto
