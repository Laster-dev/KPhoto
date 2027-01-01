#pragma once

#include "codec_registry.hpp"

#include <memory>

namespace kphoto {

// Full-featured SVG & SVGZ (gzip-compressed SVG) codec powered by PlutoSVG + PlutoVG.
// Supports CSS <style>, <clipPath>, <mask>, <use>, gradients, <pattern>, nested transforms, and viewBox.
std::unique_ptr<IImageCodec> create_svg_codec();

} // namespace kphoto
