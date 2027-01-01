#pragma once

#include "codec/decoded_image.hpp"
#include "kernetile.hpp"

#include <cstdint>
#include <string>

namespace kphoto {

[[nodiscard]] std::string format_file_size(uint64_t bytes);

// Formats image metadata and EXIF parameters into a clean multi-line clipboard summary.
[[nodiscard]] std::string format_image_info_text(const DecodedImage* img, const std::string& full_path);

// Builds the Fluent 2 info dialog body widget.
[[nodiscard]] ktui::WidgetPtr build_info_dialog_content(const DecodedImage* img, const std::string& full_path);

// Builds the Fluent 2 keyboard shortcuts reference dialog body widget.
[[nodiscard]] ktui::WidgetPtr build_shortcuts_dialog_content();

} // namespace kphoto
