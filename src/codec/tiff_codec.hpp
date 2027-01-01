#pragma once

#include "codec_registry.hpp"

#include <memory>

namespace kphoto {

std::unique_ptr<IImageCodec> create_tiff_codec();

} // namespace kphoto
