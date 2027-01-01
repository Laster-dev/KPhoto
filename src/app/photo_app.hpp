#pragma once

#include "app/folder_navigator.hpp"
#include "app/image_loader.hpp"
#include "app/settings_state.hpp"
#include "codec/codec_registry.hpp"
#include "kernetile.hpp"
#include "viewer/photo_canvas.hpp"
#include "viewer/photo_chrome.hpp"
#include "viewer/photo_filmstrip.hpp"

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace kphoto {

class PhotoApp {
public:
    PhotoApp() = default;
    ~PhotoApp();

    PhotoApp(const PhotoApp&) = delete;
    PhotoApp& operator=(const PhotoApp&) = delete;

    [[nodiscard]] int run(int argc, char** argv);

private:
    void sync_chrome();
    void update_zoom_readout(float zoom_pct);
    void update_filmstrip_visibility(bool force_rebuild = false);
    void set_filmstrip_revealed(bool revealed);
    void open_image_file(const std::string& path, bool rescan_folder);
    void trigger_open_dialog();
    void trigger_save_as_dialog();
    void paste_clipboard_image();
    void open_canvas_context_menu(ktui::PointF local_pos);
    void step_tiff_page(int delta);
    void delete_current_file();
    void apply_folder_sort();
    void update_anim_readout();
    void toggle_eyedropper();
    void toggle_crop_mode();
    void apply_active_crop();
    void trigger_rename_dialog();
    void close_info_dialog();
    void toggle_info_dialog(bool open);
    void close_shortcuts_dialog();
    void toggle_shortcuts_dialog();
    void set_fullscreen(bool on);
    void set_settings_page(bool open);
    void show_toast(const std::string& message);

    void on_image_decoded(uint64_t gen, const std::string& loaded_path, std::shared_ptr<DecodedImage> decoded);
    void on_folder_scanned(uint64_t gen, std::shared_ptr<FolderNavigator> scanned);

    void set_anim_active(bool active);
    void set_slideshow_active(bool active);
    void reset_slideshow_timer();
    [[nodiscard]] int slideshow_interval_ms() const noexcept;

    ChromeActions build_chrome_actions();
    void register_shortcuts();
    void build_window_content();
    void start_background_tickers();
    void stop_background_workers();

    ktui::Application m_app;
    std::shared_ptr<ktui::Window> m_win;

    SettingsState m_settings;
    CodecRegistry m_codecs;
    FolderNavigator m_navigator;
    ChromeSnapshot m_snap{};

    ktui::State<bool> m_show_top_bar{true};
    ktui::State<bool> m_show_bottom_bar{true};
    ktui::State<bool> m_show_viewer{true};
    ktui::State<bool> m_is_loading{false};
    ktui::State<bool> m_toast_visible{false};
    ktui::State<std::string> m_toast_text{};
    ktui::State<bool> m_in_settings_state{false};
    ktui::State<bool> m_filmstrip_revealed{false};
    ktui::State<bool> m_filmstrip_handle_visible{false};
    uint64_t m_info_dialog_overlay_id{0};
    uint64_t m_shortcuts_dialog_overlay_id{0};
    uint64_t m_rename_dialog_overlay_id{0};

    std::shared_ptr<RenderPhotoCanvas> m_canvas;
    std::unique_ptr<PhotoFilmstrip> m_filmstrip;
    std::shared_ptr<ktui::RenderDecoratedBox> m_viewer_host;
    std::shared_ptr<RenderPhotoTopBar> m_top_bar;
    std::shared_ptr<RenderPhotoBottomBar> m_bottom_bar;
    std::unique_ptr<AsyncImageLoader> m_loader;
    ktui::PopupHandle m_context_popup;
    std::string m_current_path;

    bool m_strip_built_once{false};
    bool m_strip_available{false};
    FilmstripMode m_strip_mode{FilmstripMode::AutoHide};
    FilmstripPosition m_strip_pos{FilmstripPosition::Bottom};
    bool m_hide_timer_active{false};
    std::chrono::steady_clock::time_point m_hide_deadline{};
    bool m_toast_timer_active{false};
    std::chrono::steady_clock::time_point m_toast_deadline{};

    // Animation ticker state (0% CPU for static images; exact frame-delay pacing for GIF/APNG/WebP)
    std::mutex m_anim_mtx;
    std::condition_variable m_anim_cv;
    bool m_anim_stop{false};
    bool m_anim_active{false};
    uint32_t m_anim_wait_ms{50};
    uint64_t m_anim_wake_seq{0};
    std::thread m_anim_thread;

    // Slideshow timer state (0% CPU when inactive)
    std::mutex m_slideshow_mtx;
    std::condition_variable m_slideshow_cv;
    bool m_slideshow_stop{false};
    bool m_slideshow_active{false};
    uint64_t m_slideshow_reset_seq{0};
    std::thread m_slideshow_thread;
};

} // namespace kphoto
