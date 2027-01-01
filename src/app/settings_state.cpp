#include "app/settings_state.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

#if defined(_WIN32)
#include <Windows.h>
#include <ShlObj.h>
#endif

namespace kphoto {

namespace {

void mark_subtree_needs_layout(ktui::RenderNode* node) {
    if (!node) return;
    node->mark_needs_layout();
    node->mark_needs_paint();
    for (ktui::RenderNode* child = node->first_child(); child; child = child->next_sibling()) {
        mark_subtree_needs_layout(child);
    }
}

#if defined(_WIN32)
std::string wide_to_utf8(const wchar_t* wstr, int wlen = -1) {
    if (!wstr) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, wstr, wlen, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    const size_t out_len = (wlen == -1 && n > 0) ? static_cast<size_t>(n - 1) : static_cast<size_t>(n);
    std::string out(out_len, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wstr, wlen, out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring utf8_to_wide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

int CALLBACK enum_font_family_proc(const LOGFONTW* lf, const TEXTMETRICW*, DWORD, LPARAM lparam) {
    auto* names = reinterpret_cast<std::vector<std::wstring>*>(lparam);
    if (lf && lf->lfFaceName[0] != L'\0' && lf->lfFaceName[0] != L'@') {
        names->emplace_back(lf->lfFaceName);
    }
    return 1;
}

std::vector<std::string> enumerate_system_font_families() {
    std::vector<std::wstring> names;
    if (HDC hdc = ::GetDC(nullptr)) {
        LOGFONTW lf{};
        lf.lfCharSet = DEFAULT_CHARSET;
        ::EnumFontFamiliesExW(hdc, &lf, enum_font_family_proc,
                              reinterpret_cast<LPARAM>(&names), 0);
        ::ReleaseDC(nullptr, hdc);
    }
    std::sort(names.begin(), names.end(), [](const std::wstring& a, const std::wstring& b) {
        return ::_wcsicmp(a.c_str(), b.c_str()) < 0;
    });
    names.erase(std::unique(names.begin(), names.end(),
                            [](const std::wstring& a, const std::wstring& b) {
                                return ::_wcsicmp(a.c_str(), b.c_str()) == 0;
                            }),
                names.end());

    std::vector<std::string> result;
    result.reserve(names.size());
    for (const auto& name : names) {
        result.push_back(wide_to_utf8(name.c_str(), static_cast<int>(name.size())));
    }
    return result;
}

bool query_system_prefers_dark() noexcept {
    DWORD val = 0;
    DWORD sz = sizeof(val);
    if (::RegGetValueW(HKEY_CURRENT_USER,
                       L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                       L"AppsUseLightTheme",
                       RRF_RT_REG_DWORD,
                       nullptr,
                       &val,
                       &sz) == ERROR_SUCCESS) {
        return val == 0;
    }
    return true;
}

void ensure_parent_dir_exists(const std::wstring& file_path) {
    const size_t sep = file_path.find_last_of(L"\\/");
    if (sep == std::wstring::npos) return;
    const std::wstring dir = file_path.substr(0, sep);
    ::CreateDirectoryW(dir.c_str(), nullptr);
}
#else
std::vector<std::string> enumerate_system_font_families() { return {}; }
bool query_system_prefers_dark() noexcept { return true; }
#endif

bool resolve_theme_is_dark(int theme_mode) noexcept {
    const int m = std::clamp(theme_mode, 0, 2);
    if (m == 0) return query_system_prefers_dark();
    return m == 2;
}

int parse_int(std::string_view sv, int fallback) noexcept {
    if (sv.empty()) return fallback;
    std::string tmp(sv);
    char* end = nullptr;
    long v = std::strtol(tmp.c_str(), &end, 10);
    if (end == tmp.c_str()) return fallback;
    return static_cast<int>(v);
}

double parse_double(std::string_view sv, double fallback) noexcept {
    if (sv.empty()) return fallback;
    std::string tmp(sv);
    char* end = nullptr;
    double v = std::strtod(tmp.c_str(), &end);
    if (end == tmp.c_str()) return fallback;
    return v;
}

std::string_view trim_view(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

} // namespace

std::string default_settings_config_path() {
#if defined(_WIN32)
    PWSTR appdata = nullptr;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appdata)) && appdata) {
        std::string dir = wide_to_utf8(appdata);
        ::CoTaskMemFree(appdata);
        if (!dir.empty()) {
            return dir + "\\KPhoto\\settings.ini";
        }
    }
#endif
    return "kphoto_settings.ini";
}

void ensure_system_fonts(SettingsState& state) {
    if (state.system_fonts_loaded) return;
    state.system_fonts = enumerate_system_font_families();
    state.system_fonts_loaded = true;
    state.font_family_idx.set(font_family_index_for(state, state.active_font_family));
}

int font_family_index_for(SettingsState& state, const std::string& family) {
    if (family.empty()) return 0;
    ensure_system_fonts(state);
    for (int i = 0; i < static_cast<int>(state.system_fonts.size()); ++i) {
        if (state.system_fonts[static_cast<size_t>(i)] == family) return i + 1;
    }
    state.system_fonts.push_back(family);
    return static_cast<int>(state.system_fonts.size());
}

std::string font_family_for_index(const SettingsState& state, int idx) {
    if (idx <= 0 || idx > static_cast<int>(state.system_fonts.size())) return {};
    return state.system_fonts[static_cast<size_t>(idx - 1)];
}

void apply_theme_mode(SettingsState& state, int mode) {
    const int clamped = std::clamp(mode, 0, 2);
    state.theme_mode.set(clamped);
    const bool dark = resolve_theme_is_dark(clamped);
    state.is_dark.set(dark);
    if (state.app) {
        state.app->set_theme(dark ? ktui::Theme::dark() : ktui::Theme::light());
    }
#if defined(_WIN32)
    if (state.window && state.window->platform_window()) {
        if (HWND hwnd = static_cast<HWND>(state.window->platform_window()->get_native_handle())) {
            if (HMODULE dwm = ::GetModuleHandleW(L"dwmapi.dll")) {
                using DwmSetAttrFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
                if (auto set_attr = reinterpret_cast<DwmSetAttrFn>(::GetProcAddress(dwm, "DwmSetWindowAttribute"))) {
                    const BOOL dm = dark ? TRUE : FALSE;
                    const COLORREF cap = dark ? RGB(28, 28, 32) : RGB(243, 243, 243);
                    set_attr(hwnd, 20u, &dm, sizeof(dm));   // DWMWA_USE_IMMERSIVE_DARK_MODE
                    set_attr(hwnd, 35u, &cap, sizeof(cap)); // DWMWA_CAPTION_COLOR
                }
            }
        }
    }
#endif
    if (state.on_chrome_sync) state.on_chrome_sync();
}

void apply_backdrop(SettingsState& state, int backdrop_idx) {
    const int clamped = std::clamp(backdrop_idx, 0, 3);
    state.backdrop_idx.set(clamped);
    static constexpr ktui::WindowBackdrop kMap[4] = {
        ktui::WindowBackdrop::Mica,
        ktui::WindowBackdrop::MicaAlt,
        ktui::WindowBackdrop::Acrylic,
        ktui::WindowBackdrop::None,
    };
    if (state.window) {
        const bool hw_active = state.window->is_hardware_accelerated();
        const ktui::WindowBackdrop bd = (!hw_active && clamped == 2) ? ktui::WindowBackdrop::Mica : kMap[clamped];
        state.window->set_backdrop(bd);
        state.window->request_redraw();
    }
}

void apply_ui_density(SettingsState& state, int density) noexcept {
    const int clamped = std::clamp(density, 0, 2);
    static constexpr float kUiScales[3] = {0.92f, 1.00f, 1.12f};
    ktui::Window::set_global_ui_scale(kUiScales[clamped]);
    static constexpr float kMenuScales[3] = {0.85f, 1.0f, 1.15f};
    ktui::MenuFlyout::set_scale(kMenuScales[clamped]);
    if (state.window) {
        mark_subtree_needs_layout(state.window->root_render_box());
        state.window->request_redraw();
    }
}

void apply_font_family(SettingsState& state, int idx) {
    const int max_idx = static_cast<int>(state.system_fonts.size());
    idx = std::clamp(idx, 0, max_idx);
    state.active_font_family = font_family_for_index(state, idx);
    kernetile::text::set_default_font_family(state.active_font_family);
    if (state.window) {
        mark_subtree_needs_layout(state.window->root_render_box());
        state.window->request_redraw();
    }
}

void apply_font_size(SettingsState& state, double size) {
    const float clamped = std::clamp(static_cast<float>(size), kMinFontSize, kMaxFontSize);
    kernetile::text::set_global_font_scale(clamped / kBaseFontSize);
    if (state.window) {
        mark_subtree_needs_layout(state.window->root_render_box());
        state.window->request_redraw();
    }
}

void apply_font_weight(SettingsState& state, int idx) {
    idx = std::clamp(idx, 0, kFontWeightOptionCount - 1);
    kernetile::text::set_global_font_weight(static_cast<uint16_t>(kFontWeightOptions[idx].weight));
    if (state.window) {
        mark_subtree_needs_layout(state.window->root_render_box());
        state.window->request_redraw();
    }
}

void apply_motion_settings(int animation_mode, bool pointer_reveal_enabled) noexcept {
    switch (animation_mode) {
        case 1:
            ktui::MotionSettings::set_animations_enabled(true);
            break;
        case 2:
            ktui::MotionSettings::set_animations_enabled(false);
            break;
        default:
            ktui::MotionSettings::reset_to_system_animations();
            break;
    }
    ktui::Theme::set_global_pointer_reveal(pointer_reveal_enabled);
}

void apply_all_settings(SettingsState& state) {
    apply_theme_mode(state, state.theme_mode.get());
    apply_backdrop(state, state.backdrop_idx.get());
    apply_ui_density(state, state.ui_density.get());
    kernetile::text::set_default_font_family(state.active_font_family);
    apply_font_size(state, state.font_size.get());
    apply_font_weight(state, state.font_weight_idx.get());
    apply_motion_settings(state.animation_mode.get(), state.pointer_reveal_enabled.get());
    if (state.window) {
        state.window->set_always_on_top(state.always_on_top.get());
        state.window->request_redraw();
    }
    if (state.on_viewer_settings_changed) state.on_viewer_settings_changed();
    if (state.on_chrome_sync) state.on_chrome_sync();
}

void reset_default_settings(SettingsState& state) {
    state.theme_mode.set(0);
    state.backdrop_idx.set(0);
    state.ui_density.set(1);
    state.active_font_family.clear();
    state.font_family_idx.set(0);
    state.font_size.set(static_cast<double>(kBaseFontSize));
    state.font_weight_idx.set(1);
    state.animation_mode.set(0);
    state.pointer_reveal_enabled.set(true);
    state.transparent_bg_idx.set(0);
    state.wheel_behavior_idx.set(0);
    state.slideshow_interval_idx.set(1);
    state.upscale_small_images.set(false);
    state.loop_navigation.set(true);
    state.filmstrip_mode_idx.set(0);
    state.last_active_filmstrip_mode = 0;
    state.filmstrip_position_idx.set(0);
    state.folder_sort_by.set(0);
    state.folder_sort_asc.set(1);
    state.always_on_top.set(false);
    apply_all_settings(state);
    if (state.on_folder_sort_changed) state.on_folder_sort_changed();
    save_settings_config(state);
}

void load_settings_config(SettingsState& state) {
    if (state.config_path.empty()) {
        state.config_path = default_settings_config_path();
    }

    std::FILE* fp = nullptr;
#if defined(_WIN32)
    const std::wstring wpath = utf8_to_wide(state.config_path);
    fp = ::_wfopen(wpath.c_str(), L"rb");
#else
    fp = std::fopen(state.config_path.c_str(), "rb");
#endif
    if (!fp) return;

    char line[512];
    while (std::fgets(line, sizeof(line), fp)) {
        const std::string_view sv = trim_view(line);
        if (sv.empty() || sv.front() == '#' || sv.front() == ';') continue;
        const size_t eq = sv.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view key = trim_view(sv.substr(0, eq));
        const std::string_view val = trim_view(sv.substr(eq + 1));

        if (key == "theme_mode") state.theme_mode.set(std::clamp(parse_int(val, 0), 0, 2));
        else if (key == "backdrop_idx") state.backdrop_idx.set(std::clamp(parse_int(val, 0), 0, 3));
        else if (key == "ui_density") state.ui_density.set(std::clamp(parse_int(val, 1), 0, 2));
        else if (key == "font_family") state.active_font_family = std::string(val);
        else if (key == "font_size") state.font_size.set(std::clamp(parse_double(val, kBaseFontSize), static_cast<double>(kMinFontSize), static_cast<double>(kMaxFontSize)));
        else if (key == "font_weight_idx") state.font_weight_idx.set(std::clamp(parse_int(val, 1), 0, kFontWeightOptionCount - 1));
        else if (key == "animation_mode") state.animation_mode.set(std::clamp(parse_int(val, 0), 0, 2));
        else if (key == "pointer_reveal_enabled") state.pointer_reveal_enabled.set(parse_int(val, 1) != 0);
        else if (key == "transparent_bg_idx") state.transparent_bg_idx.set(std::clamp(parse_int(val, 0), 0, 3));
        else if (key == "wheel_behavior_idx") state.wheel_behavior_idx.set(std::clamp(parse_int(val, 0), 0, 1));
        else if (key == "slideshow_interval_idx") state.slideshow_interval_idx.set(std::clamp(parse_int(val, 1), 0, 3));
        else if (key == "upscale_small_images") state.upscale_small_images.set(parse_int(val, 0) != 0);
        else if (key == "loop_navigation") state.loop_navigation.set(parse_int(val, 1) != 0);
        else if (key == "filmstrip_mode_idx") {
            const int m = std::clamp(parse_int(val, 0), 0, 2);
            state.filmstrip_mode_idx.set(m);
            if (m != 2) state.last_active_filmstrip_mode = m;
        }
        else if (key == "show_filmstrip") {
            if (parse_int(val, 1) == 0) state.filmstrip_mode_idx.set(2);
        }
        else if (key == "filmstrip_position_idx") state.filmstrip_position_idx.set(std::clamp(parse_int(val, 0), 0, 3));
        else if (key == "folder_sort_by") state.folder_sort_by.set(std::clamp(parse_int(val, 0), 0, 2));
        else if (key == "folder_sort_asc") state.folder_sort_asc.set(parse_int(val, 1) != 0 ? 1 : 0);
        else if (key == "always_on_top") state.always_on_top.set(parse_int(val, 0) != 0);
        else if (key == "settings_pivot_idx") state.settings_pivot_idx.set(std::clamp(parse_int(val, 0), 0, 2));
        else if (key == "window_width") state.window_width = static_cast<float>(std::clamp(parse_double(val, 1120.0), 600.0, 3840.0));
        else if (key == "window_height") state.window_height = static_cast<float>(std::clamp(parse_double(val, 720.0), 400.0, 2160.0));
        else if (key == "window_maximized") state.window_maximized = (parse_int(val, 0) != 0);
        else if (key.size() > 7 && key.substr(0, 7) == "recent_" && !val.empty()) {
            if (state.recent_files.size() < kMaxRecentFiles) {
                state.recent_files.emplace_back(val);
            }
        }
    }
    std::fclose(fp);
}

void save_settings_config(const SettingsState& state) {
    const std::string path = state.config_path.empty() ? default_settings_config_path() : state.config_path;
    std::FILE* fp = nullptr;
#if defined(_WIN32)
    const std::wstring wpath = utf8_to_wide(path);
    ensure_parent_dir_exists(wpath);
    fp = ::_wfopen(wpath.c_str(), L"wb");
#else
    fp = std::fopen(path.c_str(), "wb");
#endif
    if (!fp) return;

    const std::string font_family = state.system_fonts_loaded
        ? font_family_for_index(state, std::clamp(state.font_family_idx.get(), 0, static_cast<int>(state.system_fonts.size())))
        : state.active_font_family;

    std::fprintf(fp, "# KPhoto Settings\n");
    std::fprintf(fp, "theme_mode=%d\n", std::clamp(state.theme_mode.get(), 0, 2));
    std::fprintf(fp, "backdrop_idx=%d\n", std::clamp(state.backdrop_idx.get(), 0, 3));
    std::fprintf(fp, "ui_density=%d\n", std::clamp(state.ui_density.get(), 0, 2));
    std::fprintf(fp, "font_family=%s\n", font_family.c_str());
    std::fprintf(fp, "font_size=%.1f\n", std::clamp(state.font_size.get(), static_cast<double>(kMinFontSize), static_cast<double>(kMaxFontSize)));
    std::fprintf(fp, "font_weight_idx=%d\n", std::clamp(state.font_weight_idx.get(), 0, kFontWeightOptionCount - 1));
    std::fprintf(fp, "animation_mode=%d\n", std::clamp(state.animation_mode.get(), 0, 2));
    std::fprintf(fp, "pointer_reveal_enabled=%d\n", state.pointer_reveal_enabled.get() ? 1 : 0);
    std::fprintf(fp, "transparent_bg_idx=%d\n", std::clamp(state.transparent_bg_idx.get(), 0, 3));
    std::fprintf(fp, "wheel_behavior_idx=%d\n", std::clamp(state.wheel_behavior_idx.get(), 0, 1));
    std::fprintf(fp, "slideshow_interval_idx=%d\n", std::clamp(state.slideshow_interval_idx.get(), 0, 3));
    std::fprintf(fp, "upscale_small_images=%d\n", state.upscale_small_images.get() ? 1 : 0);
    std::fprintf(fp, "loop_navigation=%d\n", state.loop_navigation.get() ? 1 : 0);
    std::fprintf(fp, "filmstrip_mode_idx=%d\n", std::clamp(state.filmstrip_mode_idx.get(), 0, 2));
    std::fprintf(fp, "filmstrip_position_idx=%d\n", std::clamp(state.filmstrip_position_idx.get(), 0, 3));
    std::fprintf(fp, "folder_sort_by=%d\n", std::clamp(state.folder_sort_by.get(), 0, 2));
    std::fprintf(fp, "folder_sort_asc=%d\n", state.folder_sort_asc.get() != 0 ? 1 : 0);
    std::fprintf(fp, "always_on_top=%d\n", state.always_on_top.get() ? 1 : 0);
    std::fprintf(fp, "settings_pivot_idx=%d\n", std::clamp(state.settings_pivot_idx.get(), 0, 2));
    std::fprintf(fp, "window_width=%.0f\n", std::clamp(state.window_width, 600.0f, 3840.0f));
    std::fprintf(fp, "window_height=%.0f\n", std::clamp(state.window_height, 400.0f, 2160.0f));
    std::fprintf(fp, "window_maximized=%d\n", state.window_maximized ? 1 : 0);
    const size_t n_recent = std::min(state.recent_files.size(), kMaxRecentFiles);
    for (size_t i = 0; i < n_recent; ++i) {
        if (!state.recent_files[i].empty()) {
            std::fprintf(fp, "recent_%zu=%s\n", i, state.recent_files[i].c_str());
        }
    }
    std::fclose(fp);
}

namespace {
std::string normalize_recent_key(std::string_view p) {
    std::string out;
    out.reserve(p.size());
    for (char c : p) {
        if (c == '\\') c = '/';
#if defined(_WIN32)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
#endif
        out.push_back(c);
    }
    return out;
}
} // namespace

void add_recent_file(SettingsState& state, const std::string& path) {
    if (path.empty()) return;
    if (path.find('\n') != std::string::npos || path.find('\r') != std::string::npos) return;
    const std::string key = normalize_recent_key(path);
    auto& list = state.recent_files;
    list.erase(std::remove_if(list.begin(), list.end(), [&](const std::string& existing) {
        return normalize_recent_key(existing) == key;
    }), list.end());
    list.insert(list.begin(), path);
    if (list.size() > kMaxRecentFiles) {
        list.resize(kMaxRecentFiles);
    }
    save_settings_config(state);
}

void clear_recent_files(SettingsState& state) {
    state.recent_files.clear();
    save_settings_config(state);
}

} // namespace kphoto
