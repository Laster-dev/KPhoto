#include "classic_codecs.hpp"
#include "icc_profile.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace kphoto {

namespace {

uint16_t rd16le(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

uint16_t rd16be(const uint8_t* p) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t rd32be(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

constexpr uint64_t kMaxPixels = 64ULL * 1024ULL * 1024ULL;

// ==================== 1. TGA Codec (Uncompressed & RLE, 8/16/24/32-bit) ====================
void decode_tga_pixel(const uint8_t* p, uint8_t bpp, bool grayscale, uint8_t out[4]) noexcept {
    if (grayscale) {
        out[0] = out[1] = out[2] = p[0];
        out[3] = (bpp == 16) ? p[1] : 255u;
    } else if (bpp == 32) {
        out[0] = p[2];
        out[1] = p[1];
        out[2] = p[0];
        out[3] = p[3];
    } else if (bpp == 24) {
        out[0] = p[2];
        out[1] = p[1];
        out[2] = p[0];
        out[3] = 255u;
    } else if (bpp == 16 || bpp == 15) {
        const uint16_t v = rd16le(p);
        out[0] = static_cast<uint8_t>(((v >> 10) & 0x1Fu) * 255u / 31u);
        out[1] = static_cast<uint8_t>(((v >> 5) & 0x1Fu) * 255u / 31u);
        out[2] = static_cast<uint8_t>((v & 0x1Fu) * 255u / 31u);
        out[3] = (bpp == 16 && (v & 0x8000u) == 0) ? 255u : 255u;
    } else {
        out[0] = out[1] = out[2] = p[0];
        out[3] = 255u;
    }
}

class TgaCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-TGA"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Tga;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions&, DecodedImage& out) const override {
        if (bytes.size() < 18) {
            out.error_message = "TGA 文件过短";
            return false;
        }
        const uint8_t id_len = bytes[0];
        const uint8_t cmap_type = bytes[1];
        const uint8_t img_type = bytes[2];
        const uint16_t cmap_len = rd16le(bytes.data() + 5);
        const uint8_t cmap_bpp = bytes[7];
        const uint16_t w = rd16le(bytes.data() + 12);
        const uint16_t h = rd16le(bytes.data() + 14);
        const uint8_t bpp = bytes[16];
        const uint8_t desc = bytes[17];

        const bool is_rle = (img_type == 9 || img_type == 10 || img_type == 11);
        const bool is_cmap = (img_type == 1 || img_type == 9);
        const bool is_rgb = (img_type == 2 || img_type == 10);
        const bool is_gray = (img_type == 3 || img_type == 11);
        if ((!is_cmap && !is_rgb && !is_gray) || w == 0 || h == 0 ||
            static_cast<uint64_t>(w) * h > kMaxPixels) {
            out.error_message = "不支持的 TGA 类型或尺寸无效";
            return false;
        }

        const uint8_t bytes_pp = static_cast<uint8_t>((bpp + 7u) / 8u);
        if (bytes_pp == 0 || bytes_pp > 4) {
            out.error_message = "TGA 位深无效";
            return false;
        }

        size_t pos = 18u + id_len;
        const uint8_t cmap_bytes_pp = static_cast<uint8_t>((cmap_bpp + 7u) / 8u);
        const size_t cmap_size = (cmap_type == 1) ? static_cast<size_t>(cmap_len) * cmap_bytes_pp : 0u;
        if (pos + cmap_size > bytes.size()) {
            out.error_message = "TGA 调色板数据截断";
            return false;
        }
        const uint8_t* cmap_ptr = bytes.data() + pos;
        pos += cmap_size;

        const size_t total = static_cast<size_t>(w) * h;
        std::vector<uint8_t> raw_rgba(total * 4u);

        auto read_one = [&](uint8_t px[4]) -> bool {
            if (pos + bytes_pp > bytes.size()) return false;
            if (is_cmap) {
                const uint32_t idx = (bytes_pp == 1) ? bytes[pos] : rd16le(bytes.data() + pos);
                pos += bytes_pp;
                if (idx >= cmap_len || cmap_bytes_pp == 0) {
                    px[0] = px[1] = px[2] = 0;
                    px[3] = 255;
                } else {
                    decode_tga_pixel(cmap_ptr + static_cast<size_t>(idx) * cmap_bytes_pp, cmap_bpp, false, px);
                }
            } else {
                decode_tga_pixel(bytes.data() + pos, bpp, is_gray, px);
                pos += bytes_pp;
            }
            return true;
        };

        if (!is_rle) {
            for (size_t i = 0; i < total; ++i) {
                if (!read_one(raw_rgba.data() + i * 4u)) {
                    out.error_message = "TGA 像素数据截断";
                    return false;
                }
            }
        } else {
            size_t i = 0;
            while (i < total) {
                if (pos >= bytes.size()) {
                    out.error_message = "TGA RLE 数据截断";
                    return false;
                }
                const uint8_t hdr = bytes[pos++];
                const size_t count = static_cast<size_t>((hdr & 0x7Fu) + 1u);
                if (hdr & 0x80u) {
                    uint8_t px[4];
                    if (!read_one(px)) {
                        out.error_message = "TGA RLE 像素截断";
                        return false;
                    }
                    for (size_t k = 0; k < count && i < total; ++k, ++i) {
                        std::memcpy(raw_rgba.data() + i * 4u, px, 4);
                    }
                } else {
                    for (size_t k = 0; k < count && i < total; ++k, ++i) {
                        if (!read_one(raw_rgba.data() + i * 4u)) {
                            out.error_message = "TGA RLE 原始段截断";
                            return false;
                        }
                    }
                }
            }
        }

        const bool top_down = (desc & 0x20u) != 0;
        const bool right_to_left = (desc & 0x10u) != 0;
        std::vector<uint8_t> final_rgba(total * 4u);
        for (uint32_t y = 0; y < h; ++y) {
            const uint32_t sy = top_down ? y : (h - 1u - y);
            for (uint32_t x = 0; x < w; ++x) {
                const uint32_t sx = right_to_left ? (w - 1u - x) : x;
                const size_t si = (static_cast<size_t>(sy) * w + sx) * 4u;
                const size_t di = (static_cast<size_t>(y) * w + x) * 4u;
                std::memcpy(final_rgba.data() + di, raw_rgba.data() + si, 4);
            }
        }

        out.original_width = w;
        out.original_height = h;
        out.buffer = ktui::ImageBuffer::from_rgba8(w, h, std::move(final_rgba));
        return out.buffer && out.buffer->valid();
    }
};

// ==================== 2. PNM / PAM Codec (P1-P7 ASCII & Binary) ====================
bool pnm_next_token(std::span<const uint8_t> bytes, size_t& pos, std::string& tok) {
    tok.clear();
    while (pos < bytes.size()) {
        const uint8_t c = bytes[pos];
        if (c == '#') {
            while (pos < bytes.size() && bytes[pos] != '\n') ++pos;
        } else if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++pos;
        } else {
            break;
        }
    }
    if (pos >= bytes.size()) return false;
    while (pos < bytes.size()) {
        const uint8_t c = bytes[pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '#') break;
        tok.push_back(static_cast<char>(c));
        ++pos;
    }
    return !tok.empty();
}

bool pnm_parse_uint(const std::string& s, uint32_t& out) noexcept {
    if (s.empty()) return false;
    uint64_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10u + static_cast<uint64_t>(c - '0');
        if (v > 0xFFFFFFFFu) return false;
    }
    out = static_cast<uint32_t>(v);
    return true;
}

class PnmCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-PNM"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Pnm;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions&, DecodedImage& out) const override {
        if (bytes.size() < 4 || bytes[0] != 'P' || bytes[1] < '1' || bytes[1] > '7') {
            out.error_message = "无效的 PNM/PAM 文件头";
            return false;
        }
        const int magic = bytes[1] - '0';
        size_t pos = 2;
        uint32_t w = 0, h = 0, maxval = 1, depth = 1;

        if (magic == 7) {
            // PAM header (key-value lines until ENDHDR)
            std::string line;
            while (pos < bytes.size()) {
                line.clear();
                while (pos < bytes.size() && bytes[pos] != '\n') {
                    if (bytes[pos] != '\r') line.push_back(static_cast<char>(bytes[pos]));
                    ++pos;
                }
                if (pos < bytes.size() && bytes[pos] == '\n') ++pos;
                if (line.empty() || line[0] == '#') continue;
                if (line == "ENDHDR") break;
                uint32_t val = 0;
                if (std::sscanf(line.c_str(), "WIDTH %u", &val) == 1) w = val;
                else if (std::sscanf(line.c_str(), "HEIGHT %u", &val) == 1) h = val;
                else if (std::sscanf(line.c_str(), "DEPTH %u", &val) == 1) depth = val;
                else if (std::sscanf(line.c_str(), "MAXVAL %u", &val) == 1) maxval = val;
            }
        } else {
            std::string tok;
            if (!pnm_next_token(bytes, pos, tok) || !pnm_parse_uint(tok, w) ||
                !pnm_next_token(bytes, pos, tok) || !pnm_parse_uint(tok, h)) {
                out.error_message = "PNM 尺寸解析失败";
                return false;
            }
            if (magic != 1 && magic != 4) {
                if (!pnm_next_token(bytes, pos, tok) || !pnm_parse_uint(tok, maxval)) {
                    out.error_message = "PNM maxval 解析失败";
                    return false;
                }
            }
            if (magic == 4 || magic == 5 || magic == 6) {
                // Exactly one whitespace byte separates header from binary data
                if (pos < bytes.size()) ++pos;
            }
            depth = (magic == 3 || magic == 6) ? 3u : 1u;
        }

        if (w == 0 || h == 0 || maxval == 0 || maxval > 65535u || depth == 0 || depth > 4 ||
            static_cast<uint64_t>(w) * h > kMaxPixels) {
            out.error_message = "PNM/PAM 参数无效";
            return false;
        }

        const size_t total = static_cast<size_t>(w) * h;
        std::vector<uint8_t> rgba(total * 4u, 255u);
        auto scale_val = [maxval](uint32_t v) -> uint8_t {
            if (maxval == 255u) return static_cast<uint8_t>(std::min(v, 255u));
            return static_cast<uint8_t>(std::min<uint32_t>(255u, (v * 255u + maxval / 2u) / maxval));
        };

        if (magic == 1) {
            // ASCII PBM (1 = black, 0 = white)
            size_t idx = 0;
            while (idx < total && pos < bytes.size()) {
                const uint8_t c = bytes[pos++];
                if (c == '#') { while (pos < bytes.size() && bytes[pos] != '\n') ++pos; continue; }
                if (c == '0' || c == '1') {
                    const uint8_t v = (c == '1') ? 0u : 255u;
                    rgba[idx * 4u + 0] = v;
                    rgba[idx * 4u + 1] = v;
                    rgba[idx * 4u + 2] = v;
                    ++idx;
                }
            }
        } else if (magic == 2 || magic == 3) {
            std::string tok;
            for (size_t i = 0; i < total; ++i) {
                if (magic == 2) {
                    uint32_t v = 0;
                    if (!pnm_next_token(bytes, pos, tok) || !pnm_parse_uint(tok, v)) break;
                    const uint8_t g = scale_val(v);
                    rgba[i * 4u + 0] = g;
                    rgba[i * 4u + 1] = g;
                    rgba[i * 4u + 2] = g;
                } else {
                    uint32_t r = 0, g = 0, b = 0;
                    if (!pnm_next_token(bytes, pos, tok) || !pnm_parse_uint(tok, r)) break;
                    if (!pnm_next_token(bytes, pos, tok) || !pnm_parse_uint(tok, g)) break;
                    if (!pnm_next_token(bytes, pos, tok) || !pnm_parse_uint(tok, b)) break;
                    rgba[i * 4u + 0] = scale_val(r);
                    rgba[i * 4u + 1] = scale_val(g);
                    rgba[i * 4u + 2] = scale_val(b);
                }
            }
        } else if (magic == 4) {
            // Binary PBM (row-padded MSB-first)
            const size_t row_bytes = (w + 7u) / 8u;
            if (pos + row_bytes * h > bytes.size()) {
                out.error_message = "PBM 像素数据截断";
                return false;
            }
            for (uint32_t y = 0; y < h; ++y) {
                const uint8_t* srow = bytes.data() + pos + static_cast<size_t>(y) * row_bytes;
                for (uint32_t x = 0; x < w; ++x) {
                    const uint8_t bit = (srow[x / 8u] >> (7u - (x & 7u))) & 1u;
                    const uint8_t v = bit ? 0u : 255u;
                    const size_t di = (static_cast<size_t>(y) * w + x) * 4u;
                    rgba[di + 0] = v;
                    rgba[di + 1] = v;
                    rgba[di + 2] = v;
                }
            }
        } else {
            // Binary P5, P6, P7
            const size_t bpc = (maxval > 255u) ? 2u : 1u;
            const size_t need = total * depth * bpc;
            if (pos + need > bytes.size()) {
                out.error_message = "PNM/PAM 二进制像素数据截断";
                return false;
            }
            auto rd_sample = [&](size_t& p) -> uint8_t {
                uint32_t v = (bpc == 2u) ? rd16be(bytes.data() + p) : bytes[p];
                p += bpc;
                return scale_val(v);
            };
            for (size_t i = 0; i < total; ++i) {
                if (depth == 1) {
                    const uint8_t g = rd_sample(pos);
                    rgba[i * 4u + 0] = g;
                    rgba[i * 4u + 1] = g;
                    rgba[i * 4u + 2] = g;
                } else if (depth == 2) {
                    const uint8_t g = rd_sample(pos);
                    const uint8_t a = rd_sample(pos);
                    rgba[i * 4u + 0] = g;
                    rgba[i * 4u + 1] = g;
                    rgba[i * 4u + 2] = g;
                    rgba[i * 4u + 3] = a;
                } else if (depth == 3) {
                    rgba[i * 4u + 0] = rd_sample(pos);
                    rgba[i * 4u + 1] = rd_sample(pos);
                    rgba[i * 4u + 2] = rd_sample(pos);
                } else {
                    rgba[i * 4u + 0] = rd_sample(pos);
                    rgba[i * 4u + 1] = rd_sample(pos);
                    rgba[i * 4u + 2] = rd_sample(pos);
                    rgba[i * 4u + 3] = rd_sample(pos);
                }
            }
        }

        out.original_width = w;
        out.original_height = h;
        out.buffer = ktui::ImageBuffer::from_rgba8(w, h, std::move(rgba));
        return out.buffer && out.buffer->valid();
    }
};

// ==================== 3. HDR / Radiance RGBE Codec (ACES Filmic Tone Mapping) ====================
uint8_t linear_hdr_to_srgb8(float x) noexcept {
    if (!(x > 0.0f)) return 0u;
    // ACES Filmic approximation (Narkowicz 2015)
    const float a = 2.51f, b = 0.03f, c = 2.43f, d = 0.59f, e = 0.14f;
    float mapped = std::clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
    // Linear -> sRGB OETF
    float srgb = (mapped <= 0.0031308f)
        ? (mapped * 12.92f)
        : (1.055f * std::pow(mapped, 1.0f / 2.4f) - 0.055f);
    return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(srgb * 255.0f)), 0, 255));
}

class HdrCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-HDR"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Hdr;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions&, DecodedImage& out) const override {
        size_t pos = 0;
        auto read_line = [&]() -> std::string {
            std::string line;
            while (pos < bytes.size() && bytes[pos] != '\n') {
                if (bytes[pos] != '\r') line.push_back(static_cast<char>(bytes[pos]));
                ++pos;
            }
            if (pos < bytes.size() && bytes[pos] == '\n') ++pos;
            return line;
        };

        std::string first = read_line();
        if (first.rfind("#?RADIANCE", 0) != 0 && first.rfind("#?RGBE", 0) != 0) {
            out.error_message = "无效的 Radiance HDR 文件头";
            return false;
        }
        // Skip header lines until empty line
        while (pos < bytes.size()) {
            std::string l = read_line();
            if (l.empty()) break;
        }
        // Resolution string (e.g. "-Y 512 +X 1024")
        std::string res = read_line();
        char c1 = 0, c2 = 0, a1 = 0, a2 = 0;
        unsigned int d1 = 0, d2 = 0;
        if (std::sscanf(res.c_str(), "%c%c %u %c%c %u", &c1, &a1, &d1, &c2, &a2, &d2) != 6 ||
            d1 == 0 || d2 == 0 || static_cast<uint64_t>(d1) * d2 > kMaxPixels) {
            out.error_message = "HDR 分辨率头无效";
            return false;
        }
        const uint32_t h = d1;
        const uint32_t w = d2;
        const bool flip_y = (c1 == '+');

        std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u);
        std::vector<uint8_t> scanline(static_cast<size_t>(w) * 4u);

        for (uint32_t y = 0; y < h; ++y) {
            if (pos + 4 > bytes.size()) {
                out.error_message = "HDR 扫描行数据截断";
                return false;
            }
            const bool new_rle = (w >= 8 && w <= 0x7FFF &&
                                  bytes[pos] == 2 && bytes[pos + 1] == 2 &&
                                  (bytes[pos + 2] & 0x80u) == 0 &&
                                  static_cast<uint32_t>((bytes[pos + 2] << 8) | bytes[pos + 3]) == w);
            if (new_rle) {
                pos += 4;
                for (int ch = 0; ch < 4; ++ch) {
                    uint32_t x = 0;
                    while (x < w) {
                        if (pos >= bytes.size()) {
                            out.error_message = "HDR RLE 数据截断";
                            return false;
                        }
                        const uint8_t code = bytes[pos++];
                        if (code > 128) {
                            const uint32_t run = code - 128u;
                            if (pos >= bytes.size() || x + run > w) {
                                out.error_message = "HDR RLE 行程越界";
                                return false;
                            }
                            const uint8_t val = bytes[pos++];
                            for (uint32_t k = 0; k < run; ++k) {
                                scanline[static_cast<size_t>(x++) * 4u + ch] = val;
                            }
                        } else {
                            const uint32_t run = code;
                            if (run == 0 || pos + run > bytes.size() || x + run > w) {
                                out.error_message = "HDR RLE 原始段越界";
                                return false;
                            }
                            for (uint32_t k = 0; k < run; ++k) {
                                scanline[static_cast<size_t>(x++) * 4u + ch] = bytes[pos++];
                            }
                        }
                    }
                }
            } else {
                const size_t need = static_cast<size_t>(w) * 4u;
                if (pos + need > bytes.size()) {
                    out.error_message = "HDR 非压缩扫描行截断";
                    return false;
                }
                std::memcpy(scanline.data(), bytes.data() + pos, need);
                pos += need;
            }

            const uint32_t dy = flip_y ? (h - 1u - y) : y;
            uint8_t* dst = rgba.data() + static_cast<size_t>(dy) * w * 4u;
            for (uint32_t x = 0; x < w; ++x) {
                const uint8_t r = scanline[x * 4u + 0];
                const uint8_t g = scanline[x * 4u + 1];
                const uint8_t b = scanline[x * 4u + 2];
                const uint8_t e = scanline[x * 4u + 3];
                if (e == 0) {
                    dst[x * 4u + 0] = dst[x * 4u + 1] = dst[x * 4u + 2] = 0;
                    dst[x * 4u + 3] = 255;
                } else {
                    const float f = std::ldexp(1.0f, static_cast<int>(e) - (128 + 8));
                    dst[x * 4u + 0] = linear_hdr_to_srgb8((r + 0.5f) * f);
                    dst[x * 4u + 1] = linear_hdr_to_srgb8((g + 0.5f) * f);
                    dst[x * 4u + 2] = linear_hdr_to_srgb8((b + 0.5f) * f);
                    dst[x * 4u + 3] = 255;
                }
            }
        }

        out.original_width = w;
        out.original_height = h;
        out.buffer = ktui::ImageBuffer::from_rgba8(w, h, std::move(rgba));
        return out.buffer && out.buffer->valid();
    }
};

// ==================== 4. PSD Codec (Merged Composite Image, Raw & PackBits RLE + ICC) ====================
bool decode_packbits_row(const uint8_t* src, size_t src_len, uint8_t* dst, size_t dst_len) noexcept {
    size_t sp = 0, dp = 0;
    while (sp < src_len && dp < dst_len) {
        const int8_t n = static_cast<int8_t>(src[sp++]);
        if (n >= 0) {
            const size_t cnt = static_cast<size_t>(n) + 1u;
            if (sp + cnt > src_len || dp + cnt > dst_len) return false;
            std::memcpy(dst + dp, src + sp, cnt);
            sp += cnt;
            dp += cnt;
        } else if (n != -128) {
            const size_t cnt = static_cast<size_t>(1 - static_cast<int>(n));
            if (sp >= src_len || dp + cnt > dst_len) return false;
            std::memset(dst + dp, src[sp++], cnt);
            dp += cnt;
        }
    }
    return dp == dst_len;
}

class PsdCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-PSD"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Psd;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions& opt, DecodedImage& out) const override {
        if (bytes.size() < 26 || std::memcmp(bytes.data(), "8BPS", 4) != 0) {
            out.error_message = "无效的 PSD 文件头";
            return false;
        }
        const uint16_t version = rd16be(bytes.data() + 4);
        if (version != 1) {
            out.error_message = "暂不支持 PSB 大文档格式";
            return false;
        }
        const uint16_t channels = rd16be(bytes.data() + 12);
        const uint32_t h = rd32be(bytes.data() + 14);
        const uint32_t w = rd32be(bytes.data() + 18);
        const uint16_t depth = rd16be(bytes.data() + 22);
        const uint16_t color_mode = rd16be(bytes.data() + 24); // 1=Gray, 3=RGB, 4=CMYK

        if (w == 0 || h == 0 || channels == 0 || channels > 56 ||
            (depth != 8 && depth != 16) ||
            (color_mode != 1 && color_mode != 3 && color_mode != 4) ||
            static_cast<uint64_t>(w) * h > kMaxPixels) {
            out.error_message = "不支持的 PSD 位深或色彩模式";
            return false;
        }

        size_t pos = 26;
        // 1. Color Mode Data Section
        if (pos + 4 > bytes.size()) return false;
        const uint32_t cm_len = rd32be(bytes.data() + pos);
        pos += 4 + cm_len;
        if (pos + 4 > bytes.size()) return false;

        // 2. Image Resources Section (extract embedded ICC from resource 0x040F)
        const uint32_t res_len = rd32be(bytes.data() + pos);
        pos += 4;
        if (pos + res_len > bytes.size()) return false;
        std::span<const uint8_t> icc_span;
        {
            size_t rp = pos;
            const size_t rend = pos + res_len;
            while (rp + 12 <= rend && std::memcmp(bytes.data() + rp, "8BIM", 4) == 0) {
                const uint16_t res_id = rd16be(bytes.data() + rp + 4);
                rp += 6;
                const uint8_t name_len = bytes[rp++];
                rp += name_len;
                if (((name_len + 1u) & 1u) != 0) ++rp; // pad Pascal string to even length
                if (rp + 4 > rend) break;
                const uint32_t data_sz = rd32be(bytes.data() + rp);
                rp += 4;
                if (rp + data_sz > rend) break;
                if (res_id == 0x040F && data_sz > 0) {
                    icc_span = bytes.subspan(rp, data_sz);
                }
                rp += data_sz + (data_sz & 1u);
            }
        }
        pos += res_len;

        // 3. Layer and Mask Information Section
        if (pos + 4 > bytes.size()) return false;
        const uint32_t lm_len = rd32be(bytes.data() + pos);
        pos += 4 + lm_len;

        // 4. Merged Image Data Section
        if (pos + 2 > bytes.size()) {
            out.error_message = "PSD 缺少合成图像预览数据";
            return false;
        }
        const uint16_t compression = rd16be(bytes.data() + pos);
        pos += 2;
        if (compression != 0 && compression != 1) {
            out.error_message = "不支持的 PSD 图像压缩方式";
            return false;
        }

        const uint16_t need_ch = (color_mode == 1)
            ? std::min<uint16_t>(channels, 2)
            : (color_mode == 3 ? std::min<uint16_t>(channels, 4) : std::min<uint16_t>(channels, 4));
        const size_t bpc = depth / 8u;
        const size_t row_bytes = static_cast<size_t>(w) * bpc;
        const size_t plane_bytes = row_bytes * h;

        std::vector<std::vector<uint8_t>> planes(need_ch);
        if (compression == 0) {
            if (pos + plane_bytes * need_ch > bytes.size()) {
                out.error_message = "PSD 原始像素数据截断";
                return false;
            }
            for (uint16_t c = 0; c < need_ch; ++c) {
                planes[c].assign(bytes.data() + pos, bytes.data() + pos + plane_bytes);
                pos += plane_bytes;
            }
        } else {
            // PackBits RLE: 2-byte row byte-count table for all channels * height
            const size_t total_rows = static_cast<size_t>(channels) * h;
            if (pos + total_rows * 2u > bytes.size()) {
                out.error_message = "PSD RLE 行表截断";
                return false;
            }
            const size_t rle_table_off = pos;
            pos += total_rows * 2u;
            for (uint16_t c = 0; c < channels; ++c) {
                if (c < need_ch) planes[c].resize(plane_bytes);
                for (uint32_t y = 0; y < h; ++y) {
                    const uint16_t rlen = rd16be(bytes.data() + rle_table_off + (static_cast<size_t>(c) * h + y) * 2u);
                    if (pos + rlen > bytes.size()) {
                        out.error_message = "PSD RLE 数据截断";
                        return false;
                    }
                    if (c < need_ch) {
                        if (!decode_packbits_row(bytes.data() + pos, rlen,
                                                 planes[c].data() + static_cast<size_t>(y) * row_bytes, row_bytes)) {
                            out.error_message = "PSD PackBits 解压失败";
                            return false;
                        }
                    }
                    pos += rlen;
                }
            }
        }

        const size_t total_px = static_cast<size_t>(w) * h;
        std::vector<uint8_t> rgba(total_px * 4u, 255u);
        auto sample8 = [&](uint16_t ch, size_t i) -> uint8_t {
            return (bpc == 2u) ? planes[ch][i * 2u] : planes[ch][i]; // big-endian 16-bit -> MSB
        };

        if (color_mode == 1) { // Grayscale
            for (size_t i = 0; i < total_px; ++i) {
                const uint8_t g = sample8(0, i);
                rgba[i * 4u + 0] = g;
                rgba[i * 4u + 1] = g;
                rgba[i * 4u + 2] = g;
                rgba[i * 4u + 3] = (need_ch >= 2) ? sample8(1, i) : 255u;
            }
        } else if (color_mode == 3) { // RGB
            for (size_t i = 0; i < total_px; ++i) {
                rgba[i * 4u + 0] = sample8(0, i);
                rgba[i * 4u + 1] = sample8(1, i);
                rgba[i * 4u + 2] = sample8(2, i);
                rgba[i * 4u + 3] = (need_ch >= 4) ? sample8(3, i) : 255u;
            }
        } else { // CMYK (Photoshop stores inverted 0=100% ink, 255=0% ink)
            for (size_t i = 0; i < total_px; ++i) {
                const uint32_t c = sample8(0, i);
                const uint32_t m = sample8(1, i);
                const uint32_t yv = sample8(2, i);
                const uint32_t k = sample8(3, i);
                rgba[i * 4u + 0] = static_cast<uint8_t>((c * k + 127u) / 255u);
                rgba[i * 4u + 1] = static_cast<uint8_t>((m * k + 127u) / 255u);
                rgba[i * 4u + 2] = static_cast<uint8_t>((yv * k + 127u) / 255u);
                rgba[i * 4u + 3] = 255u;
            }
        }

        out.original_width = w;
        out.original_height = h;
        out.buffer = ktui::ImageBuffer::from_rgba8(w, h, std::move(rgba));
        if (!out.buffer || !out.buffer->valid()) return false;

        if (opt.apply_icc_profile && !icc_span.empty()) {
            out.icc_applied = apply_icc_profile_to_buffer(*out.buffer, icc_span, {}, out.icc_profile_name);
        }
        return true;
    }
};

// ==================== 5. PCX Codec (1/4/8/24/32-bit RLE & Uncompressed) ====================
class PcxCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-PCX"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Pcx;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions&, DecodedImage& out) const override {
        if (bytes.size() < 128 || bytes[0] != 0x0Au) {
            out.error_message = "无效的 PCX 文件头";
            return false;
        }
        const uint8_t encoding = bytes[2];
        const uint8_t bpp = bytes[3];
        const uint16_t xmin = rd16le(bytes.data() + 4);
        const uint16_t ymin = rd16le(bytes.data() + 6);
        const uint16_t xmax = rd16le(bytes.data() + 8);
        const uint16_t ymax = rd16le(bytes.data() + 10);
        const uint8_t num_planes = bytes[65];
        const uint16_t bytes_per_line = rd16le(bytes.data() + 66);

        if (xmax < xmin || ymax < ymin || bytes_per_line == 0 ||
            (encoding != 0 && encoding != 1) ||
            (bpp != 1 && bpp != 2 && bpp != 4 && bpp != 8) ||
            (num_planes != 1 && num_planes != 3 && num_planes != 4)) {
            out.error_message = "不支持的 PCX 格式参数";
            return false;
        }

        const uint32_t w = static_cast<uint32_t>(xmax - xmin) + 1u;
        const uint32_t h = static_cast<uint32_t>(ymax - ymin) + 1u;
        if (w == 0 || h == 0 || static_cast<uint64_t>(w) * h > kMaxPixels) {
            out.error_message = "PCX 尺寸无效";
            return false;
        }

        // 256-color VGA palette at EOF (769 bytes starting with 0x0C) when bpp==8 && num_planes==1
        const uint8_t* vga_pal = nullptr;
        size_t data_end = bytes.size();
        if (bpp == 8 && num_planes == 1 && bytes.size() >= 128u + 769u &&
            bytes[bytes.size() - 769u] == 0x0Cu) {
            vga_pal = bytes.data() + (bytes.size() - 768u);
            data_end = bytes.size() - 769u;
        }
        const uint8_t* ega_pal = bytes.data() + 16u;

        const size_t scanline_bytes = static_cast<size_t>(bytes_per_line) * num_planes;
        std::vector<uint8_t> scanline(scanline_bytes);
        std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u, 255u);

        size_t pos = 128u;
        for (uint32_t y = 0; y < h; ++y) {
            size_t out_i = 0;
            if (encoding == 0) {
                const size_t avail = (pos < data_end) ? std::min(scanline_bytes, data_end - pos) : 0u;
                if (avail > 0) std::memcpy(scanline.data(), bytes.data() + pos, avail);
                if (avail < scanline_bytes) std::memset(scanline.data() + avail, 0, scanline_bytes - avail);
                pos += avail;
            } else {
                while (out_i < scanline_bytes && pos < data_end) {
                    const uint8_t v = bytes[pos++];
                    if ((v & 0xC0u) == 0xC0u) {
                        const uint8_t count = v & 0x3Fu;
                        if (pos >= data_end) break;
                        const uint8_t val = bytes[pos++];
                        const size_t n = std::min<size_t>(count, scanline_bytes - out_i);
                        std::memset(scanline.data() + out_i, val, n);
                        out_i += n;
                    } else {
                        scanline[out_i++] = v;
                    }
                }
                if (out_i < scanline_bytes) {
                    std::memset(scanline.data() + out_i, 0, scanline_bytes - out_i);
                }
            }

            uint8_t* dst = rgba.data() + static_cast<size_t>(y) * w * 4u;
            if (bpp == 8 && (num_planes == 3 || num_planes == 4)) {
                const uint8_t* pr = scanline.data();
                const uint8_t* pg = scanline.data() + bytes_per_line;
                const uint8_t* pb = scanline.data() + static_cast<size_t>(bytes_per_line) * 2u;
                const uint8_t* pa = (num_planes == 4) ? (scanline.data() + static_cast<size_t>(bytes_per_line) * 3u) : nullptr;
                for (uint32_t x = 0; x < w && x < bytes_per_line; ++x) {
                    dst[x * 4u + 0] = pr[x];
                    dst[x * 4u + 1] = pg[x];
                    dst[x * 4u + 2] = pb[x];
                    dst[x * 4u + 3] = pa ? pa[x] : 255u;
                }
            } else if (bpp == 8 && num_planes == 1) {
                for (uint32_t x = 0; x < w && x < bytes_per_line; ++x) {
                    const uint8_t idx = scanline[x];
                    if (vga_pal) {
                        dst[x * 4u + 0] = vga_pal[idx * 3u + 0];
                        dst[x * 4u + 1] = vga_pal[idx * 3u + 1];
                        dst[x * 4u + 2] = vga_pal[idx * 3u + 2];
                    } else {
                        dst[x * 4u + 0] = dst[x * 4u + 1] = dst[x * 4u + 2] = idx;
                    }
                    dst[x * 4u + 3] = 255u;
                }
            } else if (bpp == 1 && num_planes == 1) {
                for (uint32_t x = 0; x < w; ++x) {
                    const size_t bi = x >> 3u;
                    const uint8_t bit = (bi < bytes_per_line) ? ((scanline[bi] >> (7u - (x & 7u))) & 1u) : 0u;
                    const uint8_t v = bit ? 255u : 0u;
                    dst[x * 4u + 0] = dst[x * 4u + 1] = dst[x * 4u + 2] = v;
                    dst[x * 4u + 3] = 255u;
                }
            } else if (bpp == 1 && (num_planes == 3 || num_planes == 4)) {
                for (uint32_t x = 0; x < w; ++x) {
                    const size_t bi = x >> 3u;
                    const uint8_t shift = static_cast<uint8_t>(7u - (x & 7u));
                    uint8_t idx = 0;
                    for (uint8_t p = 0; p < num_planes; ++p) {
                        if (bi < bytes_per_line) {
                            idx |= static_cast<uint8_t>(((scanline[static_cast<size_t>(p) * bytes_per_line + bi] >> shift) & 1u) << p);
                        }
                    }
                    dst[x * 4u + 0] = ega_pal[(idx & 15u) * 3u + 0];
                    dst[x * 4u + 1] = ega_pal[(idx & 15u) * 3u + 1];
                    dst[x * 4u + 2] = ega_pal[(idx & 15u) * 3u + 2];
                    dst[x * 4u + 3] = 255u;
                }
            } else if (bpp == 4 && num_planes == 1) {
                for (uint32_t x = 0; x < w; ++x) {
                    const size_t bi = x >> 1u;
                    const uint8_t b = (bi < bytes_per_line) ? scanline[bi] : 0u;
                    const uint8_t idx = (x & 1u) ? (b & 0x0Fu) : ((b >> 4u) & 0x0Fu);
                    dst[x * 4u + 0] = ega_pal[idx * 3u + 0];
                    dst[x * 4u + 1] = ega_pal[idx * 3u + 1];
                    dst[x * 4u + 2] = ega_pal[idx * 3u + 2];
                    dst[x * 4u + 3] = 255u;
                }
            } else if (bpp == 2 && num_planes == 1) {
                for (uint32_t x = 0; x < w; ++x) {
                    const size_t bi = x >> 2u;
                    const uint8_t b = (bi < bytes_per_line) ? scanline[bi] : 0u;
                    const uint8_t idx = static_cast<uint8_t>((b >> (6u - (x & 3u) * 2u)) & 3u);
                    dst[x * 4u + 0] = ega_pal[idx * 3u + 0];
                    dst[x * 4u + 1] = ega_pal[idx * 3u + 1];
                    dst[x * 4u + 2] = ega_pal[idx * 3u + 2];
                    dst[x * 4u + 3] = 255u;
                }
            }
        }

        out.original_width = w;
        out.original_height = h;
        out.buffer = ktui::ImageBuffer::from_rgba8(w, h, std::move(rgba));
        return out.buffer && out.buffer->valid();
    }
};

// ==================== 6. WBMP Codec (WAP Type 0 Monochrome Bitmap) ====================
bool read_wbmp_uintvar(std::span<const uint8_t> bytes, size_t& pos, uint32_t& out) noexcept {
    uint64_t val = 0;
    for (int i = 0; i < 5; ++i) {
        if (pos >= bytes.size()) return false;
        const uint8_t b = bytes[pos++];
        val = (val << 7u) | (b & 0x7Fu);
        if (val > 0xFFFFFFFFULL) return false;
        if ((b & 0x80u) == 0) {
            out = static_cast<uint32_t>(val);
            return true;
        }
    }
    return false;
}

class WbmpCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-WBMP"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Wbmp;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions&, DecodedImage& out) const override {
        size_t pos = 0;
        uint32_t type_field = 0;
        if (!read_wbmp_uintvar(bytes, pos, type_field) || type_field != 0u || pos >= bytes.size()) {
            out.error_message = "不支持的 WBMP 类型";
            return false;
        }
        const uint8_t fix_hdr = bytes[pos++];
        if (fix_hdr & 0x80u) {
            // Skip optional extension header bytes
            while (pos < bytes.size()) {
                const uint8_t ext = bytes[pos++];
                if ((ext & 0x80u) == 0) break;
            }
        }
        uint32_t w = 0, h = 0;
        if (!read_wbmp_uintvar(bytes, pos, w) || !read_wbmp_uintvar(bytes, pos, h) ||
            w == 0 || h == 0 || static_cast<uint64_t>(w) * h > kMaxPixels) {
            out.error_message = "WBMP 尺寸无效";
            return false;
        }

        const size_t row_bytes = (static_cast<size_t>(w) + 7u) / 8u;
        if (pos + row_bytes * h > bytes.size()) {
            out.error_message = "WBMP 像素数据截断";
            return false;
        }

        std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u, 255u);
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t* srow = bytes.data() + pos + static_cast<size_t>(y) * row_bytes;
            uint8_t* drow = rgba.data() + static_cast<size_t>(y) * w * 4u;
            for (uint32_t x = 0; x < w; ++x) {
                const uint8_t bit = (srow[x >> 3u] >> (7u - (x & 7u))) & 1u;
                const uint8_t v = bit ? 255u : 0u; // WBMP: 1 = white, 0 = black
                drow[x * 4u + 0] = v;
                drow[x * 4u + 1] = v;
                drow[x * 4u + 2] = v;
                drow[x * 4u + 3] = 255u;
            }
        }

        out.original_width = w;
        out.original_height = h;
        out.has_alpha = false;
        out.buffer = ktui::ImageBuffer::from_rgba8(w, h, std::move(rgba));
        return out.buffer && out.buffer->valid();
    }
};

} // namespace

std::unique_ptr<IImageCodec> create_tga_codec() { return std::make_unique<TgaCodec>(); }
std::unique_ptr<IImageCodec> create_pnm_codec() { return std::make_unique<PnmCodec>(); }
std::unique_ptr<IImageCodec> create_hdr_codec() { return std::make_unique<HdrCodec>(); }
std::unique_ptr<IImageCodec> create_psd_codec() { return std::make_unique<PsdCodec>(); }
std::unique_ptr<IImageCodec> create_pcx_codec() { return std::make_unique<PcxCodec>(); }
std::unique_ptr<IImageCodec> create_wbmp_codec() { return std::make_unique<WbmpCodec>(); }

} // namespace kphoto
