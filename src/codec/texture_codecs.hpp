#pragma once

#include "codec_registry.hpp"

#include <memory>

namespace kphoto {

// DDS game texture codec: Uncompressed RGB/RGBA/BGRA + BC1/BC2/BC3/BC4/BC5/BC6H(UF16/SF16)/BC7 (DX10)
std::unique_ptr<IImageCodec> create_dds_codec();

// KTX2 game texture codec: Uncompressed + BC1-BC7 + ASTC 2D LDR (4x4..12x12) + ZLIB supercompression
std::unique_ptr<IImageCodec> create_ktx2_codec();

} // namespace kphoto
