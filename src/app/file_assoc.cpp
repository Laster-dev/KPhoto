#include "app/file_assoc.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>

#if defined(_WIN32)
#include <Windows.h>
#include <ShlObj.h>
#include <shellapi.h>
#elif defined(__linux__)
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace kphoto {

namespace {

inline constexpr std::array<const char*, 43> kAssocExtensions = {
    ".jpg", ".jpeg", ".jpe", ".jfif", ".png", ".apng", ".webp", ".gif", ".bmp", ".dib",
    ".tif", ".tiff", ".heic", ".heif", ".hif", ".avif", ".qoi", ".ico", ".cur", ".svg", ".svgz",
    ".psd", ".tga", ".hdr", ".dds", ".ktx2", ".pcx", ".wbmp",
    ".pbm", ".pgm", ".ppm", ".pnm", ".pam",
    ".cr2", ".cr3", ".nef", ".arw", ".dng", ".orf", ".rw2", ".pef", ".srw", ".raf"
};

#if defined(_WIN32)

constexpr const wchar_t* kProgId = L"KPhoto.Image";
constexpr const wchar_t* kAppRegName = L"KPhoto";
constexpr const wchar_t* kCapabilitiesPath = L"Software\\KPhoto\\Capabilities";
constexpr const wchar_t* kFileAssocSubkey = L"Software\\KPhoto\\Capabilities\\FileAssociations";
constexpr const wchar_t* kRegisteredAppsPath = L"Software\\RegisteredApplications";

std::wstring ascii_to_wide(const char* s) {
    std::wstring out;
    if (!s) return out;
    while (*s) {
        out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*s++)));
    }
    return out;
}

std::wstring get_current_exe_path_w() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD len = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) return {};
        if (len < buf.size() - 1) {
            buf.resize(len);
            return buf;
        }
        buf.resize(buf.size() * 2);
        if (buf.size() > 32768) return {};
    }
}

bool reg_set_sz(HKEY root, const wchar_t* subkey, const wchar_t* value_name, const std::wstring& data) {
    HKEY hkey = nullptr;
    if (::RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hkey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    const DWORD bytes = static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t));
    const LSTATUS st = ::RegSetValueExW(
        hkey, value_name, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(data.c_str()), bytes);
    ::RegCloseKey(hkey);
    return st == ERROR_SUCCESS;
}

bool reg_read_sz(HKEY root, const wchar_t* subkey, const wchar_t* value_name, std::wstring& out) {
    DWORD type = 0;
    DWORD bytes = 0;
    if (::RegGetValueW(root, subkey, value_name, RRF_RT_REG_SZ, &type, nullptr, &bytes) != ERROR_SUCCESS || bytes == 0) {
        return false;
    }
    out.resize(bytes / sizeof(wchar_t));
    if (::RegGetValueW(root, subkey, value_name, RRF_RT_REG_SZ, &type, out.data(), &bytes) != ERROR_SUCCESS) {
        out.clear();
        return false;
    }
    while (!out.empty() && out.back() == L'\0') out.pop_back();
    return true;
}

#elif defined(__linux__)

inline constexpr std::array<const char*, 28> kLinuxMimeTypes = {
    "image/jpeg", "image/png", "image/apng", "image/webp",
    "image/gif", "image/bmp", "image/tiff", "image/heif",
    "image/heic", "image/avif", "image/svg+xml", "image/x-icon",
    "image/vnd.microsoft.icon", "image/vnd.adobe.photoshop",
    "image/x-tga", "image/vnd.radiance", "image/x-dds",
    "image/x-portable-anymap", "image/x-portable-bitmap",
    "image/x-portable-graymap", "image/x-portable-pixmap", "image/qoi",
    "image/x-canon-cr2", "image/x-nikon-nef", "image/x-sony-arw",
    "image/x-adobe-dng", "image/x-olympus-orf", "image/x-fuji-raf"
};

std::string get_current_exe_path_linux() {
    char buf[4096];
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return {};
    buf[n] = '\0';
    return std::string(buf, static_cast<size_t>(n));
}

std::string get_xdg_applications_dir() {
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && xdg[0] != '\0') {
        return std::string(xdg) + "/applications";
    }
    if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
        return std::string(home) + "/.local/share/applications";
    }
    return {};
}

void ensure_dir_recursive(const std::string& path) {
    if (path.empty()) return;
    std::string cur;
    for (size_t i = 0; i < path.size(); ++i) {
        cur.push_back(path[i]);
        if (path[i] == '/' && cur.size() > 1) {
            ::mkdir(cur.c_str(), 0755);
        }
    }
    ::mkdir(cur.c_str(), 0755);
}

#endif

} // namespace

FileAssocStatus query_file_association_status() {
#if defined(_WIN32)
    std::wstring cap;
    if (!reg_read_sz(HKEY_CURRENT_USER, kRegisteredAppsPath, kAppRegName, cap) || cap.empty()) {
        return {false, "尚未向 Windows 注册为图片打开方式"};
    }
    std::wstring cmd;
    const std::wstring exe = get_current_exe_path_w();
    if (reg_read_sz(HKEY_CURRENT_USER, L"Software\\Classes\\KPhoto.Image\\shell\\open\\command", nullptr, cmd)) {
        if (!exe.empty() && cmd.find(exe) == std::wstring::npos) {
            return {true, "已注册（但指向其他路径，建议重新注册更新为当前程序位置）"};
        }
    }
    return {true, "已向当前用户注册 " + std::to_string(kAssocExtensions.size()) + " 种图片格式（可在系统默认应用中一键设为默认）"};
#elif defined(__linux__)
    const std::string dir = get_xdg_applications_dir();
    if (dir.empty()) return {false, "未找到用户 XDG 应用目录"};
    const std::string desktop_file = dir + "/kphoto.desktop";
    struct stat st{};
    if (::stat(desktop_file.c_str(), &st) == 0) {
        return {true, "已注册 XDG 桌面入口 (" + desktop_file + ")"};
    }
    return {false, "尚未注册 XDG 桌面应用关联"};
#elif defined(__APPLE__)
    return {false, "macOS 请通过 Finder「显示简介 → 打开方式 → 全部更改」设置默认图片查看器"};
#else
    return {false, "当前平台暂不支持自动注册文件关联"};
#endif
}

FileAssocResult register_file_associations() {
#if defined(_WIN32)
    const std::wstring exe = get_current_exe_path_w();
    if (exe.empty()) {
        return {false, "无法获取 KPhoto.exe 当前路径"};
    }

    const std::wstring open_cmd = L"\"" + exe + L"\" \"%1\"";
    const std::wstring icon_val = L"\"" + exe + L"\",0";

    bool ok = true;
    ok = ok && reg_set_sz(HKEY_CURRENT_USER, L"Software\\Classes\\KPhoto.Image", nullptr, L"KPhoto 图像");
    ok = ok && reg_set_sz(HKEY_CURRENT_USER, L"Software\\Classes\\KPhoto.Image", L"FriendlyTypeName", L"KPhoto 图像");
    ok = ok && reg_set_sz(HKEY_CURRENT_USER, L"Software\\Classes\\KPhoto.Image\\DefaultIcon", nullptr, icon_val);
    ok = ok && reg_set_sz(HKEY_CURRENT_USER, L"Software\\Classes\\KPhoto.Image\\shell\\open\\command", nullptr, open_cmd);

    ok = ok && reg_set_sz(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\KPhoto.exe", L"FriendlyAppName", L"KPhoto");
    ok = ok && reg_set_sz(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\KPhoto.exe\\DefaultIcon", nullptr, icon_val);
    ok = ok && reg_set_sz(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\KPhoto.exe\\shell\\open\\command", nullptr, open_cmd);

    ok = ok && reg_set_sz(HKEY_CURRENT_USER, kCapabilitiesPath, L"ApplicationName", L"KPhoto");
    ok = ok && reg_set_sz(HKEY_CURRENT_USER, kCapabilitiesPath, L"ApplicationDescription", L"轻量、快速的现代照片查看器");

    for (const char* ext : kAssocExtensions) {
        const std::wstring wext = ascii_to_wide(ext);
        const std::wstring owp = L"Software\\Classes\\" + wext + L"\\OpenWithProgids";
        ok = ok && reg_set_sz(HKEY_CURRENT_USER, owp.c_str(), kProgId, L"");
        ok = ok && reg_set_sz(HKEY_CURRENT_USER, kFileAssocSubkey, wext.c_str(), kProgId);
    }

    ok = ok && reg_set_sz(HKEY_CURRENT_USER, kRegisteredAppsPath, kAppRegName, kCapabilitiesPath);

    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    if (!ok) {
        return {false, "写入用户注册表时发生部分错误"};
    }
    return {true, "已完成注册！请点击「打开系统默认应用设置」将 KPhoto 设为默认图片查看器"};
#elif defined(__linux__)
    const std::string exe = get_current_exe_path_linux();
    const std::string dir = get_xdg_applications_dir();
    if (exe.empty() || dir.empty()) {
        return {false, "无法获取程序路径或 XDG 应用目录"};
    }
    ensure_dir_recursive(dir);
    const std::string desktop_file = dir + "/kphoto.desktop";
    std::FILE* fp = std::fopen(desktop_file.c_str(), "wb");
    if (!fp) {
        return {false, "无法写入 " + desktop_file};
    }

    std::string mimes;
    for (const char* m : kLinuxMimeTypes) {
        mimes += m;
        mimes += ";";
    }
    std::fprintf(fp,
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=KPhoto\n"
        "Comment=Lightweight Modern Photo Viewer\n"
        "Exec=\"%s\" %%F\n"
        "Terminal=false\n"
        "Categories=Graphics;Viewer;\n"
        "MimeType=%s\n",
        exe.c_str(), mimes.c_str());
    std::fclose(fp);

    std::string mime_args;
    for (const char* m : kLinuxMimeTypes) {
        mime_args += " ";
        mime_args += m;
    }
    (void)std::system(("update-desktop-database \"" + dir + "\" >/dev/null 2>&1").c_str());
    (void)std::system(("xdg-mime default kphoto.desktop" + mime_args + " >/dev/null 2>&1").c_str());
    return {true, "已生成 kphoto.desktop 并通过 xdg-mime 设为默认图片查看器"};
#elif defined(__APPLE__)
    return {false, "macOS 需通过系统 Finder「显示简介 → 打开方式 → 全部更改」设置默认应用"};
#else
    return {false, "当前平台暂不支持自动注册文件关联"};
#endif
}

FileAssocResult unregister_file_associations() {
#if defined(_WIN32)
    HKEY hreg = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, kRegisteredAppsPath, 0, KEY_SET_VALUE, &hreg) == ERROR_SUCCESS) {
        ::RegDeleteValueW(hreg, kAppRegName);
        ::RegCloseKey(hreg);
    }
    for (const char* ext : kAssocExtensions) {
        const std::wstring wext = ascii_to_wide(ext);
        const std::wstring owp = L"Software\\Classes\\" + wext + L"\\OpenWithProgids";
        HKEY howp = nullptr;
        if (::RegOpenKeyExW(HKEY_CURRENT_USER, owp.c_str(), 0, KEY_SET_VALUE, &howp) == ERROR_SUCCESS) {
            ::RegDeleteValueW(howp, kProgId);
            ::RegCloseKey(howp);
        }
    }
    ::RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\KPhoto");
    ::RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\KPhoto.Image");
    ::RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\KPhoto.exe");
    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return {true, "已移除 KPhoto 的用户级文件关联注册项"};
#elif defined(__linux__)
    const std::string dir = get_xdg_applications_dir();
    if (!dir.empty()) {
        const std::string desktop_file = dir + "/kphoto.desktop";
        std::remove(desktop_file.c_str());
        (void)std::system(("update-desktop-database \"" + dir + "\" >/dev/null 2>&1").c_str());
    }
    return {true, "已移除 kphoto.desktop 桌面关联文件"};
#else
    return {false, "当前平台暂不支持自动移除文件关联"};
#endif
}

bool open_system_default_apps_settings() {
#if defined(_WIN32)
    HINSTANCE r = ::ShellExecuteW(
        nullptr, L"open", L"ms-settings:defaultapps?registeredAppUser=KPhoto",
        nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(r) > 32) return true;
    r = ::ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(r) > 32;
#elif defined(__linux__)
    if (std::system("gnome-control-center default-apps >/dev/null 2>&1 &") == 0) return true;
    if (std::system("kcmshell6 kcm_componentchooser >/dev/null 2>&1 &") == 0) return true;
    if (std::system("xfce4-mime-settings >/dev/null 2>&1 &") == 0) return true;
    return false;
#elif defined(__APPLE__)
    return std::system("open x-apple.systempreferences:com.apple.Desktop-Settings.extension >/dev/null 2>&1 &") == 0;
#else
    return false;
#endif
}

} // namespace kphoto
