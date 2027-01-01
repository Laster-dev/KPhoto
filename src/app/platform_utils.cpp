#include "app/platform_utils.hpp"
#include "app/settings_state.hpp"
#include "codec/image_encoder.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#include <Windows.h>
#include <shellapi.h>
#endif

namespace kphoto {

void reveal_file_in_os(const std::string& utf8_path) {
    if (utf8_path.empty()) return;
#if defined(_WIN32)
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, nullptr, 0);
    if (wlen <= 0) return;
    std::wstring wpath(static_cast<size_t>(wlen - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, wpath.data(), wlen);
    std::wstring args = L"/select,\"" + wpath + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
#endif
}

bool copy_image_to_clipboard(const DecodedImage* img) {
    if (!img || !img->ok() || img->is_svg || !img->buffer || !img->buffer->valid()) return false;
#if defined(_WIN32)
    const auto& buf = *img->buffer;
    const uint8_t* src = (!buf.frames.empty() && !buf.frames.front().pixels.empty())
        ? buf.frames.front().pixels.data()
        : (buf.pixels.empty() ? nullptr : buf.pixels.data());
    const uint32_t w = buf.width;
    const uint32_t h = buf.height;
    if (!src || w == 0 || h == 0) return false;

    // 1. Standard bottom-up 24-bit BI_RGB CF_DIB (100% compatible with Paint, Office, chat apps, Win+V)
    const size_t stride = ((static_cast<size_t>(w) * 3u + 3u) & ~static_cast<size_t>(3u));
    const size_t pixel_bytes = stride * static_cast<size_t>(h);
    const size_t dib_total = sizeof(BITMAPINFOHEADER) + pixel_bytes;
    HGLOBAL hdib = ::GlobalAlloc(GMEM_MOVEABLE, dib_total);
    if (!hdib) return false;
    auto* dib_dst = static_cast<uint8_t*>(::GlobalLock(hdib));
    if (!dib_dst) {
        ::GlobalFree(hdib);
        return false;
    }

    BITMAPINFOHEADER hdr{};
    hdr.biSize = sizeof(BITMAPINFOHEADER);
    hdr.biWidth = static_cast<LONG>(w);
    hdr.biHeight = static_cast<LONG>(h); // positive = bottom-up (universal Windows convention)
    hdr.biPlanes = 1;
    hdr.biBitCount = 24;
    hdr.biCompression = BI_RGB;
    hdr.biSizeImage = static_cast<DWORD>(pixel_bytes);
    hdr.biXPelsPerMeter = 2835;
    hdr.biYPelsPerMeter = 2835;
    std::memcpy(dib_dst, &hdr, sizeof(hdr));

    uint8_t* dib_px = dib_dst + sizeof(hdr);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* srow = src + static_cast<size_t>(h - 1u - y) * static_cast<size_t>(w) * 4u;
        uint8_t* drow = dib_px + static_cast<size_t>(y) * stride;
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t r = srow[x * 4 + 0];
            const uint32_t g = srow[x * 4 + 1];
            const uint32_t b = srow[x * 4 + 2];
            const uint32_t a = srow[x * 4 + 3];
            // Composite semi-transparent pixels onto white background for opaque 24-bit DIB consumers
            const uint32_t inv_a = 255u - a;
            drow[x * 3 + 0] = static_cast<uint8_t>((b * a + 255u * inv_a + 127u) / 255u);
            drow[x * 3 + 1] = static_cast<uint8_t>((g * a + 255u * inv_a + 127u) / 255u);
            drow[x * 3 + 2] = static_cast<uint8_t>((r * a + 255u * inv_a + 127u) / 255u);
        }
        for (size_t pad = static_cast<size_t>(w) * 3u; pad < stride; ++pad) {
            drow[pad] = 0;
        }
    }
    ::GlobalUnlock(hdib);

    // 2. Lossless PNG clipboard format (preserves full alpha channel for modern apps/browsers)
    HGLOBAL hpng = nullptr;
    const UINT cf_png = ::RegisterClipboardFormatW(L"PNG");
    if (cf_png != 0) {
        std::vector<uint8_t> png_bytes;
        if (encode_png_to_memory(buf, png_bytes) && !png_bytes.empty()) {
            hpng = ::GlobalAlloc(GMEM_MOVEABLE, png_bytes.size());
            if (hpng) {
                if (void* p = ::GlobalLock(hpng)) {
                    std::memcpy(p, png_bytes.data(), png_bytes.size());
                    ::GlobalUnlock(hpng);
                } else {
                    ::GlobalFree(hpng);
                    hpng = nullptr;
                }
            }
        }
    }

    HWND owner = ::GetActiveWindow();
    if (!owner) owner = ::GetForegroundWindow();
    if (!::OpenClipboard(owner) && (!owner || !::OpenClipboard(nullptr))) {
        ::GlobalFree(hdib);
        if (hpng) ::GlobalFree(hpng);
        return false;
    }
    ::EmptyClipboard();

    bool ok = false;
    if (hpng && cf_png != 0) {
        if (::SetClipboardData(cf_png, hpng)) {
            hpng = nullptr; // owned by clipboard
            ok = true;
        }
    }
    if (::SetClipboardData(CF_DIB, hdib)) {
        hdib = nullptr; // owned by clipboard
        ok = true;
    }
    ::CloseClipboard();

    if (hdib) ::GlobalFree(hdib);
    if (hpng) ::GlobalFree(hpng);
    return ok;
#else
    return false;
#endif
}

std::shared_ptr<DecodedImage> paste_image_from_clipboard(const CodecRegistry& codecs) {
#if defined(_WIN32)
    HWND owner = ::GetActiveWindow();
    if (!owner) owner = ::GetForegroundWindow();
    if (!::OpenClipboard(owner) && (!owner || !::OpenClipboard(nullptr))) {
        return nullptr;
    }

    std::shared_ptr<DecodedImage> result;

    // 1. Prefer lossless PNG format if present (preserves full alpha channel)
    const UINT cf_png = ::RegisterClipboardFormatW(L"PNG");
    if (cf_png != 0 && ::IsClipboardFormatAvailable(cf_png)) {
        if (HANDLE h = ::GetClipboardData(cf_png)) {
            const size_t sz = ::GlobalSize(h);
            if (const auto* bytes = static_cast<const uint8_t*>(::GlobalLock(h))) {
                if (sz > 8) {
                    auto dec = std::make_shared<DecodedImage>(
                        codecs.decode_memory(std::span<const uint8_t>(bytes, sz), "剪贴板图像.png"));
                    if (dec && dec->ok()) {
                        dec->file_name = "剪贴板图像";
                        dec->codec_name = "Clipboard PNG";
                        result = std::move(dec);
                    }
                }
                ::GlobalUnlock(h);
            }
        }
    }

    // 2. Fallback to standard CF_DIB (24-bit / 32-bit BI_RGB or BI_BITFIELDS)
    if (!result && ::IsClipboardFormatAvailable(CF_DIB)) {
        if (HANDLE h = ::GetClipboardData(CF_DIB)) {
            const size_t sz = ::GlobalSize(h);
            if (const auto* data = static_cast<const uint8_t*>(::GlobalLock(h))) {
                if (sz >= sizeof(BITMAPINFOHEADER)) {
                    BITMAPINFOHEADER hdr{};
                    std::memcpy(&hdr, data, sizeof(hdr));
                    const int32_t w_signed = hdr.biWidth;
                    const int32_t h_signed = hdr.biHeight;
                    const uint32_t w = (w_signed > 0) ? static_cast<uint32_t>(w_signed) : 0u;
                    const uint32_t height = (h_signed < 0)
                        ? static_cast<uint32_t>(-static_cast<int64_t>(h_signed))
                        : static_cast<uint32_t>(h_signed);
                    const bool top_down = (h_signed < 0);
                    const uint16_t bpp = hdr.biBitCount;

                    if (w > 0 && height > 0 && w <= 16384 && height <= 16384 &&
                        (bpp == 24 || bpp == 32) &&
                        (hdr.biCompression == BI_RGB || hdr.biCompression == BI_BITFIELDS) &&
                        hdr.biSize >= sizeof(BITMAPINFOHEADER) && hdr.biSize <= sz) {
                        size_t pixel_off = hdr.biSize;
                        if (hdr.biCompression == BI_BITFIELDS && hdr.biSize == sizeof(BITMAPINFOHEADER)) {
                            pixel_off += 12u; // 3 DWORD color masks
                        } else if (hdr.biClrUsed > 0) {
                            pixel_off += static_cast<size_t>(hdr.biClrUsed) * 4u;
                        }
                        const size_t src_stride = ((static_cast<size_t>(w) * bpp + 31u) / 32u) * 4u;
                        if (pixel_off + src_stride * height <= sz) {
                            const uint8_t* src = data + pixel_off;
                            std::vector<uint8_t> rgba(static_cast<size_t>(w) * height * 4u);
                            bool has_nonzero_alpha = false;
                            if (bpp == 32) {
                                for (uint32_t y = 0; y < height && !has_nonzero_alpha; ++y) {
                                    const uint8_t* srow = src + static_cast<size_t>(y) * src_stride;
                                    for (uint32_t x = 0; x < w; ++x) {
                                        if (srow[x * 4 + 3] != 0) {
                                            has_nonzero_alpha = true;
                                            break;
                                        }
                                    }
                                }
                            }
                            for (uint32_t y = 0; y < height; ++y) {
                                const uint32_t sy = top_down ? y : (height - 1u - y);
                                const uint8_t* srow = src + static_cast<size_t>(sy) * src_stride;
                                uint8_t* drow = rgba.data() + static_cast<size_t>(y) * w * 4u;
                                if (bpp == 24) {
                                    for (uint32_t x = 0; x < w; ++x) {
                                        drow[x * 4 + 0] = srow[x * 3 + 2];
                                        drow[x * 4 + 1] = srow[x * 3 + 1];
                                        drow[x * 4 + 2] = srow[x * 3 + 0];
                                        drow[x * 4 + 3] = 255u;
                                    }
                                } else {
                                    for (uint32_t x = 0; x < w; ++x) {
                                        drow[x * 4 + 0] = srow[x * 4 + 2];
                                        drow[x * 4 + 1] = srow[x * 4 + 1];
                                        drow[x * 4 + 2] = srow[x * 4 + 0];
                                        drow[x * 4 + 3] = has_nonzero_alpha ? srow[x * 4 + 3] : 255u;
                                    }
                                }
                            }
                            auto buf = ktui::ImageBuffer::from_rgba8(w, height, std::move(rgba));
                            if (buf && buf->valid()) {
                                auto dec = std::make_shared<DecodedImage>();
                                dec->buffer = std::move(buf);
                                dec->format = ImageFormat::Bmp;
                                dec->file_name = "剪贴板图像";
                                dec->codec_name = "Clipboard DIB";
                                dec->original_width = w;
                                dec->original_height = height;
                                dec->file_size_bytes = static_cast<uint64_t>(sz);
                                result = std::move(dec);
                            }
                        }
                    }
                }
                ::GlobalUnlock(h);
            }
        }
    }

    ::CloseClipboard();
    return result;
#else
    (void)codecs;
    return nullptr;
#endif
}

bool set_desktop_wallpaper(const DecodedImage* img, const std::string& utf8_path) {
    if (!img || !img->ok() || img->is_svg || !img->buffer || !img->buffer->valid()) return false;

    // Determine whether original file can be used directly (JPEG / PNG / BMP)
    std::string target_path = utf8_path;
    bool needs_export = target_path.empty();
    if (!needs_export) {
        std::string ext;
        const size_t dot = target_path.find_last_of('.');
        const size_t sep = target_path.find_last_of("\\/");
        if (dot != std::string::npos && (sep == std::string::npos || dot > sep)) {
            for (size_t i = dot + 1; i < target_path.size(); ++i) {
                char c = target_path[i];
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
                ext.push_back(c);
            }
        }
        needs_export = !(ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "bmp");
    }

    if (needs_export) {
        std::string cfg = default_settings_config_path();
        const size_t sep = cfg.find_last_of("\\/");
        const std::string dir = (sep == std::string::npos) ? std::string(".") : cfg.substr(0, sep);
#if defined(_WIN32)
        target_path = dir + "\\wallpaper.png";
        int wlen = ::MultiByteToWideChar(CP_UTF8, 0, dir.c_str(), -1, nullptr, 0);
        if (wlen > 1) {
            std::wstring wdir(static_cast<size_t>(wlen - 1), L'\0');
            ::MultiByteToWideChar(CP_UTF8, 0, dir.c_str(), -1, wdir.data(), wlen);
            ::CreateDirectoryW(wdir.c_str(), nullptr);
        }
#else
        target_path = dir + "/wallpaper.png";
#endif
        if (!save_image_to_file(*img->buffer, target_path)) return false;
    }

#if defined(_WIN32)
    int wlen = ::MultiByteToWideChar(CP_UTF8, 0, target_path.c_str(), -1, nullptr, 0);
    if (wlen <= 1) return false;
    std::wstring wpath(static_cast<size_t>(wlen), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, target_path.c_str(), -1, wpath.data(), wlen);
    return ::SystemParametersInfoW(
        SPI_SETDESKWALLPAPER, 0, wpath.data(),
        SPIF_UPDATEINIFILE | SPIF_SENDCHANGE) != FALSE;
#elif defined(__linux__)
    const std::string uri = "file://" + target_path;
    const int r1 = std::system(("gsettings set org.gnome.desktop.background picture-uri \"" + uri + "\" >/dev/null 2>&1").c_str());
    (void)std::system(("gsettings set org.gnome.desktop.background picture-uri-dark \"" + uri + "\" >/dev/null 2>&1").c_str());
    return r1 == 0;
#elif defined(__APPLE__)
    const std::string cmd = "osascript -e 'tell application \"Finder\" to set desktop picture to POSIX file \"" + target_path + "\"' >/dev/null 2>&1";
    return std::system(cmd.c_str()) == 0;
#else
    return false;
#endif
}

bool move_file_to_recycle_bin(const std::string& utf8_path) {
    if (utf8_path.empty()) return false;
#if defined(_WIN32)
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, nullptr, 0);
    if (wlen <= 1) return false;
    std::wstring wpath(static_cast<size_t>(wlen + 1), L'\0'); // double-null terminated
    MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, wpath.data(), wlen);
    wpath[static_cast<size_t>(wlen)] = L'\0';

    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = wpath.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return ::SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
#else
    return false;
#endif
}

bool rename_file_utf8(const std::string& old_utf8_path, const std::string& new_utf8_path) {
    if (old_utf8_path.empty() || new_utf8_path.empty() || old_utf8_path == new_utf8_path) return false;
#if defined(_WIN32)
    auto to_w = [](const std::string& s) -> std::wstring {
        int n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
        if (n <= 1) return {};
        std::wstring out(static_cast<size_t>(n - 1), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
        return out;
    };
    const std::wstring wold = to_w(old_utf8_path);
    const std::wstring wnew = to_w(new_utf8_path);
    if (wold.empty() || wnew.empty()) return false;
    return ::MoveFileW(wold.c_str(), wnew.c_str()) != FALSE;
#else
    return std::rename(old_utf8_path.c_str(), new_utf8_path.c_str()) == 0;
#endif
}

std::string get_startup_file_arg(int argc, char** argv) {
#if defined(_WIN32)
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        std::string res;
        if (wargc >= 2 && wargv[1] && wargv[1][0] != L'\0') {
            int ulen = WideCharToMultiByte(CP_UTF8, 0, wargv[1], -1, nullptr, 0, nullptr, nullptr);
            if (ulen > 1) {
                res.resize(static_cast<size_t>(ulen - 1));
                WideCharToMultiByte(CP_UTF8, 0, wargv[1], -1, res.data(), ulen, nullptr, nullptr);
            }
        }
        LocalFree(wargv);
        return res;
    }
#endif
    return (argc >= 2 && argv && argv[1]) ? std::string(argv[1]) : std::string{};
}

} // namespace kphoto
