#pragma once

#include "decoded_image.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kphoto {

struct ExtractedIcc {
    std::vector<uint8_t> bytes;
    std::string hint_name; // e.g. PNG iCCP profile name or "sRGB" from sRGB chunk
};

// Extract embedded ICC profile from JPEG (APP2), PNG/APNG (iCCP/sRGB), WebP (ICCP), or TIFF/RAW (tag 0x8773)
ExtractedIcc extract_icc_profile(std::span<const uint8_t> file_bytes, ImageFormat fmt);

// Read human-readable description string ('desc' tag) from raw ICC profile bytes
std::string parse_icc_description(std::span<const uint8_t> icc_bytes);

// Transform RGBA8 pixels in ImageBuffer (static or animated) from embedded ICC profile to sRGB via skcms.
// Returns true if a non-identity color transform was actually applied.
// Always populates out_profile_name if an ICC profile or hint was recognized.
bool apply_icc_profile_to_buffer(ktui::ImageBuffer& buf,
                                 std::span<const uint8_t> icc_bytes,
                                 std::string_view hint_name,
                                 std::string& out_profile_name);

} // namespace kphoto
