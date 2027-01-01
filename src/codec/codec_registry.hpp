#pragma once

#include "decoded_image.hpp"

#include <atomic>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kphoto {

struct DecodeOptions {
    uint32_t max_dimension{4096};  // Safety cap for huge bitmaps
    bool apply_exif_rotation{true};
    bool apply_icc_profile{true};  // Convert embedded ICC (Display P3 / AdobeRGB / etc.) to sRGB via skcms
    bool first_frame_only{false};  // Decode only frame 0 / page 0 (for instant previews & thumbnails)
    const std::atomic<uint64_t>* cancel_token{nullptr}; // Optional cooperative cancellation token
    uint64_t cancel_expected{0};
};

// Cross-platform codec interface (zero OS dependencies; ready for future dynamic plugins)
class IImageCodec {
public:
    virtual ~IImageCodec() = default;
    [[nodiscard]] virtual const char* name() const noexcept = 0;
    [[nodiscard]] virtual bool supports(ImageFormat fmt, std::span<const uint8_t> header) const noexcept = 0;
    virtual bool decode(std::span<const uint8_t> bytes,
                        ImageFormat fmt,
                        const DecodeOptions& opt,
                        DecodedImage& out) const = 0;
};

class CodecRegistry {
public:
    CodecRegistry();

    void register_codec(std::unique_ptr<IImageCodec> codec);

    // Decode from UTF-8 file path (cross-platform)
    DecodedImage decode_file(const std::string& utf8_path, const DecodeOptions& opt = {}) const;

    // Decode from memory bytes (for drag-drop / clipboard / network / tests)
    DecodedImage decode_memory(std::span<const uint8_t> bytes,
                               std::string_view file_name = {},
                               const DecodeOptions& opt = {}) const;

    // Supported file extensions (lowercase, without dot) for folder scanning & file dialogs
    [[nodiscard]] static bool is_supported_extension(std::string_view ext_lower) noexcept;
    [[nodiscard]] static std::vector<ktui::FileFilter> file_dialog_filters();

private:
    std::vector<std::unique_ptr<IImageCodec>> m_codecs;
};

} // namespace kphoto
