#pragma once

#include "codec_registry.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace kphoto {

// Decode JPEG memory buffer via libjpeg-turbo (SIMD JCS_EXT_RGBA + DCT scaling + CMYK fallback)
bool decode_jpeg_turbo_memory(std::span<const uint8_t> bytes,
                              uint32_t max_dimension,
                              std::shared_ptr<ktui::ImageBuffer>& out_buf,
                              uint32_t& out_w,
                              uint32_t& out_h,
                              std::string& out_err);

std::unique_ptr<IImageCodec> create_jpeg_turbo_codec();

} // namespace kphoto
