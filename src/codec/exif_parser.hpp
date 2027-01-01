#pragma once

#include "decoded_image.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace kphoto {

// Pure C++20 zero-dependency EXIF parser (supports JPEG APP1, WebP EXIF chunk, and TIFF/RAW headers)
ExifMetadata parse_exif_from_image(std::span<const uint8_t> file_bytes, ImageFormat fmt);

// Fast embedded JPEG preview extractor for camera RAW files (CR2, NEF, ARW, DNG, ORF, RW2, PEF, SRW)
// Scans for the largest valid embedded JPEG stream so RAW photos open in milliseconds.
bool extract_raw_embedded_jpeg(std::span<const uint8_t> raw_bytes, std::vector<uint8_t>& out_jpeg);

} // namespace kphoto
