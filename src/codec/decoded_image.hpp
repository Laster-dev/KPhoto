#pragma once

#include "kernetile.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kphoto {

enum class ImageFormat : uint8_t {
    Unknown = 0,
    Jpeg,
    Png,
    Apng,
    WebP,
    Gif,
    Bmp,
    Heif,
    Avif,
    Qoi,
    Ico,
    Cur,
    Tga,
    Psd,
    Hdr,
    Pnm,
    Dds,
    Ktx2,
    Pcx,
    Wbmp,
    Svg,
    Tiff,
    RawPreview,
};

inline const char* image_format_name(ImageFormat fmt) noexcept {
    switch (fmt) {
        case ImageFormat::Jpeg:       return "JPEG";
        case ImageFormat::Png:        return "PNG";
        case ImageFormat::Apng:       return "APNG";
        case ImageFormat::WebP:       return "WebP";
        case ImageFormat::Gif:        return "GIF";
        case ImageFormat::Bmp:        return "BMP";
        case ImageFormat::Heif:       return "HEIF / HEIC";
        case ImageFormat::Avif:       return "AVIF";
        case ImageFormat::Qoi:        return "QOI";
        case ImageFormat::Ico:        return "ICO";
        case ImageFormat::Cur:        return "CUR";
        case ImageFormat::Tga:        return "TGA";
        case ImageFormat::Psd:        return "PSD";
        case ImageFormat::Hdr:        return "HDR";
        case ImageFormat::Pnm:        return "PNM";
        case ImageFormat::Dds:        return "DDS";
        case ImageFormat::Ktx2:       return "KTX2";
        case ImageFormat::Pcx:        return "PCX";
        case ImageFormat::Wbmp:       return "WBMP";
        case ImageFormat::Svg:        return "SVG";
        case ImageFormat::Tiff:       return "TIFF";
        case ImageFormat::RawPreview: return "RAW (Preview)";
        default:                      return "Unknown";
    }
}

struct ExifMetadata {
    bool present{false};
    uint16_t orientation{1};      // EXIF 1..8 (1=normal, 3=180, 6=90CW, 8=270CW, etc.)
    std::string make;
    std::string model;
    std::string software;
    std::string date_time;
    std::string exposure_time;    // e.g. "1/250 s"
    std::string f_number;         // e.g. "f/1.8"
    std::string focal_length;     // e.g. "35 mm"
    uint32_t iso{0};
};

// On-demand streaming animation decoder (keeps only 1 RGBA canvas in RAM instead of N uncompressed frames)
class IAnimatedStream {
public:
    virtual ~IAnimatedStream() = default;
    [[nodiscard]] virtual size_t frame_count() const noexcept = 0;
    [[nodiscard]] virtual size_t current_frame() const noexcept = 0;
    [[nodiscard]] virtual uint32_t current_delay_ms() const noexcept = 0;
    virtual bool seek_frame(size_t target_frame, std::vector<uint8_t>& dst_pixels) = 0;
};

struct DecodedImage {
    std::string file_path;
    std::string file_name;
    uint64_t file_size_bytes{0};
    ImageFormat format{ImageFormat::Unknown};
    std::string codec_name;

    uint32_t original_width{0};
    uint32_t original_height{0};
    bool is_svg{false};
    bool has_alpha{true};
    std::string svg_xml;          // Populated when is_svg == true (infinite vector zoom)

    std::shared_ptr<ktui::ImageBuffer> buffer; // Active RGBA8 static, animated, or streaming canvas
    std::shared_ptr<IAnimatedStream> anim_stream; // Optional streaming decoder (e.g. GIF)
    std::vector<std::shared_ptr<ktui::ImageBuffer>> pages; // Multi-page images (e.g. multi-page TIFF)
    size_t current_page{0};

    // Color management metadata
    std::string icc_profile_name; // e.g. "Display P3", "Adobe RGB (1998)", "sRGB"
    bool icc_applied{false};      // True when pixels were transformed to sRGB via skcms

    ExifMetadata exif;
    std::string error_message;

    [[nodiscard]] bool ok() const noexcept {
        if (is_svg) return !svg_xml.empty() && original_width > 0 && original_height > 0;
        return buffer && buffer->valid();
    }

    [[nodiscard]] bool is_animated() const noexcept {
        if (is_svg) return false;
        if (anim_stream && anim_stream->frame_count() > 1) return true;
        return buffer && buffer->is_animated();
    }

    [[nodiscard]] size_t frame_count() const noexcept {
        if (is_svg) return 1;
        if (anim_stream) return anim_stream->frame_count();
        return buffer ? buffer->frame_count() : 0;
    }

    [[nodiscard]] bool is_multipage() const noexcept {
        return !is_svg && pages.size() > 1;
    }

    [[nodiscard]] size_t page_count() const noexcept {
        if (is_svg) return 1;
        if (!pages.empty()) return pages.size();
        return ok() ? 1 : 0;
    }
};

// Detect format strictly from file header magic bytes (with optional extension hint for TGA/RAW)
ImageFormat detect_image_format(std::span<const uint8_t> bytes, std::string_view file_ext = {});

// Read entire file into memory (cross-platform UTF-8 path support, zero exceptions)
bool read_file_bytes(const std::string& utf8_path, std::vector<uint8_t>& out, uint64_t max_bytes = 256ULL * 1024 * 1024);

// Apply EXIF orientation (1..8) in-place to a decoded RGBA8 ImageBuffer
void apply_exif_orientation(ktui::ImageBuffer& buf, uint16_t orientation);

// Rotate a decoded RGBA8 ImageBuffer by 90 degrees clockwise or counter-clockwise
std::shared_ptr<ktui::ImageBuffer> rotate_image_90(const ktui::ImageBuffer& src, bool clockwise);

// Flip a decoded RGBA8 ImageBuffer horizontally (mirror) or vertically
std::shared_ptr<ktui::ImageBuffer> flip_image(const ktui::ImageBuffer& src, bool horizontal);

// Crop a decoded RGBA8 ImageBuffer to the clamped rectangle [x, y, w, h] (supports static & animated)
std::shared_ptr<ktui::ImageBuffer> crop_image(const ktui::ImageBuffer& src,
                                              uint32_t x, uint32_t y,
                                              uint32_t w, uint32_t h);

} // namespace kphoto
