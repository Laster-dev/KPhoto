#pragma once

#include "codec_registry.hpp"

#include <memory>

namespace kphoto {

std::unique_ptr<IImageCodec> create_heif_avif_codec();

} // namespace kphoto
