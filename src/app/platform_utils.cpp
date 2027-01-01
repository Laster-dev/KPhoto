#include "app/platform_utils.hpp"

#include <cstring>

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
    const uint8_t* src = buf.frames.empty() ? buf.pixels.data() : buf.frames.front().pixels.data();
    const uint32_t w = buf.width;
    const uint32_t h = buf.height;
    if (!src || w == 0 || h == 0) return false;

    const size_t pixel_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
    const size_t total_bytes = sizeof(BITMAPV5HEADER) + pixel_bytes;
    HGLOBAL hmem = ::GlobalAlloc(GMEM_MOVEABLE, total_bytes);
    if (!hmem) return false;
    auto* dst = static_cast<uint8_t*>(::GlobalLock(hmem));
    if (!dst) {
        ::GlobalFree(hmem);
        return false;
    }

    BITMAPV5HEADER hdr{};
    hdr.bV5Size = sizeof(BITMAPV5HEADER);
    hdr.bV5Width = static_cast<LONG>(w);
    hdr.bV5Height = -static_cast<LONG>(h); // top-down
    hdr.bV5Planes = 1;
    hdr.bV5BitCount = 32;
    hdr.bV5Compression = BI_BITFIELDS;
    hdr.bV5SizeImage = static_cast<DWORD>(pixel_bytes);
    hdr.bV5RedMask   = 0x00FF0000u;
    hdr.bV5GreenMask = 0x0000FF00u;
    hdr.bV5BlueMask  = 0x000000FFu;
    hdr.bV5AlphaMask = 0xFF000000u;
    hdr.bV5CSType = LCS_sRGB;
    hdr.bV5Intent = LCS_GM_IMAGES;
    std::memcpy(dst, &hdr, sizeof(hdr));

    uint8_t* px = dst + sizeof(hdr);
    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
    for (size_t i = 0; i < count; ++i) {
        px[i * 4 + 0] = src[i * 4 + 2]; // B
        px[i * 4 + 1] = src[i * 4 + 1]; // G
        px[i * 4 + 2] = src[i * 4 + 0]; // R
        px[i * 4 + 3] = src[i * 4 + 3]; // A
    }
    ::GlobalUnlock(hmem);

    if (!::OpenClipboard(nullptr)) {
        ::GlobalFree(hmem);
        return false;
    }
    ::EmptyClipboard();
    if (!::SetClipboardData(CF_DIBV5, hmem)) {
        ::CloseClipboard();
        ::GlobalFree(hmem);
        return false;
    }
    ::CloseClipboard();
    return true;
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
