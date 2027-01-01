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

std::shared_ptr<ktui::ImageBuffer> decode_jpeg_chunk_with_tables(
    const uint8_t* raw, size_t raw_len,
    const uint8_t* tables, size_t tables_len) {
    if (!raw || raw_len < 2) return nullptr;
    if (tables && tables_len >= 4) {
        size_t tlen = tables_len;
        if (tables[tlen - 2] == 0xFF && tables[tlen - 1] == 0xD9) {
            tlen -= 2;
        }
        const uint8_t* rptr = raw;
        size_t rlen = raw_len;
        if (rlen >= 2 && rptr[0] == 0xFF && rptr[1] == 0xD8) {
            rptr += 2;
            rlen -= 2;
        }
        std::vector<uint8_t> merged;
        merged.reserve(tlen + rlen);
        merged.insert(merged.end(), tables, tables + tlen);
        merged.insert(merged.end(), rptr, rptr + rlen);
        return ktui::ImageBuffer::load_memory(merged.data(), merged.size(), 0);
    }
    return ktui::ImageBuffer::load_memory(raw, raw_len, 0);
}

void extract_jpeg_tables_from_ifd(std::span<const uint8_t> bytes, uint64_t ifd_off,
                                  const uint8_t*& out_ptr, size_t& out_len) noexcept {
    out_ptr = nullptr;
    out_len = 0;
    if (bytes.size() < 8 || ifd_off == 0) return;
    const bool le = (bytes[0] == 'I' && bytes[1] == 'I');
    const bool be = (bytes[0] == 'M' && bytes[1] == 'M');
    if (!le && !be) return;

    auto rd16 = [&](size_t o) -> uint16_t {
        return le ? static_cast<uint16_t>(bytes[o] | (bytes[o + 1] << 8))
                  : static_cast<uint16_t>((bytes[o] << 8) | bytes[o + 1]);
    };
    auto rd32 = [&](size_t o) -> uint32_t {
        return le ? (static_cast<uint32_t>(bytes[o]) | (static_cast<uint32_t>(bytes[o + 1]) << 8) |
                     (static_cast<uint32_t>(bytes[o + 2]) << 16) | (static_cast<uint32_t>(bytes[o + 3]) << 24))
                  : ((static_cast<uint32_t>(bytes[o]) << 24) | (static_cast<uint32_t>(bytes[o + 1]) << 16) |
                     (static_cast<uint32_t>(bytes[o + 2]) << 8) | static_cast<uint32_t>(bytes[o + 3]));
    };
    auto rd64 = [&](size_t o) -> uint64_t {
        const uint64_t a = rd32(o);
        const uint64_t b = rd32(o + 4);
        return le ? (a | (b << 32)) : ((a << 32) | b);
    };

    const uint16_t magic = rd16(2);
    if (magic == 42) {
        if (ifd_off + 2 > bytes.size()) return;
        const uint16_t n = rd16(static_cast<size_t>(ifd_off));
        size_t pos = static_cast<size_t>(ifd_off) + 2;
        for (uint16_t i = 0; i < n && pos + 12 <= bytes.size(); ++i, pos += 12) {
            if (rd16(pos) == TIFFTAG_JPEGTABLES) {
                const uint32_t cnt = rd32(pos + 4);
                const uint32_t off = rd32(pos + 8);
                if (cnt >= 4 && static_cast<uint64_t>(off) + cnt <= bytes.size()) {
                    out_ptr = bytes.data() + off;
                    out_len = cnt;
                }
                return;
            }
        }
    } else if (magic == 43) {
        if (ifd_off + 8 > bytes.size()) return;
        const uint64_t n = rd64(static_cast<size_t>(ifd_off));
        size_t pos = static_cast<size_t>(ifd_off) + 8;
        for (uint64_t i = 0; i < n && pos + 20 <= bytes.size(); ++i, pos += 20) {
            if (rd16(pos) == TIFFTAG_JPEGTABLES) {
                const uint64_t cnt = rd64(pos + 4);
                const uint64_t off = rd64(pos + 12);
                if (cnt >= 4 && cnt <= 16ULL * 1024ULL * 1024ULL && off + cnt <= bytes.size()) {
                    out_ptr = bytes.data() + off;
                    out_len = static_cast<size_t>(cnt);
                }
                return;
            }
        }
    }
}

bool decode_jpeg_tiff_fallback(TIFF* tif, std::span<const uint8_t> file_bytes,
                               uint32_t w, uint32_t h, std::vector<uint8_t>& out_rgba) {
    uint16_t comp = 0;
    if (!TIFFGetField(tif, TIFFTAG_COMPRESSION, &comp) || comp != COMPRESSION_JPEG) {
        return false;
    }

    uint32_t tables_len_u32 = 0;
    void* tables_ptr = nullptr;
    const uint8_t* tables = nullptr;
    size_t tables_len = 0;
    if (TIFFGetField(tif, TIFFTAG_JPEGTABLES, &tables_len_u32, &tables_ptr) && tables_ptr && tables_len_u32 >= 4) {
        tables = static_cast<const uint8_t*>(tables_ptr);
        tables_len = tables_len_u32;
    } else {
        extract_jpeg_tables_from_ifd(file_bytes, static_cast<uint64_t>(TIFFCurrentDirOffset(tif)), tables, tables_len);
    }

    out_rgba.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0);
    bool any_decoded = false;

    if (TIFFIsTiled(tif)) {
        uint32_t tw = 0, th = 0;
        uint64_t* byte_counts = nullptr;
        if (!TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tw) ||
            !TIFFGetField(tif, TIFFTAG_TILELENGTH, &th) ||
            !TIFFGetField(tif, TIFFTAG_TILEBYTECOUNTS, &byte_counts) ||
            tw == 0 || th == 0 || !byte_counts) {
            return false;
        }
        const ttile_t num_tiles = TIFFNumberOfTiles(tif);
        std::vector<uint8_t> raw_buf;
        for (uint32_t ty = 0; ty < h; ty += th) {
            for (uint32_t tx = 0; tx < w; tx += tw) {
                const ttile_t tidx = TIFFComputeTile(tif, tx, ty, 0, 0);
                if (tidx >= num_tiles) continue;
                const uint64_t bc = byte_counts[tidx];
                if (bc < 2 || bc > 64ULL * 1024ULL * 1024ULL) continue;
                raw_buf.resize(static_cast<size_t>(bc));
                const tmsize_t nread = TIFFReadRawTile(tif, tidx, raw_buf.data(), static_cast<tmsize_t>(bc));
                if (nread <= 0) continue;
                auto tile = decode_jpeg_chunk_with_tables(raw_buf.data(), static_cast<size_t>(nread), tables, tables_len);
                if (!tile || !tile->valid()) continue;
                any_decoded = true;
                const uint32_t copy_w = std::min<uint32_t>({tw, tile->width, w - tx});
                const uint32_t copy_h = std::min<uint32_t>({th, tile->height, h - ty});
                for (uint32_t row = 0; row < copy_h; ++row) {
                    std::memcpy(
                        out_rgba.data() + (static_cast<size_t>(ty + row) * w + tx) * 4u,
                        tile->pixels.data() + static_cast<size_t>(row) * tile->width * 4u,
                        static_cast<size_t>(copy_w) * 4u);
                }
            }
        }
    } else {
        uint32_t rps = h;
        (void)TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &rps);
        if (rps == 0) rps = h;
        uint64_t* byte_counts = nullptr;
        if (!TIFFGetField(tif, TIFFTAG_STRIPBYTECOUNTS, &byte_counts) || !byte_counts) {
            return false;
        }
        const tstrip_t num_strips = TIFFNumberOfStrips(tif);
        std::vector<uint8_t> raw_buf;
        for (uint32_t sy = 0; sy < h; sy += rps) {
            const tstrip_t sidx = TIFFComputeStrip(tif, sy, 0);
            if (sidx >= num_strips) continue;
            const uint64_t bc = byte_counts[sidx];
            if (bc < 2 || bc > 64ULL * 1024ULL * 1024ULL) continue;
            raw_buf.resize(static_cast<size_t>(bc));
            const tmsize_t nread = TIFFReadRawStrip(tif, sidx, raw_buf.data(), static_cast<tmsize_t>(bc));
            if (nread <= 0) continue;
            auto strip = decode_jpeg_chunk_with_tables(raw_buf.data(), static_cast<size_t>(nread), tables, tables_len);
            if (!strip || !strip->valid()) continue;
            any_decoded = true;
            const uint32_t copy_w = std::min<uint32_t>(w, strip->width);
            const uint32_t copy_h = std::min<uint32_t>({rps, strip->height, h - sy});
            for (uint32_t row = 0; row < copy_h; ++row) {
                std::memcpy(
                    out_rgba.data() + static_cast<size_t>(sy + row) * w * 4u,
                    strip->pixels.data() + static_cast<size_t>(row) * strip->width * 4u,
                    static_cast<size_t>(copy_w) * 4u);
            }
        }
    }
    return any_decoded;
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

            std::vector<uint8_t> rgba;
            std::vector<uint32_t> raster(static_cast<size_t>(w) * h);
            if (TIFFReadRGBAImageOriented(tif, w, h, raster.data(), ORIENTATION_TOPLEFT, 0)) {
                rgba.resize(static_cast<size_t>(w) * h * 4u);
                for (size_t i = 0; i < raster.size(); ++i) {
                    const uint32_t px = raster[i];
                    rgba[i * 4u + 0] = static_cast<uint8_t>(TIFFGetR(px));
                    rgba[i * 4u + 1] = static_cast<uint8_t>(TIFFGetG(px));
                    rgba[i * 4u + 2] = static_cast<uint8_t>(TIFFGetB(px));
                    rgba[i * 4u + 3] = static_cast<uint8_t>(TIFFGetA(px));
                }
                raster.clear();
                raster.shrink_to_fit();
            } else {
                raster.clear();
                raster.shrink_to_fit();
                if (!decode_jpeg_tiff_fallback(tif, bytes, w, h, rgba)) {
                    continue;
                }
            }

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
            if (opt.first_frame_only) break;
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
