#pragma once

#include "codec_registry.hpp"

#include <memory>

namespace kphoto {

std::unique_ptr<IImageCodec> create_tga_codec();
std::unique_ptr<IImageCodec> create_pnm_codec();
std::unique_ptr<IImageCodec> create_hdr_codec();
std::unique_ptr<IImageCodec> create_psd_codec();
std::unique_ptr<IImageCodec> create_dds_codec();

} // namespace kphoto
