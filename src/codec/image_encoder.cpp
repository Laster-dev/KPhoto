#include "codec/image_encoder.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#if defined(KPHOTO_HAS_ZLIB)
#include <zlib.h>
#endif

#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
#include <csetjmp>
#include <jpeglib.h>
#endif

#if defined(_WIN32)
#include <Windows.h>
#endif

namespace kphoto {

namespace {

inline void push_be32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

inline void push_le16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

inline void push_le32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

uint32_t compute_crc32(const uint8_t* data, size_t len) noexcept {
#if defined(KPHOTO_HAS_ZLIB)
    uLong crc = ::crc32(0L, Z_NULL, 0);
    if (len > 0) {
        crc = ::crc32(crc, data, static_cast<uInt>(len));
    }
    return static_cast<uint32_t>(crc);
#else
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
#endif
}

void append_png_chunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* data, size_t len) {
    push_be32(out, static_cast<uint32_t>(len));
    const size_t type_offset = out.size();
    out.insert(out.end(), type, type + 4);
    if (len > 0 && data) {
        out.insert(out.end(), data, data + len);
    }
    const uint32_t crc = compute_crc32(out.data() + type_offset, 4 + len);
    push_be32(out, crc);
}

const uint8_t* active_pixels_of(const ktui::ImageBuffer& img) noexcept {
    if (!img.frames.empty() && !img.frames.front().pixels.empty()) {
        return img.frames.front().pixels.data();
    }
    return img.pixels.empty() ? nullptr : img.pixels.data();
}

size_t active_pixel_bytes_of(const ktui::ImageBuffer& img) noexcept {
    if (!img.frames.empty() && !img.frames.front().pixels.empty()) {
        return img.frames.front().pixels.size();
    }
    return img.pixels.size();
}

bool write_all_bytes(const std::string& utf8_path, const uint8_t* data, size_t size) {
    if (utf8_path.empty() || !data || size == 0) return false;
    std::FILE* fp = nullptr;
#if defined(_WIN32)
    int wlen = ::MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, nullptr, 0);
    if (wlen <= 1) return false;
    std::wstring wpath(static_cast<size_t>(wlen - 1), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, wpath.data(), wlen);
    fp = ::_wfopen(wpath.c_str(), L"wb");
#else
    fp = std::fopen(utf8_path.c_str(), "wb");
#endif
    if (!fp) return false;
    const size_t written = std::fwrite(data, 1, size, fp);
    const int closed = std::fclose(fp);
    return written == size && closed == 0;
}

} // namespace

bool encode_png_to_memory(const ktui::ImageBuffer& img, std::vector<uint8_t>& out) {
    out.clear();
    const uint8_t* src = active_pixels_of(img);
    if (!src || img.width == 0 || img.height == 0) return false;
    const uint64_t pixel_count = static_cast<uint64_t>(img.width) * static_cast<uint64_t>(img.height);
    if (pixel_count == 0 || pixel_count * 4ULL > active_pixel_bytes_of(img)) return false;

    // Check if image is completely opaque so we can emit compact 24-bit RGB PNG
    bool has_alpha = false;
    for (uint64_t i = 0; i < pixel_count; ++i) {
        if (src[i * 4 + 3] != 255u) {
            has_alpha = true;
            break;
        }
    }

    const uint32_t channels = has_alpha ? 4u : 3u;
    const uint8_t color_type = has_alpha ? 6u : 2u; // 6 = RGBA, 2 = RGB
    const size_t row_bytes = static_cast<size_t>(img.width) * channels;
    const size_t raw_size = (row_bytes + 1u) * static_cast<size_t>(img.height);

    std::vector<uint8_t> raw(raw_size);
    for (uint32_t y = 0; y < img.height; ++y) {
        uint8_t* dst_row = raw.data() + static_cast<size_t>(y) * (row_bytes + 1u);
        const uint8_t* src_row = src + static_cast<size_t>(y) * static_cast<size_t>(img.width) * 4u;
        dst_row[0] = 0; // Filter type 0 (None)
        if (has_alpha) {
            std::memcpy(dst_row + 1, src_row, row_bytes);
        } else {
            uint8_t* p = dst_row + 1;
            for (uint32_t x = 0; x < img.width; ++x) {
                p[x * 3 + 0] = src_row[x * 4 + 0];
                p[x * 3 + 1] = src_row[x * 4 + 1];
                p[x * 3 + 2] = src_row[x * 4 + 2];
            }
        }
    }

    std::vector<uint8_t> zbuf;
#if defined(KPHOTO_HAS_ZLIB)
    uLongf zcap = ::compressBound(static_cast<uLong>(raw.size()));
    zbuf.resize(static_cast<size_t>(zcap));
    if (::compress2(zbuf.data(), &zcap, raw.data(), static_cast<uLong>(raw.size()), 6) != Z_OK) {
        return false;
    }
    zbuf.resize(static_cast<size_t>(zcap));
#else
    // Fallback uncompressed zlib stream (stored DEFLATE blocks)
    zbuf.reserve(raw.size() + (raw.size() / 65535u + 1u) * 5u + 6u);
    zbuf.push_back(0x78u);
    zbuf.push_back(0x01u);
    uint32_t s1 = 1u, s2 = 0u;
    size_t pos = 0;
    while (pos < raw.size()) {
        const size_t chunk = std::min<size_t>(65535u, raw.size() - pos);
        const bool last = (pos + chunk == raw.size());
        zbuf.push_back(last ? 0x01u : 0x00u);
        const uint16_t len16 = static_cast<uint16_t>(chunk);
        const uint16_t nlen16 = static_cast<uint16_t>(~len16);
        push_le16(zbuf, len16);
        push_le16(zbuf, nlen16);
        zbuf.insert(zbuf.end(), raw.data() + pos, raw.data() + pos + chunk);
        for (size_t i = 0; i < chunk; ++i) {
            s1 = (s1 + raw[pos + i]) % 65521u;
            s2 = (s2 + s1) % 65521u;
        }
        pos += chunk;
    }
    push_be32(zbuf, (s2 << 16) | s1);
#endif

    static constexpr uint8_t kPngSig[8] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    out.reserve(8 + 25 + 12 + zbuf.size() + 12);
    out.insert(out.end(), kPngSig, kPngSig + 8);

    std::vector<uint8_t> ihdr;
    ihdr.reserve(13);
    push_be32(ihdr, img.width);
    push_be32(ihdr, img.height);
    ihdr.push_back(8u);          // bit depth
    ihdr.push_back(color_type);  // color type
    ihdr.push_back(0u);          // compression
    ihdr.push_back(0u);          // filter
    ihdr.push_back(0u);          // interlace
    append_png_chunk(out, "IHDR", ihdr.data(), ihdr.size());
    append_png_chunk(out, "IDAT", zbuf.data(), zbuf.size());
    append_png_chunk(out, "IEND", nullptr, 0);
    return true;
}

bool encode_bmp_to_memory(const ktui::ImageBuffer& img, std::vector<uint8_t>& out) {
    out.clear();
    const uint8_t* src = active_pixels_of(img);
    if (!src || img.width == 0 || img.height == 0) return false;
    const uint64_t pixel_count = static_cast<uint64_t>(img.width) * static_cast<uint64_t>(img.height);
    if (pixel_count == 0 || pixel_count * 4ULL > active_pixel_bytes_of(img)) return false;

    const uint64_t pixel_bytes = pixel_count * 4ULL;
    const uint64_t total_size = 14ULL + 40ULL + pixel_bytes;
    if (total_size > 0xFFFFFFFFULL) return false;

    out.reserve(static_cast<size_t>(total_size));
    // BITMAPFILEHEADER (14 bytes)
    out.push_back('B');
    out.push_back('M');
    push_le32(out, static_cast<uint32_t>(total_size));
    push_le16(out, 0u);
    push_le16(out, 0u);
    push_le32(out, 54u); // pixel data offset

    // BITMAPINFOHEADER (40 bytes) - standard bottom-up 32-bit BGRA
    push_le32(out, 40u);
    push_le32(out, img.width);
    push_le32(out, img.height);
    push_le16(out, 1u);  // planes
    push_le16(out, 32u); // bpp
    push_le32(out, 0u);  // BI_RGB
    push_le32(out, static_cast<uint32_t>(pixel_bytes));
    push_le32(out, 2835u); // 72 DPI
    push_le32(out, 2835u);
    push_le32(out, 0u);
    push_le32(out, 0u);

    const size_t base = out.size();
    out.resize(base + static_cast<size_t>(pixel_bytes));
    uint8_t* dst = out.data() + base;
    for (uint32_t y = 0; y < img.height; ++y) {
        const uint8_t* srow = src + static_cast<size_t>(img.height - 1u - y) * static_cast<size_t>(img.width) * 4u;
        uint8_t* drow = dst + static_cast<size_t>(y) * static_cast<size_t>(img.width) * 4u;
        for (uint32_t x = 0; x < img.width; ++x) {
            drow[x * 4 + 0] = srow[x * 4 + 2]; // B
            drow[x * 4 + 1] = srow[x * 4 + 1]; // G
            drow[x * 4 + 2] = srow[x * 4 + 0]; // R
            drow[x * 4 + 3] = srow[x * 4 + 3]; // A
        }
    }
    return true;
}

bool encode_jpeg_to_memory(const ktui::ImageBuffer& img, int quality, std::vector<uint8_t>& out) {
    out.clear();
#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
    const uint8_t* src = active_pixels_of(img);
    if (!src || img.width == 0 || img.height == 0) return false;
    const uint64_t pixel_count = static_cast<uint64_t>(img.width) * static_cast<uint64_t>(img.height);
    if (pixel_count == 0 || pixel_count * 4ULL > active_pixel_bytes_of(img)) return false;

    struct JpegEncErr {
        jpeg_error_mgr pub;
        std::jmp_buf jb;
    };
    JpegEncErr jerr{};
    jpeg_compress_struct cinfo{};
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = [](j_common_ptr c) {
        auto* e = reinterpret_cast<JpegEncErr*>(c->err);
        std::longjmp(e->jb, 1);
    };

    unsigned char* mem_buf = nullptr;
    unsigned long mem_size = 0;
    if (setjmp(jerr.jb)) {
        jpeg_destroy_compress(&cinfo);
        if (mem_buf) std::free(mem_buf);
        return false;
    }

    jpeg_create_compress(&cinfo);
    jpeg_mem_dest(&cinfo, &mem_buf, &mem_size);
    cinfo.image_width = img.width;
    cinfo.image_height = img.height;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, std::clamp(quality, 1, 100), TRUE);
    jpeg_start_compress(&cinfo, TRUE);

    std::vector<uint8_t> rgb_row(static_cast<size_t>(img.width) * 3u);
    while (cinfo.next_scanline < cinfo.image_height) {
        const uint8_t* srow = src + static_cast<size_t>(cinfo.next_scanline) * static_cast<size_t>(img.width) * 4u;
        for (uint32_t x = 0; x < img.width; ++x) {
            const uint8_t a = srow[x * 4u + 3u];
            if (a == 255u) {
                rgb_row[x * 3u + 0u] = srow[x * 4u + 0u];
                rgb_row[x * 3u + 1u] = srow[x * 4u + 1u];
                rgb_row[x * 3u + 2u] = srow[x * 4u + 2u];
            } else {
                // Blend transparent pixels onto white background for JPEG
                const uint32_t inv = 255u - a;
                rgb_row[x * 3u + 0u] = static_cast<uint8_t>((srow[x * 4u + 0u] * a + 255u * inv) / 255u);
                rgb_row[x * 3u + 1u] = static_cast<uint8_t>((srow[x * 4u + 1u] * a + 255u * inv) / 255u);
                rgb_row[x * 3u + 2u] = static_cast<uint8_t>((srow[x * 4u + 2u] * a + 255u * inv) / 255u);
            }
        }
        JSAMPROW rp = rgb_row.data();
        jpeg_write_scanlines(&cinfo, &rp, 1);
    }

    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);

    if (mem_buf && mem_size > 0) {
        out.assign(mem_buf, mem_buf + mem_size);
        std::free(mem_buf);
        return true;
    }
    if (mem_buf) std::free(mem_buf);
    return false;
#else
    (void)img;
    (void)quality;
    return false;
#endif
}

bool save_image_to_file(const ktui::ImageBuffer& img,
                        const std::string& utf8_path,
                        std::string* error_out) {
    if (utf8_path.empty()) {
        if (error_out) *error_out = "目标路径为空";
        return false;
    }

    std::string ext;
    const size_t dot = utf8_path.find_last_of('.');
    const size_t sep = utf8_path.find_last_of("\\/");
    if (dot != std::string::npos && (sep == std::string::npos || dot > sep)) {
        for (size_t i = dot + 1; i < utf8_path.size(); ++i) {
            char c = utf8_path[i];
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            ext.push_back(c);
        }
    }

    std::vector<uint8_t> encoded;
    bool ok = false;
    if (ext == "bmp") {
        ok = encode_bmp_to_memory(img, encoded);
    } else if (ext == "jpg" || ext == "jpeg") {
        ok = encode_jpeg_to_memory(img, 92, encoded);
    } else {
        ok = encode_png_to_memory(img, encoded);
    }
    if (!ok) {
        if (error_out) *error_out = "图像编码失败";
        return false;
    }
    if (!write_all_bytes(utf8_path, encoded.data(), encoded.size())) {
        if (error_out) *error_out = "无法写入目标文件";
        return false;
    }
    return true;
}

} // namespace kphoto
