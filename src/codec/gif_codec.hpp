#pragma once

#include "codec_registry.hpp"

#include <memory>

namespace kphoto {

// High-speed pure-C++20 GIF87a/89a LZW decoder with:
// - Fast first-frame-only mode (for instant preview & thumbnails)
// - Cooperative cancellation via DecodeOptions::cancel_token
// - Direct 32-bit palette lookup & incremental sub-rect compositing
std::unique_ptr<IImageCodec> create_gif_codec();

} // namespace kphoto
