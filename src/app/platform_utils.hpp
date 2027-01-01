#pragma once

#include "codec/decoded_image.hpp"

#include <string>

namespace kphoto {

// Opens the OS file manager and selects the given UTF-8 file path.
void reveal_file_in_os(const std::string& utf8_path);

// Copies the active RGBA8 image pixels to the OS clipboard (CF_DIBV5 on Windows).
[[nodiscard]] bool copy_image_to_clipboard(const DecodedImage* img);

// Moves the given UTF-8 file path to the OS Recycle Bin / Trash.
[[nodiscard]] bool move_file_to_recycle_bin(const std::string& utf8_path);

// Extracts the first command-line file argument as UTF-8.
[[nodiscard]] std::string get_startup_file_arg(int argc, char** argv);

} // namespace kphoto
