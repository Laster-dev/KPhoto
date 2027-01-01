#pragma once

#include "kernetile.hpp"

#include <functional>
#include <string>
#include <vector>

namespace kphoto {

inline constexpr float kBaseFontSize = 13.0f;
inline constexpr float kMinFontSize = 9.0f;
inline constexpr float kMaxFontSize = 28.0f;
inline constexpr const char* kSystemDefaultFontLabel = "系统默认 (Segoe UI)";

struct FontWeightOption {
    const char* label;
    int weight;
};

inline constexpr FontWeightOption kFontWeightOptions[] = {
    {"细体 (300)", 300},
    {"常规 (400)", 400},
    {"粗体 (700)", 700},
};
inline constexpr int kFontWeightOptionCount =
    static_cast<int>(sizeof(kFontWeightOptions) / sizeof(kFontWeightOptions[0]));

struct SettingsState {
    ktui::Application* app{nullptr};
    ktui::Window* window{nullptr};
    std::function<void()> on_chrome_sync;
    std::function<void()> on_viewer_settings_changed;
    std::function<void()> on_folder_sort_changed;

    std::string config_path;
    ktui::State<int> settings_pivot_idx{0};

    // Appearance & Performance
    ktui::State<int> theme_mode{0}; // 0=Follow system, 1=Light, 2=Dark
    ktui::State<bool> is_dark{true};
    ktui::State<int> backdrop_idx{0}; // 0=Mica, 1=MicaAlt, 2=Acrylic, 3=Solid
    ktui::State<int> ui_density{1};   // 0=Compact, 1=Normal, 2=Comfortable

    std::vector<std::string> system_fonts;
    bool system_fonts_loaded{false};
    std::string active_font_family;
    ktui::State<int> font_family_idx{0};
    ktui::State<double> font_size{static_cast<double>(kBaseFontSize)};
    ktui::State<int> font_weight_idx{1}; // Regular (400)

    ktui::State<int> animation_mode{0}; // 0=Follow system, 1=On, 2=Off
    ktui::State<bool> pointer_reveal_enabled{true};

    // Viewer & Behavior
    ktui::State<int> transparent_bg_idx{0}; // 0=Checkerboard, 1=SolidDark, 2=SolidLight, 3=Transparent
    ktui::State<int> wheel_behavior_idx{0}; // 0=Zoom, 1=Navigate
    ktui::State<int> slideshow_interval_idx{1}; // 0=2s, 1=3s, 2=5s, 3=10s
    ktui::State<bool> upscale_small_images{false};
    ktui::State<bool> loop_navigation{true};
    ktui::State<int> filmstrip_mode_idx{0}; // 0=AutoHide (Floating), 1=Docked, 2=Hidden
    ktui::State<int> filmstrip_position_idx{0}; // 0=Bottom, 1=Top, 2=Left, 3=Right
    int last_active_filmstrip_mode{0}; // remembers AutoHide vs Docked when toggling with T
    ktui::State<int> folder_sort_by{0}; // 0=Name, 1=ModifiedTime, 2=FileSize
    ktui::State<int> folder_sort_asc{1}; // 1=Ascending, 0=Descending
    ktui::State<bool> always_on_top{false};

    // Remembered window geometry & recent file history
    float window_width{1120.0f};
    float window_height{720.0f};
    bool window_maximized{false};
    std::vector<std::string> recent_files;
    ktui::State<std::string> file_assoc_status_text{};
};

inline constexpr size_t kMaxRecentFiles = 12;

[[nodiscard]] std::string default_settings_config_path();
void ensure_system_fonts(SettingsState& state);
[[nodiscard]] int font_family_index_for(SettingsState& state, const std::string& family);
[[nodiscard]] std::string font_family_for_index(const SettingsState& state, int idx);

void apply_theme_mode(SettingsState& state, int mode);
void apply_backdrop(SettingsState& state, int backdrop_idx);
void apply_ui_density(SettingsState& state, int density) noexcept;
void apply_font_family(SettingsState& state, int idx);
void apply_font_size(SettingsState& state, double size);
void apply_font_weight(SettingsState& state, int idx);
void apply_motion_settings(int animation_mode, bool pointer_reveal_enabled) noexcept;
void apply_all_settings(SettingsState& state);
void reset_default_settings(SettingsState& state);

void load_settings_config(SettingsState& state);
void save_settings_config(const SettingsState& state);
void add_recent_file(SettingsState& state, const std::string& path);
void clear_recent_files(SettingsState& state);

} // namespace kphoto
