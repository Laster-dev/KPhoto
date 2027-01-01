#include "app/platform_utils.hpp"
#include "codec/image_encoder.hpp"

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
