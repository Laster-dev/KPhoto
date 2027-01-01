#pragma once

#include "codec_registry.hpp"

#include <cstdint>
#include <memory>
#include <span>

namespace kphoto {

// Returns true if the PNG byte stream contains an acTL chunk with num_frames > 1 before IDAT
bool is_apng_stream(std::span<const uint8_t> bytes) noexcept;

std::unique_ptr<IImageCodec> create_apng_codec();

} // namespace kphoto
