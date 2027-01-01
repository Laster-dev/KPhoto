#include "icc_profile.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#if defined(KPHOTO_HAS_ZLIB)
#include <zlib.h>
#endif

#if defined(KPHOTO_HAS_SKCMS)
#include "skcms.h"
#endif

namespace kphoto {

namespace {

uint16_t rd16be(const uint8_t* p) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t rd32be(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

uint32_t rd32le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

std::string trim_clean(std::string_view sv) {
    while (!sv.empty() && (sv.back() == '\0' || sv.back() == ' ' || sv.back() == '\r' || sv.back() == '\n' || sv.back() == '\t')) {
        sv.remove_suffix(1);
    }
    while (!sv.empty() && (sv.front() == '\0' || sv.front() == ' ' || sv.front() == '\t')) {
        sv.remove_prefix(1);
    }
    return std::string(sv);
}

#if defined(KPHOTO_HAS_ZLIB)
bool inflate_zlib_bytes(const uint8_t* src, size_t src_len, std::vector<uint8_t>& out, size_t max_out = 16u * 1024u * 1024u) {
    out.clear();
    if (!src || src_len == 0) return false;

    z_stream strm{};
    strm.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(src));
    strm.avail_in = static_cast<uInt>(std::min<size_t>(src_len, 0x7FFFFFFFu));
    if (inflateInit(&strm) != Z_OK) return false;

    std::array<uint8_t, 16384> chunk{};
    int ret = Z_OK;
    while (ret == Z_OK) {
        strm.next_out = chunk.data();
        strm.avail_out = static_cast<uInt>(chunk.size());
        ret = inflate(&strm, Z_NO_FLUSH);
        const size_t have = chunk.size() - strm.avail_out;
        if (have > 0) {
            if (out.size() + have > max_out) {
                inflateEnd(&strm);
                out.clear();
                return false;
            }
            out.insert(out.end(), chunk.begin(), chunk.begin() + static_cast<ptrdiff_t>(have));
        }
    }
    inflateEnd(&strm);
    return ret == Z_STREAM_END && !out.empty();
}
#endif

// JPEG APP2 "ICC_PROFILE\0" multi-chunk reassembly
ExtractedIcc extract_jpeg_icc(std::span<const uint8_t> bytes) {
    ExtractedIcc res;
    if (bytes.size() < 4 || bytes[0] != 0xFF || bytes[1] != 0xD8) return res;

    struct Part {
        const uint8_t* ptr{nullptr};
        size_t len{0};
    };
    std::array<Part, 256> parts{};
    uint8_t expected_count = 0;

    size_t pos = 2;
    while (pos + 4 <= bytes.size()) {
        if (bytes[pos] != 0xFF) break;
        while (pos < bytes.size() && bytes[pos] == 0xFF) ++pos;
        if (pos >= bytes.size()) break;
        const uint8_t marker = bytes[pos++];
        if (marker == 0xD9 || marker == 0xDA) break; // EOI or SOS
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
        if (pos + 2 > bytes.size()) break;
        const uint16_t seg_len = rd16be(bytes.data() + pos);
        if (seg_len < 2 || pos + seg_len > bytes.size()) break;

        // APP2 = 0xE2; header = "ICC_PROFILE\0" (12 bytes) + seq_no (1) + count (1)
        if (marker == 0xE2 && seg_len >= 16) {
            const uint8_t* payload = bytes.data() + pos + 2;
            const size_t payload_len = seg_len - 2;
            if (std::memcmp(payload, "ICC_PROFILE\0", 12) == 0) {
                const uint8_t seq = payload[12];
                const uint8_t cnt = payload[13];
                if (seq >= 1 && cnt >= 1 && seq <= cnt) {
                    if (expected_count == 0) expected_count = cnt;
                    if (cnt == expected_count && parts[seq].ptr == nullptr) {
                        parts[seq] = Part{payload + 14, payload_len - 14};
                    }
                }
            }
        }
        pos += seg_len;
    }

    if (expected_count == 0) return res;
    size_t total = 0;
    for (uint8_t i = 1; i <= expected_count; ++i) {
        if (!parts[i].ptr) return res; // incomplete sequence
        total += parts[i].len;
    }
    if (total == 0 || total > 16u * 1024u * 1024u) return res;
    res.bytes.reserve(total);
    for (uint8_t i = 1; i <= expected_count; ++i) {
        res.bytes.insert(res.bytes.end(), parts[i].ptr, parts[i].ptr + parts[i].len);
    }
    return res;
}

// PNG / APNG iCCP or sRGB chunk extraction
ExtractedIcc extract_png_icc(std::span<const uint8_t> bytes) {
    ExtractedIcc res;
    static constexpr uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (bytes.size() < 20 || std::memcmp(bytes.data(), kPngSig, 8) != 0) return res;

    bool has_srgb_chunk = false;
    size_t pos = 8;
    while (pos + 12 <= bytes.size()) {
        const uint32_t len = rd32be(bytes.data() + pos);
        const uint8_t* type = bytes.data() + pos + 4;
        const size_t data_off = pos + 8;
        if (static_cast<uint64_t>(data_off) + len + 4 > bytes.size()) break;

        if (std::memcmp(type, "IDAT", 4) == 0 || std::memcmp(type, "IEND", 4) == 0) {
            break; // Ancillary color chunks appear before first IDAT
        }
        if (std::memcmp(type, "sRGB", 4) == 0 && len >= 1) {
            has_srgb_chunk = true;
        } else if (std::memcmp(type, "iCCP", 4) == 0 && len > 2) {
            const uint8_t* p = bytes.data() + data_off;
            size_t nul = 0;
            while (nul < len && nul < 80 && p[nul] != 0) ++nul;
            if (nul < len && nul + 2 < len) {
                res.hint_name = trim_clean(std::string_view(reinterpret_cast<const char*>(p), nul));
                const uint8_t comp_method = p[nul + 1];
                if (comp_method == 0) {
#if defined(KPHOTO_HAS_ZLIB)
                    inflate_zlib_bytes(p + nul + 2, len - (nul + 2), res.bytes);
#endif
                }
            }
            if (!res.bytes.empty()) return res;
        }
        pos = data_off + len + 4;
    }

    if (has_srgb_chunk && res.hint_name.empty()) {
        res.hint_name = "sRGB";
    }
    return res;
}

// WebP RIFF ICCP chunk extraction
ExtractedIcc extract_webp_icc(std::span<const uint8_t> bytes) {
    ExtractedIcc res;
    if (bytes.size() < 20 ||
        std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WEBP", 4) != 0) {
        return res;
    }
    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const uint8_t* hdr = bytes.data() + pos;
        const uint32_t sz = rd32le(hdr + 4);
        pos += 8;
        if (static_cast<uint64_t>(pos) + sz > bytes.size()) break;
        if (std::memcmp(hdr, "ICCP", 4) == 0 && sz > 0 && sz <= 16u * 1024u * 1024u) {
            res.bytes.assign(bytes.data() + pos, bytes.data() + pos + sz);
            return res;
        }
        pos += sz + (sz & 1u);
    }
    return res;
}

} // namespace

ExtractedIcc extract_icc_profile(std::span<const uint8_t> file_bytes, ImageFormat fmt) {
    switch (fmt) {
        case ImageFormat::Jpeg:
            return extract_jpeg_icc(file_bytes);
        case ImageFormat::Png:
        case ImageFormat::Apng:
            return extract_png_icc(file_bytes);
        case ImageFormat::WebP:
            return extract_webp_icc(file_bytes);
        default:
            return {};
    }
}

std::string parse_icc_description(std::span<const uint8_t> icc_bytes) {
    if (icc_bytes.size() < 132) return {};
    const uint32_t tag_count = rd32be(icc_bytes.data() + 128);
    if (tag_count == 0 || tag_count > 1024) return {};
    if (132u + static_cast<size_t>(tag_count) * 12u > icc_bytes.size()) return {};

    for (uint32_t i = 0; i < tag_count; ++i) {
        const uint8_t* entry = icc_bytes.data() + 132u + static_cast<size_t>(i) * 12u;
        if (std::memcmp(entry, "desc", 4) != 0) continue;
        const uint32_t off = rd32be(entry + 4);
        const uint32_t sz = rd32be(entry + 8);
        if (static_cast<uint64_t>(off) + sz > icc_bytes.size() || sz < 12) continue;

        const uint8_t* tag = icc_bytes.data() + off;
        // ICC v2 'desc' type
        if (std::memcmp(tag, "desc", 4) == 0 && sz >= 12) {
            const uint32_t ascii_len = rd32be(tag + 8);
            if (ascii_len > 0 && 12u + ascii_len <= sz) {
                return trim_clean(std::string_view(reinterpret_cast<const char*>(tag + 12), ascii_len));
            }
        }
        // ICC v4 'mluc' type (UTF-16BE localized string; extract first record as ASCII/UTF-8)
        if (std::memcmp(tag, "mluc", 4) == 0 && sz >= 28) {
            const uint32_t num_records = rd32be(tag + 8);
            if (num_records >= 1) {
                const uint32_t str_len = rd32be(tag + 20);
                const uint32_t str_off = rd32be(tag + 24);
                if (static_cast<uint64_t>(str_off) + str_len <= sz && str_len >= 2) {
                    std::string out;
                    out.reserve(str_len / 2);
                    for (uint32_t k = 0; k + 1 < str_len; k += 2) {
                        const uint16_t ch = rd16be(tag + str_off + k);
                        if (ch == 0) break;
                        if (ch < 0x80) {
                            out.push_back(static_cast<char>(ch));
                        } else if (ch < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (ch >> 6)));
                            out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (ch >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
                        }
                    }
                    return trim_clean(out);
                }
            }
        }
    }
    return {};
}

bool apply_icc_profile_to_buffer(ktui::ImageBuffer& buf,
                                 std::span<const uint8_t> icc_bytes,
                                 std::string_view hint_name,
                                 std::string& out_profile_name) {
    if (!icc_bytes.empty()) {
        std::string desc = parse_icc_description(icc_bytes);
        if (!desc.empty()) {
            out_profile_name = std::move(desc);
        } else if (!hint_name.empty()) {
            out_profile_name = std::string(hint_name);
        } else {
            out_profile_name = "Embedded ICC";
        }
    } else if (!hint_name.empty()) {
        out_profile_name = std::string(hint_name);
        return false;
    } else {
        return false;
    }

#if defined(KPHOTO_HAS_SKCMS)
    if (!buf.valid()) return false;

    skcms_ICCProfile src_profile{};
    if (!skcms_Parse(icc_bytes.data(), icc_bytes.size(), &src_profile)) {
        return false;
    }

    // Only transform RGB-based profiles (Display P3, AdobeRGB, ProPhoto, Rec.2020, etc.)
    if (src_profile.data_color_space != skcms_Signature_RGB) {
        return false;
    }

    const skcms_ICCProfile* dst_profile = skcms_sRGB_profile();
    if (skcms_ApproximatelyEqualProfiles(&src_profile, dst_profile)) {
        return false; // Already sRGB: skip redundant pixel pass
    }

    bool any_transformed = false;
    const size_t pixel_count = static_cast<size_t>(buf.width) * buf.height;
    if (pixel_count == 0) return false;

    if (!buf.frames.empty()) {
        for (auto& fr : buf.frames) {
            if (fr.pixels.size() >= pixel_count * 4u) {
                if (skcms_Transform(fr.pixels.data(), skcms_PixelFormat_RGBA_8888, skcms_AlphaFormat_Unpremul,
                                    &src_profile,
                                    fr.pixels.data(), skcms_PixelFormat_RGBA_8888, skcms_AlphaFormat_Unpremul,
                                    dst_profile, pixel_count)) {
                    any_transformed = true;
                }
            }
        }
    } else if (buf.pixels.size() >= pixel_count * 4u) {
        any_transformed = skcms_Transform(buf.pixels.data(), skcms_PixelFormat_RGBA_8888, skcms_AlphaFormat_Unpremul,
                                          &src_profile,
                                          buf.pixels.data(), skcms_PixelFormat_RGBA_8888, skcms_AlphaFormat_Unpremul,
                                          dst_profile, pixel_count);
    }

    if (any_transformed) {
        buf.cache_key = ktui::ImageBuffer::next_cache_key();
    }
    return any_transformed;
#else
    (void)buf;
    return false;
#endif
}

} // namespace kphoto
