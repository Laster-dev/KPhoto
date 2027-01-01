#pragma once

#include "kernetile.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kphoto {

// Encodes an RGBA8 ImageBuffer into a standard PNG byte stream (uses bundled zlib when available).
[[nodiscard]] bool encode_png_to_memory(const ktui::ImageBuffer& img, std::vector<uint8_t>& out);

// Encodes an RGBA8 ImageBuffer into a standard 32-bit BGRA BMP byte stream.
[[nodiscard]] bool encode_bmp_to_memory(const ktui::ImageBuffer& img, std::vector<uint8_t>& out);

// Encodes an RGBA8 ImageBuffer into a JPEG byte stream (alpha composited over white; quality 1..100).
[[nodiscard]] bool encode_jpeg_to_memory(const ktui::ImageBuffer& img, int quality, std::vector<uint8_t>& out);

// Saves an ImageBuffer to disk in PNG, JPEG, or BMP format based on utf8_path extension (defaults to PNG).
[[nodiscard]] bool save_image_to_file(const ktui::ImageBuffer& img,
                                      const std::string& utf8_path,
                                      std::string* error_out = nullptr);

} // namespace kphoto
