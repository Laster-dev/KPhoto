#include "tiff_codec.hpp"
#include "icc_profile.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#if defined(KPHOTO_HAS_TIFF)
#include <tiffio.h>
#endif

namespace kphoto {

#if defined(KPHOTO_HAS_TIFF)
namespace {

struct TiffMemStream {
    const uint8_t* data{nullptr};
    size_t size{0};
    size_t offset{0};
};

tmsize_t tiff_mem_read(thandle_t handle, void* buf, tmsize_t size) {
    auto* s = static_cast<TiffMemStream*>(handle);
    if (!s || size <= 0 || s->offset >= s->size) return 0;
    const size_t avail = s->size - s->offset;
    const size_t to_read = std::min<size_t>(static_cast<size_t>(size), avail);
    std::memcpy(buf, s->data + s->offset, to_read);
    s->offset += to_read;
    return static_cast<tmsize_t>(to_read);
}

tmsize_t tiff_mem_write(thandle_t, void*, tmsize_t) {
    return 0; // read-only
}

toff_t tiff_mem_seek(thandle_t handle, toff_t off, int whence) {
    auto* s = static_cast<TiffMemStream*>(handle);
    if (!s) return static_cast<toff_t>(-1);
    int64_t next = 0;
    switch (whence) {
        case SEEK_SET: next = static_cast<int64_t>(off); break;
        case SEEK_CUR: next = static_cast<int64_t>(s->offset) + static_cast<int64_t>(off); break;
        case SEEK_END: next = static_cast<int64_t>(s->size) + static_cast<int64_t>(off); break;
        default: return static_cast<toff_t>(-1);
    }
    if (next < 0) return static_cast<toff_t>(-1);
    s->offset = static_cast<size_t>(next);
    return static_cast<toff_t>(s->offset);
}

int tiff_mem_close(thandle_t) {
    return 0;
}

toff_t tiff_mem_size(thandle_t handle) {
    auto* s = static_cast<TiffMemStream*>(handle);
    return s ? static_cast<toff_t>(s->size) : 0;
}

int tiff_mem_map(thandle_t, void**, toff_t*) {
    return 0;
}

void tiff_mem_unmap(thandle_t, void*, toff_t) {}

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

class TiffCodec final : public IImageCodec {
public:
    TiffCodec() {
        // Silence libtiff stderr diagnostics for malformed tags
        TIFFSetErrorHandler(nullptr);
        TIFFSetWarningHandler(nullptr);
    }

    const char* name() const noexcept override { return "libtiff"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Tiff;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions& opt, DecodedImage& out) const override {
        if (bytes.size() < 8) {
            out.error_message = "TIFF 文件过短";
            return false;
        }

        TiffMemStream stream{bytes.data(), bytes.size(), 0};
        TIFF* tif = TIFFClientOpen(
            "memory.tiff", "rm", &stream,
            tiff_mem_read, tiff_mem_write, tiff_mem_seek,
            tiff_mem_close, tiff_mem_size, tiff_mem_map, tiff_mem_unmap);
        if (!tif) {
            out.error_message = "无法打开 TIFF 数据流";
            return false;
        }

        constexpr size_t kMaxPages = 64;
        constexpr uint64_t kMaxTotalBytes = 192ULL * 1024ULL * 1024ULL;
        uint64_t total_bytes = 0;

        std::vector<std::shared_ptr<ktui::ImageBuffer>> pages;

        do {
            uint32_t w = 0, h = 0;
            if (!TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &w) ||
                !TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &h) ||
                w == 0 || h == 0 ||
                static_cast<uint64_t>(w) * h > 64ULL * 1024ULL * 1024ULL) {
                continue;
            }

            std::vector<uint32_t> raster(static_cast<size_t>(w) * h);
            if (!TIFFReadRGBAImageOriented(tif, w, h, raster.data(), ORIENTATION_TOPLEFT, 0)) {
                continue;
            }

            std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u);
            for (size_t i = 0; i < raster.size(); ++i) {
                const uint32_t px = raster[i];
                rgba[i * 4u + 0] = static_cast<uint8_t>(TIFFGetR(px));
                rgba[i * 4u + 1] = static_cast<uint8_t>(TIFFGetG(px));
                rgba[i * 4u + 2] = static_cast<uint8_t>(TIFFGetB(px));
                rgba[i * 4u + 3] = static_cast<uint8_t>(TIFFGetA(px));
            }
            raster.clear();
            raster.shrink_to_fit();

            uint32_t final_w = w;
            uint32_t final_h = h;
            if (opt.max_dimension > 0 && std::max(w, h) > opt.max_dimension) {
                const double scale = static_cast<double>(opt.max_dimension) / static_cast<double>(std::max(w, h));
                final_w = std::max<uint32_t>(1u, static_cast<uint32_t>(std::lround(w * scale)));
                final_h = std::max<uint32_t>(1u, static_cast<uint32_t>(std::lround(h * scale)));
                rgba = downsample_rgba8_bilinear(rgba.data(), w, h, final_w, final_h);
            }

            const uint64_t page_bytes = static_cast<uint64_t>(final_w) * final_h * 4ULL;
            if (!pages.empty() && total_bytes + page_bytes > kMaxTotalBytes) {
                break;
            }

            auto page_buf = ktui::ImageBuffer::from_rgba8(final_w, final_h, std::move(rgba));
            if (!page_buf || !page_buf->valid()) continue;

            // Apply embedded ICC profile per page when present
            if (opt.apply_icc_profile) {
                uint32_t icc_len = 0;
                void* icc_data = nullptr;
                if (TIFFGetField(tif, TIFFTAG_ICCPROFILE, &icc_len, &icc_data) && icc_data && icc_len > 0) {
                    std::string prof_name;
                    const bool applied = apply_icc_profile_to_buffer(
                        *page_buf,
                        std::span<const uint8_t>(static_cast<const uint8_t*>(icc_data), icc_len),
                        {},
                        prof_name);
                    if (out.icc_profile_name.empty() && !prof_name.empty()) {
                        out.icc_profile_name = std::move(prof_name);
                    }
                    if (applied) {
                        out.icc_applied = true;
                    }
                }
            }

            total_bytes += page_bytes;
            pages.push_back(std::move(page_buf));
        } while (pages.size() < kMaxPages && TIFFReadDirectory(tif));

        TIFFClose(tif);

        if (pages.empty()) {
            out.error_message = "TIFF 不含可解码的图像页";
            return false;
        }

        out.current_page = 0;
        out.buffer = pages[0];
        out.original_width = pages[0]->width;
        out.original_height = pages[0]->height;
        if (pages.size() > 1) {
            out.pages = std::move(pages);
        }
        return true;
    }
};

} // namespace

std::unique_ptr<IImageCodec> create_tiff_codec() {
    return std::make_unique<TiffCodec>();
}

#else

std::unique_ptr<IImageCodec> create_tiff_codec() {
    return nullptr;
}

#endif

} // namespace kphoto
