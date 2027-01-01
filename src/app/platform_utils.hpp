#pragma once

#include "codec/codec_registry.hpp"
#include "codec/decoded_image.hpp"

#include <memory>
#include <string>

namespace kphoto {

// Opens the OS file manager and selects the given UTF-8 file path.
void reveal_file_in_os(const std::string& utf8_path);

// Copies the active RGBA8 image pixels to the OS clipboard (PNG + 24-bit CF_DIB on Windows).
[[nodiscard]] bool copy_image_to_clipboard(const DecodedImage* img);

// Pastes an image (PNG or DIB/DIBV5) from the OS clipboard as a DecodedImage (nullptr if none).
[[nodiscard]] std::shared_ptr<DecodedImage> paste_image_from_clipboard(const CodecRegistry& codecs);

// Sets the given decoded image (or file path) as the desktop wallpaper (cross-platform).
// Non-native formats (HEIC/AVIF/WebP/TIFF/clipboard) are exported to a PNG cache file automatically.
[[nodiscard]] bool set_desktop_wallpaper(const DecodedImage* img, const std::string& utf8_path);

// Moves the given UTF-8 file path to the OS Recycle Bin / Trash.
[[nodiscard]] bool move_file_to_recycle_bin(const std::string& utf8_path);

// Renames a file on disk (UTF-8 paths, cross-platform). Returns false if target exists or fails.
[[nodiscard]] bool rename_file_utf8(const std::string& old_utf8_path, const std::string& new_utf8_path);

// Extracts the first command-line file argument as UTF-8.
[[nodiscard]] std::string get_startup_file_arg(int argc, char** argv);

} // namespace kphoto
