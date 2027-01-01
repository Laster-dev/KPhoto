#include "exif_parser.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace kphoto {

namespace {

uint16_t rd16(const uint8_t* p, bool le) noexcept {
    return le ? static_cast<uint16_t>(p[0] | (p[1] << 8))
              : static_cast<uint16_t>((p[0] << 8) | p[1]);
}

uint32_t rd32(const uint8_t* p, bool le) noexcept {
    return le ? (static_cast<uint32_t>(p[0]) |
                 (static_cast<uint32_t>(p[1]) << 8) |
                 (static_cast<uint32_t>(p[2]) << 16) |
                 (static_cast<uint32_t>(p[3]) << 24))
              : ((static_cast<uint32_t>(p[0]) << 24) |
                 (static_cast<uint32_t>(p[1]) << 16) |
                 (static_cast<uint32_t>(p[2]) << 8) |
                 static_cast<uint32_t>(p[3]));
}

std::string trim_ascii(std::string_view sv) {
    while (!sv.empty() && (sv.back() == '\0' || sv.back() == ' ' || sv.back() == '\r' || sv.back() == '\n' || sv.back() == '\t')) {
        sv.remove_suffix(1);
    }
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
        sv.remove_prefix(1);
    }
    return std::string(sv);
}

std::string read_ascii_value(std::span<const uint8_t> tiff, bool le, uint32_t count, const uint8_t* val_field) {
    if (count == 0) return {};
    if (count <= 4) {
        return trim_ascii(std::string_view(reinterpret_cast<const char*>(val_field), count));
    }
    const uint32_t off = rd32(val_field, le);
    if (off >= tiff.size()) return {};
    const size_t avail = std::min<size_t>(count, tiff.size() - off);
    return trim_ascii(std::string_view(reinterpret_cast<const char*>(tiff.data() + off), avail));
}

bool read_rational(std::span<const uint8_t> tiff, bool le, const uint8_t* val_field, uint32_t& num, uint32_t& den) noexcept {
    const uint32_t off = rd32(val_field, le);
    if (off + 8 > tiff.size()) return false;
    num = rd32(tiff.data() + off, le);
    den = rd32(tiff.data() + off + 4, le);
    return den != 0;
}

void parse_ifd(std::span<const uint8_t> tiff, bool le, uint32_t ifd_offset, ExifMetadata& out, bool is_sub_ifd, uint32_t& out_exif_sub_ifd) {
    if (ifd_offset + 2 > tiff.size()) return;
    const uint16_t count = rd16(tiff.data() + ifd_offset, le);
    size_t pos = static_cast<size_t>(ifd_offset) + 2;
    for (uint16_t i = 0; i < count; ++i, pos += 12) {
        if (pos + 12 > tiff.size()) break;
        const uint8_t* e = tiff.data() + pos;
        const uint16_t tag = rd16(e, le);
        const uint16_t type = rd16(e + 2, le);
        const uint32_t cnt = rd32(e + 4, le);
        const uint8_t* vf = e + 8;

        if (!is_sub_ifd) {
            if (tag == 0x010F && type == 2) {
                out.make = read_ascii_value(tiff, le, cnt, vf);
                out.present = true;
            } else if (tag == 0x0110 && type == 2) {
                out.model = read_ascii_value(tiff, le, cnt, vf);
                out.present = true;
            } else if (tag == 0x0112 && type == 3 && cnt >= 1) {
                const uint16_t ori = rd16(vf, le);
                if (ori >= 1 && ori <= 8) {
                    out.orientation = ori;
                    out.present = true;
                }
            } else if (tag == 0x0131 && type == 2) {
                out.software = read_ascii_value(tiff, le, cnt, vf);
                out.present = true;
            } else if (tag == 0x0132 && type == 2 && out.date_time.empty()) {
                out.date_time = read_ascii_value(tiff, le, cnt, vf);
                out.present = true;
            } else if (tag == 0x8769 && (type == 4 || type == 3)) {
                out_exif_sub_ifd = (type == 4) ? rd32(vf, le) : rd16(vf, le);
            }
        } else {
            if (tag == 0x829A && type == 5) { // ExposureTime
                uint32_t num = 0, den = 1;
                if (read_rational(tiff, le, vf, num, den) && num > 0) {
                    char buf[48];
                    if (num >= den) {
                        std::snprintf(buf, sizeof(buf), "%.2g s", static_cast<double>(num) / static_cast<double>(den));
                    } else {
                        const uint32_t denom = static_cast<uint32_t>(std::lround(static_cast<double>(den) / static_cast<double>(num)));
                        std::snprintf(buf, sizeof(buf), "1/%u s", std::max(1u, denom));
                    }
                    out.exposure_time = buf;
                    out.present = true;
                }
            } else if (tag == 0x829D && type == 5) { // FNumber
                uint32_t num = 0, den = 1;
                if (read_rational(tiff, le, vf, num, den) && num > 0) {
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "f/%.1f", static_cast<double>(num) / static_cast<double>(den));
                    out.f_number = buf;
                    out.present = true;
                }
            } else if (tag == 0x8827 && (type == 3 || type == 4)) { // ISOSpeedRatings
                out.iso = (type == 3) ? rd16(vf, le) : rd32(vf, le);
                out.present = true;
            } else if (tag == 0x9003 && type == 2) { // DateTimeOriginal
                auto dt = read_ascii_value(tiff, le, cnt, vf);
                if (!dt.empty()) {
                    out.date_time = std::move(dt);
                    out.present = true;
                }
            } else if (tag == 0x920A && type == 5) { // FocalLength
                uint32_t num = 0, den = 1;
                if (read_rational(tiff, le, vf, num, den) && num > 0) {
                    char buf[32];
                    const double mm = static_cast<double>(num) / static_cast<double>(den);
                    if (std::abs(mm - std::round(mm)) < 0.05) {
                        std::snprintf(buf, sizeof(buf), "%.0f mm", std::round(mm));
                    } else {
                        std::snprintf(buf, sizeof(buf), "%.1f mm", mm);
                    }
                    out.focal_length = buf;
                    out.present = true;
                }
            }
        }
    }
}

ExifMetadata parse_tiff_exif(std::span<const uint8_t> tiff) {
    ExifMetadata out{};
    if (tiff.size() < 8) return out;

    bool le = true;
    if (tiff[0] == 'I' && tiff[1] == 'I') {
        le = true;
    } else if (tiff[0] == 'M' && tiff[1] == 'M') {
        le = false;
    } else {
        return out;
    }

    const uint16_t magic = rd16(tiff.data() + 2, le);
    if (magic != 42 && magic != 0x4F52 && magic != 0x0055) { // Standard TIFF, Olympus ORF, Panasonic RW2
        return out;
    }

    const uint32_t ifd0 = rd32(tiff.data() + 4, le);
    uint32_t exif_sub_ifd = 0;
    parse_ifd(tiff, le, ifd0, out, false, exif_sub_ifd);
    if (exif_sub_ifd > 0 && exif_sub_ifd < tiff.size()) {
        uint32_t dummy = 0;
        parse_ifd(tiff, le, exif_sub_ifd, out, true, dummy);
    }
    return out;
}

ExifMetadata parse_jpeg_exif(std::span<const uint8_t> bytes) {
    if (bytes.size() < 4 || bytes[0] != 0xFF || bytes[1] != 0xD8) return {};
    size_t pos = 2;
    while (pos + 4 <= bytes.size()) {
        if (bytes[pos] != 0xFF) break;
        while (pos < bytes.size() && bytes[pos] == 0xFF) ++pos;
        if (pos >= bytes.size()) break;
        const uint8_t marker = bytes[pos++];
        if (marker == 0xDA || marker == 0xD9) break; // SOS or EOI
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
        if (pos + 2 > bytes.size()) break;
        const uint16_t seg_len = static_cast<uint16_t>((bytes[pos] << 8) | bytes[pos + 1]);
        if (seg_len < 2 || pos + seg_len > bytes.size()) break;
        if (marker == 0xE1 && seg_len >= 8) {
            const uint8_t* payload = bytes.data() + pos + 2;
            const size_t payload_len = seg_len - 2;
            if (payload_len >= 14 && std::memcmp(payload, "Exif\0\0", 6) == 0) {
                return parse_tiff_exif(std::span<const uint8_t>(payload + 6, payload_len - 6));
            }
        }
        pos += seg_len;
    }
    return {};
}

ExifMetadata parse_webp_exif(std::span<const uint8_t> bytes) {
    if (bytes.size() < 20) return {};
    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WEBP", 4) != 0) return {};
    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const uint8_t* hdr = bytes.data() + pos;
        const uint32_t chunk_sz = rd32(hdr + 4, true);
        pos += 8;
        if (pos + chunk_sz > bytes.size()) break;
        if (std::memcmp(hdr, "EXIF", 4) == 0 && chunk_sz >= 8) {
            const uint8_t* payload = bytes.data() + pos;
            size_t len = chunk_sz;
            if (len >= 6 && std::memcmp(payload, "Exif\0\0", 6) == 0) {
                payload += 6;
                len -= 6;
            }
            return parse_tiff_exif(std::span<const uint8_t>(payload, len));
        }
        pos += chunk_sz + (chunk_sz & 1u);
    }
    return {};
}

} // namespace

ExifMetadata parse_exif_from_image(std::span<const uint8_t> file_bytes, ImageFormat fmt) {
    switch (fmt) {
        case ImageFormat::Jpeg:
            return parse_jpeg_exif(file_bytes);
        case ImageFormat::WebP:
            return parse_webp_exif(file_bytes);
        case ImageFormat::Tiff:
        case ImageFormat::RawPreview:
            return parse_tiff_exif(file_bytes);
        default:
            return {};
    }
}

bool extract_raw_embedded_jpeg(std::span<const uint8_t> raw_bytes, std::vector<uint8_t>& out_jpeg) {
    out_jpeg.clear();
    if (raw_bytes.size() < 64) return false;

    size_t best_start = 0;
    size_t best_len = 0;

    // Scan for SOI (FF D8 FF E0..FF DB/C0) and walk JPEG segments cleanly to EOI (FF D9)
    for (size_t i = 0; i + 4 < raw_bytes.size(); ++i) {
        if (raw_bytes[i] != 0xFF || raw_bytes[i + 1] != 0xD8 || raw_bytes[i + 2] != 0xFF) {
            continue;
        }
        const uint8_t m3 = raw_bytes[i + 3];
        if (!((m3 >= 0xE0 && m3 <= 0xEF) || m3 == 0xDB || m3 == 0xC0 || m3 == 0xC4)) {
            continue;
        }

        // Walk JPEG headers to SOS, then find EOI
        size_t pos = i + 2;
        bool valid_sos = false;
        while (pos + 4 <= raw_bytes.size()) {
            if (raw_bytes[pos] != 0xFF) break;
            while (pos < raw_bytes.size() && raw_bytes[pos] == 0xFF) ++pos;
            if (pos >= raw_bytes.size()) break;
            const uint8_t marker = raw_bytes[pos++];
            if (marker == 0xDA) { // Start of Scan
                valid_sos = true;
                break;
            }
            if (marker == 0xD9 || marker == 0xD8) break;
            if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
            if (pos + 2 > raw_bytes.size()) break;
            const uint16_t seg_len = static_cast<uint16_t>((raw_bytes[pos] << 8) | raw_bytes[pos + 1]);
            if (seg_len < 2 || pos + seg_len > raw_bytes.size()) break;
            pos += seg_len;
        }

        if (!valid_sos) continue;

        // Scan compressed entropy stream for EOI (FF D9)
        size_t end_pos = 0;
        for (size_t j = pos; j + 1 < raw_bytes.size(); ++j) {
            if (raw_bytes[j] == 0xFF && raw_bytes[j + 1] == 0xD9) {
                end_pos = j + 2;
                break;
            }
        }
        if (end_pos > i) {
            const size_t len = end_pos - i;
            if (len > best_len) {
                best_start = i;
                best_len = len;
            }
            i = end_pos - 1;
        }
    }

    if (best_len < 4096) return false;
    out_jpeg.assign(raw_bytes.begin() + static_cast<ptrdiff_t>(best_start),
                    raw_bytes.begin() + static_cast<ptrdiff_t>(best_start + best_len));
    return true;
}

} // namespace kphoto
