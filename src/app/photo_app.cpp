#include "app/photo_app.hpp"

#include "app/platform_utils.hpp"
#include "app/settings_page.hpp"
#include "codec/image_encoder.hpp"
#include "viewer/info_dialog.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace kphoto {

namespace {

std::string extract_file_name(const std::string& p) {
    const size_t pos = p.find_last_of("\\/");
    return (pos == std::string::npos) ? p : p.substr(pos + 1);
}

} // namespace

PhotoApp::~PhotoApp() {
    stop_background_workers();
}

void PhotoApp::sync_chrome() {
    if (m_top_bar) m_top_bar->update(m_snap);
    if (m_bottom_bar) m_bottom_bar->update(m_snap);
    if (m_win) m_win->request_redraw();
}

void PhotoApp::update_zoom_readout(float zoom_pct) {
    char zbuf[24];
    std::snprintf(zbuf, sizeof(zbuf), "%.0f%%", std::round(zoom_pct));
    m_snap.zoom_text = zbuf;
    sync_chrome();
}

void PhotoApp::set_filmstrip_revealed(bool revealed) {
    if (!m_strip_available || m_strip_mode != FilmstripMode::AutoHide) revealed = false;
    if (m_filmstrip_revealed.get() == revealed) return;
    m_filmstrip_revealed.set(revealed);
    m_filmstrip_handle_visible.set(!revealed);
    if (m_filmstrip && revealed) {
        m_filmstrip->set_decoding_enabled(true);
    }
    if (m_win) m_win->request_redraw();
}

void PhotoApp::update_filmstrip_visibility(bool force_rebuild) {
    const auto mode = static_cast<FilmstripMode>(std::clamp(m_settings.filmstrip_mode_idx.get(), 0, 2));
    if (mode != FilmstripMode::Hidden) {
        m_settings.last_active_filmstrip_mode = static_cast<int>(mode);
    }
    m_snap.filmstrip_open = (mode != FilmstripMode::Hidden);
    const bool available = !m_snap.in_settings && !m_snap.is_fullscreen && m_navigator.count() > 1;
    const auto pos = static_cast<FilmstripPosition>(std::clamp(m_settings.filmstrip_position_idx.get(), 0, 3));

    const bool changed = !m_strip_built_once || force_rebuild ||
        m_strip_available != available || m_strip_mode != mode || m_strip_pos != pos;
    if (!changed || !m_viewer_host || !m_filmstrip) return;

    m_strip_built_once = true;
    m_strip_available = available;
    m_strip_mode = mode;
    m_strip_pos = pos;
    m_hide_timer_active = false;
    m_filmstrip_revealed.set(false);
    m_filmstrip_handle_visible.set(available && mode == FilmstripMode::AutoHide);
    m_filmstrip->set_decoding_enabled(available && mode == FilmstripMode::Docked);

    // Detach old viewer subtree and explicitly unlink shared m_canvas before re-parenting
    // (prevents old parent keeping a dangling child pointer if still held briefly by hover/overlay refs)
    m_viewer_host->set_child_box(nullptr);
    if (m_canvas && m_canvas->parent()) {
        m_canvas->parent()->remove_child(m_canvas.get());
    }
    ktui::WidgetPtr viewer_w = m_filmstrip->build_viewer_widget(
        std::make_shared<PhotoCanvasWidget>(m_canvas),
        available,
        mode,
        pos,
        m_filmstrip_revealed,
        m_filmstrip_handle_visible);
    if (viewer_w) {
        m_viewer_host->set_child_box(viewer_w->create_render_node());
    }
    m_viewer_host->mark_needs_layout();
    m_viewer_host->mark_needs_paint();
    if (m_win) m_win->request_redraw();
}

void PhotoApp::set_anim_active(bool active) {
    uint32_t wait_ms = 50u;
    if (active) {
        if (m_hide_timer_active) {
            wait_ms = 32u;
        } else if (m_canvas && m_canvas->needs_animation_tick()) {
            wait_ms = m_canvas->ms_until_next_anim_frame();
        } else if (m_toast_timer_active) {
            wait_ms = 120u;
        }
    }
    {
        std::lock_guard<std::mutex> lk(m_anim_mtx);
        if (m_anim_active == active && (!active || m_anim_wait_ms == wait_ms)) return;
        m_anim_active = active;
        m_anim_wait_ms = wait_ms;
        ++m_anim_wake_seq;
    }
    m_anim_cv.notify_one();
}

void PhotoApp::show_toast(const std::string& message) {
    if (message.empty()) return;
    m_toast_text.set(message);
    m_toast_visible.set(true);
    m_toast_timer_active = true;
    m_toast_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1600);
    set_anim_active(true);
    if (m_win) m_win->request_redraw();
}

int PhotoApp::slideshow_interval_ms() const noexcept {
    static constexpr int kIntervalsMs[4] = {2000, 3000, 5000, 10000};
    const int idx = std::clamp(m_settings.slideshow_interval_idx.get(), 0, 3);
    return kIntervalsMs[idx];
}

void PhotoApp::set_slideshow_active(bool active) {
    if (active && m_navigator.count() <= 1) active = false;
    {
        std::lock_guard<std::mutex> lk(m_slideshow_mtx);
        m_slideshow_active = active;
        ++m_slideshow_reset_seq;
    }
    m_slideshow_cv.notify_all();
    if (m_snap.slideshow_active != active) {
        m_snap.slideshow_active = active;
        sync_chrome();
    }
}

void PhotoApp::reset_slideshow_timer() {
    std::lock_guard<std::mutex> lk(m_slideshow_mtx);
    if (!m_slideshow_active) return;
    ++m_slideshow_reset_seq;
    m_slideshow_cv.notify_all();
}

void PhotoApp::open_image_file(const std::string& path, bool rescan_folder) {
    if (path.empty() || !m_loader) return;
    if (rescan_folder) {
        set_slideshow_active(false);
    } else {
        reset_slideshow_timer();
    }
    const std::string fname = extract_file_name(path);
    m_snap.file_name = fname.empty() ? "KPhoto" : fname;
    m_is_loading.set(true);
    if (!m_canvas->image()) {
        m_canvas->set_loading(true);
    }
    sync_chrome();
    m_loader->request_load(
        path,
        rescan_folder,
        m_settings.loop_navigation.get(),
        static_cast<FolderSortBy>(std::clamp(m_settings.folder_sort_by.get(), 0, 2)),
        m_settings.folder_sort_asc.get() != 0,
        rescan_folder ? std::string{} : m_navigator.peek(1),
        rescan_folder ? std::string{} : m_navigator.peek(-1));
}

void PhotoApp::on_image_decoded(uint64_t gen,
                                const std::string& loaded_path,
                                std::shared_ptr<DecodedImage> decoded) {
    if (!m_loader || gen != m_loader->current_generation()) return;
    m_is_loading.set(false);
    m_current_path = loaded_path;
    m_canvas->set_image(decoded);

    const bool ok = decoded->ok();
    m_snap.has_image = ok;
    m_snap.can_navigate = (m_navigator.count() > 1);
    m_snap.can_rotate = (ok && !decoded->is_svg);
    m_snap.file_name = decoded->file_name.empty() ? "KPhoto" : decoded->file_name;
    if (ok) {
        char dbuf[48];
        std::snprintf(dbuf, sizeof(dbuf), "%u × %u", decoded->original_width, decoded->original_height);
        m_snap.dimensions_text = dbuf;
        m_snap.is_multipage = decoded->is_multipage();
        if (m_snap.is_multipage) {
            m_snap.page_text = "第 " + std::to_string(decoded->current_page + 1) + " / " +
                               std::to_string(decoded->page_count()) + " 页";
        } else {
            m_snap.page_text.clear();
        }
        m_snap.is_animated = decoded->is_animated();
        m_snap.anim_paused = false;
        m_snap.crop_active = false;
        if (m_snap.eyedropper_active && decoded->is_svg) {
            m_canvas->set_eyedropper_active(false);
            m_snap.eyedropper_active = false;
            m_snap.eyedropper_text.clear();
        }
        update_anim_readout();
        add_recent_file(m_settings, loaded_path);
        m_snap.recent_files = m_settings.recent_files;
        if (!decoded->is_svg && decoded->buffer && decoded->buffer->valid() && m_filmstrip) {
            m_filmstrip->seed_thumbnail(loaded_path, *decoded->buffer);
        }
    } else {
        m_snap.dimensions_text.clear();
        m_snap.is_multipage = false;
        m_snap.page_text.clear();
        m_snap.is_animated = false;
        m_snap.anim_paused = false;
        m_snap.anim_text.clear();
        m_snap.crop_active = false;
    }
    if (m_navigator.count() > 1) {
        m_snap.index_text = std::to_string(m_navigator.current_index() + 1) + " / " +
                            std::to_string(m_navigator.count());
        if (m_filmstrip) m_filmstrip->set_current_index(m_navigator.current_index());
    } else {
        m_snap.index_text.clear();
    }
    update_filmstrip_visibility();
    set_anim_active((ok && decoded->is_animated()) || m_hide_timer_active);
    update_zoom_readout(m_canvas->current_zoom_percent());
}

void PhotoApp::on_folder_scanned(uint64_t gen, std::shared_ptr<FolderNavigator> scanned) {
    if (!m_loader || gen != m_loader->current_generation() || !scanned) return;
    m_navigator = std::move(*scanned);
    m_navigator.set_loop_navigation(m_settings.loop_navigation.get());
    m_snap.can_navigate = (m_navigator.count() > 1);
    if (m_navigator.count() > 1) {
        m_snap.index_text = std::to_string(m_navigator.current_index() + 1) + " / " +
                            std::to_string(m_navigator.count());
    } else {
        m_snap.index_text.clear();
    }
    const bool list_changed = m_filmstrip && m_filmstrip->set_items(m_navigator.files(), m_navigator.current_index());
    update_filmstrip_visibility(list_changed);
    sync_chrome();
}

void PhotoApp::trigger_open_dialog() {
    ktui::FileDialogOptions opt{};
    opt.kind = ktui::FileDialogKind::OpenFile;
    opt.title = "打开图像 - KPhoto";
    opt.filters = CodecRegistry::file_dialog_filters();
    ktui::FileDialog::open_file(opt, [this](const ktui::FileDialogResult& res) {
        if (res.accepted && !res.paths.empty()) {
            open_image_file(res.first_path(), true);
        }
    });
}

void PhotoApp::trigger_save_as_dialog() {
    const auto img = m_canvas->image();
    if (!img || !img->ok() || img->is_svg || !img->buffer || !img->buffer->valid()) return;

    ktui::FileDialogOptions opt{};
    opt.kind = ktui::FileDialogKind::SaveFile;
    opt.title = "另存为 - KPhoto";
    opt.filters = {
        {"PNG 图像", "*.png"},
        {"JPEG 图像", "*.jpg;*.jpeg"},
        {"BMP 位图", "*.bmp"},
    };
    if (!m_current_path.empty()) {
        const size_t sep = m_current_path.find_last_of("\\/");
        if (sep != std::string::npos) {
            opt.default_dir = m_current_path.substr(0, sep);
        }
        std::string stem = (sep == std::string::npos) ? m_current_path : m_current_path.substr(sep + 1);
        const size_t dot = stem.find_last_of('.');
        if (dot != std::string::npos && dot > 0) {
            stem = stem.substr(0, dot);
        }
        opt.default_name = stem + ".png";
    } else {
        opt.default_name = "image.png";
    }

    ktui::FileDialog::save_file(opt, [this, img](const ktui::FileDialogResult& res) {
        if (!res.accepted || res.paths.empty()) return;
        std::string err;
        if (save_image_to_file(*img->buffer, res.first_path(), &err)) {
            show_toast("已保存至 " + extract_file_name(res.first_path()));
        } else {
            show_toast(err.empty() ? "保存失败" : ("保存失败：" + err));
        }
    });
}

void PhotoApp::paste_clipboard_image() {
    auto decoded = paste_image_from_clipboard(m_codecs);
    if (!decoded || !decoded->ok()) return;

    set_slideshow_active(false);
    m_is_loading.set(false);
    if (m_loader) m_loader->clear_preload_cache();
    m_navigator = FolderNavigator{};
    m_navigator.set_loop_navigation(m_settings.loop_navigation.get());
    m_current_path.clear();
    m_canvas->set_image(decoded);

    m_snap.has_image = true;
    m_snap.can_navigate = false;
    m_snap.can_rotate = !decoded->is_svg;
    m_snap.is_multipage = false;
    m_snap.is_animated = decoded->is_animated();
    m_snap.anim_paused = false;
    m_snap.crop_active = false;
    m_snap.file_name = decoded->file_name;
    char dbuf[48];
    std::snprintf(dbuf, sizeof(dbuf), "%u × %u", decoded->original_width, decoded->original_height);
    m_snap.dimensions_text = dbuf;
    m_snap.index_text.clear();
    m_snap.page_text.clear();
    update_anim_readout();
    const bool list_changed = m_filmstrip && m_filmstrip->set_items({}, -1);
    update_filmstrip_visibility(list_changed);
    set_anim_active(false);
    update_zoom_readout(m_canvas->current_zoom_percent());
}

void PhotoApp::open_canvas_context_menu(ktui::PointF local_pos) {
    if (!m_win || !m_canvas || m_snap.in_settings) return;

    const bool has_img = m_snap.has_image;
    const bool has_file = has_img && !m_current_path.empty();
    const bool can_rot = m_snap.can_rotate;

    std::vector<ktui::MenuFlyoutItem> items;
    items.push_back(ktui::MenuFlyoutItem("复制图像")
        .svg(icons::kPathCopy)
        .shortcut("Ctrl+C")
        .disabled(!can_rot)
        .on_click([this]() { (void)copy_image_to_clipboard(m_canvas->image().get()); }));
    items.push_back(ktui::MenuFlyoutItem("粘贴图像")
        .shortcut("Ctrl+V")
        .on_click([this]() { paste_clipboard_image(); }));
    items.push_back(ktui::MenuFlyoutItem("另存为...")
        .shortcut("Ctrl+S")
        .disabled(!can_rot)
        .on_click([this]() { trigger_save_as_dialog(); }));
    items.push_back(ktui::MenuFlyoutItem::separator());
    items.push_back(ktui::MenuFlyoutItem("顺时针旋转")
        .shortcut("Ctrl+R")
        .disabled(!can_rot)
        .on_click([this]() {
            m_canvas->rotate_90(true);
            if (m_canvas->image() && m_canvas->image()->ok()) {
                char dbuf[48];
                std::snprintf(dbuf, sizeof(dbuf), "%u × %u",
                              m_canvas->image()->original_width, m_canvas->image()->original_height);
                m_snap.dimensions_text = dbuf;
                sync_chrome();
            }
        }));
    items.push_back(ktui::MenuFlyoutItem("逆时针旋转")
        .shortcut("Ctrl+L")
        .disabled(!can_rot)
        .on_click([this]() {
            m_canvas->rotate_90(false);
            if (m_canvas->image() && m_canvas->image()->ok()) {
                char dbuf[48];
                std::snprintf(dbuf, sizeof(dbuf), "%u × %u",
                              m_canvas->image()->original_width, m_canvas->image()->original_height);
                m_snap.dimensions_text = dbuf;
                sync_chrome();
            }
        }));
    items.push_back(ktui::MenuFlyoutItem("水平翻转")
        .shortcut("H")
        .disabled(!can_rot)
        .on_click([this]() { m_canvas->flip(true); m_win->request_redraw(); }));
    items.push_back(ktui::MenuFlyoutItem("垂直翻转")
        .shortcut("V")
        .disabled(!can_rot)
        .on_click([this]() { m_canvas->flip(false); m_win->request_redraw(); }));
    items.push_back(ktui::MenuFlyoutItem(m_snap.eyedropper_active ? "✓ 像素吸管" : "像素吸管")
        .shortcut("K")
        .disabled(!can_rot)
        .on_click([this]() { toggle_eyedropper(); }));
    items.push_back(ktui::MenuFlyoutItem(m_snap.crop_active ? "退出裁剪" : "框选裁剪")
        .shortcut("X")
        .disabled(!can_rot)
        .on_click([this]() { toggle_crop_mode(); }));
    if (m_snap.crop_active) {
        items.push_back(ktui::MenuFlyoutItem("应用裁剪")
            .shortcut("Enter")
            .on_click([this]() { apply_active_crop(); }));
    }
    items.push_back(ktui::MenuFlyoutItem::separator());
    items.push_back(ktui::MenuFlyoutItem("适应窗口")
        .shortcut("0")
        .disabled(!has_img)
        .on_click([this]() { m_canvas->zoom_fit(); }));
    items.push_back(ktui::MenuFlyoutItem("实际大小 (1:1)")
        .shortcut("1")
        .disabled(!has_img)
        .on_click([this]() { m_canvas->zoom_set_percent(100.0f); }));
    items.push_back(ktui::MenuFlyoutItem::separator());
    items.push_back(ktui::MenuFlyoutItem("图片信息")
        .shortcut("I")
        .disabled(!has_img)
        .on_click([this]() { toggle_info_dialog(true); }));
    items.push_back(ktui::MenuFlyoutItem("设为桌面壁纸")
        .disabled(!can_rot)
        .on_click([this]() { (void)set_desktop_wallpaper(m_canvas->image().get(), m_current_path); }));
    items.push_back(ktui::MenuFlyoutItem("在资源管理器中显示")
        .svg(icons::kPathExplorer)
        .shortcut("Ctrl+Shift+E")
        .disabled(!has_file)
        .on_click([this]() { reveal_file_in_os(m_current_path); }));
    items.push_back(ktui::MenuFlyoutItem("重命名...")
        .shortcut("F2")
        .disabled(!has_file)
        .on_click([this]() { trigger_rename_dialog(); }));
    items.push_back(ktui::MenuFlyoutItem("移至回收站")
        .shortcut("Delete")
        .disabled(!has_file)
        .on_click([this]() { delete_current_file(); }));

    ktui::Vec2 g = m_canvas->global_offset();
    g.y += m_win->window_origin_y_for_node(m_canvas.get());
    ktui::Vec2 anchor{g.x + local_pos.x, g.y + local_pos.y};
    m_context_popup.close();
    const uint64_t oid = ktui::MenuFlyout::show_at(items, anchor, nullptr);
    m_context_popup.attach_external(m_win.get(), oid);
}

void PhotoApp::step_tiff_page(int delta) {
    if (!m_canvas->step_page(delta)) return;
    if (m_canvas->image() && m_canvas->image()->ok()) {
        char dbuf[48];
        std::snprintf(dbuf, sizeof(dbuf), "%u × %u",
                      m_canvas->image()->original_width, m_canvas->image()->original_height);
        m_snap.dimensions_text = dbuf;
        m_snap.page_text = "第 " + std::to_string(m_canvas->image()->current_page + 1) + " / " +
                           std::to_string(m_canvas->image()->page_count()) + " 页";
        sync_chrome();
    }
}

void PhotoApp::delete_current_file() {
    if (m_current_path.empty()) return;
    if (!move_file_to_recycle_bin(m_current_path)) return;
    if (m_loader) m_loader->clear_preload_cache();
    const std::string next = m_navigator.remove_current();
    const bool list_changed = m_filmstrip && m_filmstrip->set_items(m_navigator.files(), m_navigator.current_index());
    update_filmstrip_visibility(list_changed);
    if (!next.empty()) {
        if (m_navigator.count() <= 1) set_slideshow_active(false);
        open_image_file(next, false);
    } else {
        set_slideshow_active(false);
        m_current_path.clear();
        m_canvas->set_image(nullptr);
        set_anim_active(false);
        m_snap.has_image = false;
        m_snap.can_navigate = false;
        m_snap.can_rotate = false;
        m_snap.is_multipage = false;
        m_snap.is_animated = false;
        m_snap.anim_paused = false;
        m_snap.anim_text.clear();
        m_snap.crop_active = false;
        m_snap.eyedropper_active = false;
        m_snap.eyedropper_text.clear();
        m_snap.file_name = "KPhoto";
        m_snap.dimensions_text.clear();
        m_snap.index_text.clear();
        m_snap.page_text.clear();
        m_snap.zoom_text = "100%";
        sync_chrome();
    }
}

void PhotoApp::apply_folder_sort() {
    const int by_idx = std::clamp(m_settings.folder_sort_by.get(), 0, 2);
    const bool asc = (m_settings.folder_sort_asc.get() != 0);
    m_snap.sort_by = by_idx;
    m_snap.sort_asc = asc;
    m_navigator.set_sort(static_cast<FolderSortBy>(by_idx), asc);
    if (m_loader) m_loader->clear_preload_cache();
    if (m_navigator.count() > 1) {
        m_snap.index_text = std::to_string(m_navigator.current_index() + 1) + " / " +
                            std::to_string(m_navigator.count());
    } else {
        m_snap.index_text.clear();
    }
    const bool list_changed = m_filmstrip && m_filmstrip->set_items(m_navigator.files(), m_navigator.current_index());
    update_filmstrip_visibility(list_changed);
    sync_chrome();
}

void PhotoApp::update_anim_readout() {
    if (!m_canvas || !m_snap.is_animated) {
        m_snap.anim_text.clear();
        return;
    }
    const size_t total = m_canvas->total_anim_frames();
    const size_t cur = m_canvas->current_anim_frame() + 1;
    const float spd = m_canvas->anim_speed();
    m_snap.anim_paused = m_canvas->is_anim_paused();
    char buf[48];
    if (std::abs(spd - 0.5f) < 0.05f) {
        std::snprintf(buf, sizeof(buf), "帧 %zu/%zu · 0.5x", cur, total);
    } else {
        std::snprintf(buf, sizeof(buf), "帧 %zu/%zu · %.0fx", cur, total, spd);
    }
    m_snap.anim_text = buf;
}

void PhotoApp::toggle_eyedropper() {
    if (!m_canvas || !m_snap.can_rotate) return;
    const bool next = !m_canvas->is_eyedropper_active();
    m_canvas->set_eyedropper_active(next);
    m_snap.eyedropper_active = m_canvas->is_eyedropper_active();
    m_snap.crop_active = m_canvas->is_crop_mode();
    m_snap.eyedropper_text = m_snap.eyedropper_active ? "吸管已开启 — 悬停取色，单击复制" : std::string{};
    sync_chrome();
}

void PhotoApp::toggle_crop_mode() {
    if (!m_canvas || !m_snap.can_rotate) return;
    const bool next = !m_canvas->is_crop_mode();
    m_canvas->set_crop_mode(next);
    m_snap.crop_active = m_canvas->is_crop_mode();
    m_snap.crop_aspect = m_canvas->crop_aspect();
    m_snap.eyedropper_active = m_canvas->is_eyedropper_active();
    if (!m_snap.eyedropper_active) m_snap.eyedropper_text.clear();
    sync_chrome();
}

void PhotoApp::apply_active_crop() {
    if (!m_canvas || !m_canvas->is_crop_mode()) return;
    if (m_canvas->apply_crop() && m_canvas->image() && m_canvas->image()->ok()) {
        char dbuf[48];
        std::snprintf(dbuf, sizeof(dbuf), "%u × %u",
                      m_canvas->image()->original_width, m_canvas->image()->original_height);
        m_snap.dimensions_text = dbuf;
        m_snap.crop_active = false;
        sync_chrome();
        show_toast("已裁剪为 " + std::string(dbuf) + "（Ctrl+S 另存为）");
    }
}

void PhotoApp::trigger_rename_dialog() {
    if (m_current_path.empty() || !m_win || m_rename_dialog_overlay_id != 0) return;

    const size_t sep = m_current_path.find_last_of("\\/");
    const std::string dir = (sep == std::string::npos) ? std::string{} : m_current_path.substr(0, sep + 1);
    const std::string cur_name = (sep == std::string::npos) ? m_current_path : m_current_path.substr(sep + 1);
    auto input_name = std::make_shared<std::string>(cur_name);

    ktui::WidgetPtr content = ktui::VStack {
        ktui::Text("请输入新的文件名（保留扩展名）：")
            .font_size(12.5f)
            .role(ktui::TextRole::Secondary),
        ktui::TextBox(cur_name)
            .placeholder("新文件名")
            .show_clear_button(true)
            .on_change([input_name](const std::string& v) { *input_name = v; })
    }
    .align_items(ktui::AlignItems::Stretch)
    .spacing(10.0f);

    m_rename_dialog_overlay_id = ktui::ContentDialog("重命名文件")
        .child(std::move(content))
        .primary_button("确定")
        .close_button("取消")
        .width(420.0f)
        .dismiss_on_outside_click(true)
        .on_result([this, dir, cur_name, input_name](ktui::ContentDialogResult res) {
            m_rename_dialog_overlay_id = 0;
            if (res != ktui::ContentDialogResult::Primary) return;
            std::string next_name = *input_name;
            while (!next_name.empty() && (next_name.front() == ' ' || next_name.front() == '\t')) next_name.erase(next_name.begin());
            while (!next_name.empty() && (next_name.back() == ' ' || next_name.back() == '\t')) next_name.pop_back();
            if (next_name.empty() || next_name == cur_name) return;
            if (next_name.find('\\') != std::string::npos || next_name.find('/') != std::string::npos) {
                show_toast("文件名不能包含路径分隔符");
                return;
            }

            const std::string new_path = dir + next_name;
            if (!rename_file_utf8(m_current_path, new_path)) {
                show_toast("重命名失败（目标已存在或无权限）");
                return;
            }

            ktui::Application::post_task_if_alive([this, new_path, next_name]() {
                m_current_path = new_path;
                m_navigator.rename_current(new_path);
                if (m_loader) m_loader->clear_preload_cache();
                if (m_canvas && m_canvas->image()) {
                    m_canvas->image()->file_path = new_path;
                    m_canvas->image()->file_name = next_name;
                }
                m_snap.file_name = next_name;
                if (m_navigator.count() > 1) {
                    m_snap.index_text = std::to_string(m_navigator.current_index() + 1) + " / " +
                                        std::to_string(m_navigator.count());
                }
                add_recent_file(m_settings, new_path);
                m_snap.recent_files = m_settings.recent_files;
                const bool list_changed = m_filmstrip && m_filmstrip->set_items(m_navigator.files(), m_navigator.current_index());
                update_filmstrip_visibility(list_changed);
                sync_chrome();
                show_toast("已重命名为 " + next_name);
            });
        })
        .show(m_win.get());
}

void PhotoApp::close_shortcuts_dialog() {
    if (m_shortcuts_dialog_overlay_id != 0 && m_win) {
        m_win->hide_overlay(m_shortcuts_dialog_overlay_id);
        m_shortcuts_dialog_overlay_id = 0;
    }
}

void PhotoApp::toggle_shortcuts_dialog() {
    if (!m_win) return;
    if (m_shortcuts_dialog_overlay_id != 0) {
        close_shortcuts_dialog();
        return;
    }
    m_shortcuts_dialog_overlay_id = ktui::ContentDialog("快捷键一览")
        .child(build_shortcuts_dialog_content())
        .close_button("关闭")
        .width(460.0f)
        .dismiss_on_outside_click(true)
        .on_result([this](ktui::ContentDialogResult) {
            m_shortcuts_dialog_overlay_id = 0;
        })
        .show(m_win.get());
}

void PhotoApp::close_info_dialog() {
    if (m_info_dialog_overlay_id != 0 && m_win) {
        m_win->hide_overlay(m_info_dialog_overlay_id);
        m_info_dialog_overlay_id = 0;
    }
    if (m_snap.info_open) {
        m_snap.info_open = false;
        sync_chrome();
    }
}

void PhotoApp::toggle_info_dialog(bool on) {
    if (!on || m_info_dialog_overlay_id != 0) {
        close_info_dialog();
        return;
    }
    m_snap.info_open = true;
    sync_chrome();

    auto img_ptr = m_canvas->image();
    const std::string info_copy_text = format_image_info_text(img_ptr.get(), m_current_path);

    auto dlg = ktui::ContentDialog("图片信息")
        .child(build_info_dialog_content(img_ptr.get(), m_current_path))
        .close_button("关闭")
        .width(440.0f)
        .dismiss_on_outside_click(true)
        .on_result([this, info_copy_text](ktui::ContentDialogResult res) {
            if (res == ktui::ContentDialogResult::Primary && !info_copy_text.empty()) {
                ktui::Clipboard::set_text(info_copy_text);
            }
            m_info_dialog_overlay_id = 0;
            m_snap.info_open = false;
            sync_chrome();
        });
    if (!info_copy_text.empty()) {
        dlg.primary_button("复制信息");
    }
    m_info_dialog_overlay_id = dlg.show(m_win.get());
    if (m_info_dialog_overlay_id == 0) {
        m_snap.info_open = false;
        sync_chrome();
    }
}

void PhotoApp::set_fullscreen(bool on) {
    if (!m_win) return;
    m_win->set_fullscreen(on);
    const bool fs = m_win->is_fullscreen();
    m_snap.is_fullscreen = fs;
    m_win->set_show_titlebar(!fs);
    m_show_top_bar.set(!fs);
    m_show_bottom_bar.set(!fs);
    update_filmstrip_visibility();
    if (fs) close_info_dialog();
    m_canvas->set_fullscreen_mode(fs);
    sync_chrome();
}

void PhotoApp::set_settings_page(bool open) {
    if (m_snap.in_settings == open) return;
    if (open) {
        set_slideshow_active(false);
        m_is_loading.set(false);
        close_info_dialog();
    }
    if (open && m_win && m_win->is_fullscreen()) {
        m_win->set_fullscreen(false);
        m_win->set_show_titlebar(true);
        m_canvas->set_fullscreen_mode(false);
        m_snap.is_fullscreen = false;
    }
    m_snap.in_settings = open;
    m_in_settings_state.set(open);
    m_show_viewer.set(!open);
    m_show_top_bar.set(true);
    m_show_bottom_bar.set(!open);
    update_filmstrip_visibility();
    sync_chrome();
}

ChromeActions PhotoApp::build_chrome_actions() {
    ChromeActions a;
    a.on_open = [this]() { trigger_open_dialog(); };
    a.on_open_recent = [this](const std::string& path) { open_image_file(path, true); };
    a.on_clear_recent = [this]() {
        clear_recent_files(m_settings);
        m_snap.recent_files.clear();
        sync_chrome();
    };
    a.on_toggle_filmstrip = [this](bool on) {
        const int next_mode = on ? std::clamp(m_settings.last_active_filmstrip_mode, 0, 1) : 2;
        m_settings.filmstrip_mode_idx.set(next_mode);
        save_settings_config(m_settings);
        update_filmstrip_visibility();
        sync_chrome();
    };
    a.on_prev = [this]() {
        if (m_navigator.has_prev()) open_image_file(m_navigator.step(-1), false);
    };
    a.on_next = [this]() {
        if (m_navigator.has_next()) open_image_file(m_navigator.step(1), false);
    };
    a.on_prev_page = [this]() { step_tiff_page(-1); };
    a.on_next_page = [this]() { step_tiff_page(1); };
    a.on_zoom_out = [this]() { m_canvas->zoom_out(); };
    a.on_zoom_in = [this]() { m_canvas->zoom_in(); };
    a.on_zoom_fit = [this]() { m_canvas->zoom_fit(); };
    a.on_zoom_set_percent = [this](float pct) { m_canvas->zoom_set_percent(pct); };
    a.on_rotate_left = [this]() {
        m_canvas->rotate_90(false);
        if (m_canvas->image() && m_canvas->image()->ok()) {
            char dbuf[48];
            std::snprintf(dbuf, sizeof(dbuf), "%u × %u",
                          m_canvas->image()->original_width, m_canvas->image()->original_height);
            m_snap.dimensions_text = dbuf;
            sync_chrome();
        }
    };
    a.on_rotate_right = [this]() {
        m_canvas->rotate_90(true);
        if (m_canvas->image() && m_canvas->image()->ok()) {
            char dbuf[48];
            std::snprintf(dbuf, sizeof(dbuf), "%u × %u",
                          m_canvas->image()->original_width, m_canvas->image()->original_height);
            m_snap.dimensions_text = dbuf;
            sync_chrome();
        }
    };
    a.on_flip_horizontal = [this]() {
        m_canvas->flip(true);
        if (m_win) m_win->request_redraw();
    };
    a.on_flip_vertical = [this]() {
        m_canvas->flip(false);
        if (m_win) m_win->request_redraw();
    };
    a.on_toggle_slideshow = [this]() { set_slideshow_active(!m_snap.slideshow_active); };
    a.on_save_as = [this]() { trigger_save_as_dialog(); };
    a.on_copy_image = [this]() {
        if (copy_image_to_clipboard(m_canvas->image().get())) {
            show_toast("已复制图像到剪贴板");
        }
    };
    a.on_paste_image = [this]() { paste_clipboard_image(); };
    a.on_set_wallpaper = [this]() {
        if (set_desktop_wallpaper(m_canvas->image().get(), m_current_path)) {
            show_toast("已设为桌面壁纸");
        } else {
            show_toast("设置桌面壁纸失败");
        }
    };
    a.on_rename_file = [this]() { trigger_rename_dialog(); };
    a.on_delete_file = [this]() { delete_current_file(); };
    a.on_set_sort = [this](int by, bool asc) {
        m_settings.folder_sort_by.set(std::clamp(by, 0, 2));
        m_settings.folder_sort_asc.set(asc ? 1 : 0);
        save_settings_config(m_settings);
        apply_folder_sort();
    };
    a.on_toggle_eyedropper = [this]() { toggle_eyedropper(); };
    a.on_toggle_crop = [this]() { toggle_crop_mode(); };
    a.on_set_crop_aspect = [this](float aspect) {
        m_canvas->set_crop_aspect(aspect);
        m_snap.crop_aspect = m_canvas->crop_aspect();
        sync_chrome();
    };
    a.on_apply_crop = [this]() { apply_active_crop(); };
    a.on_toggle_anim_play = [this]() {
        m_canvas->toggle_anim_paused();
        update_anim_readout();
        set_anim_active(m_canvas->needs_animation_tick() || m_hide_timer_active);
        sync_chrome();
    };
    a.on_prev_anim_frame = [this]() {
        m_canvas->step_anim_frame(-1);
        update_anim_readout();
        set_anim_active(m_canvas->needs_animation_tick() || m_hide_timer_active);
        sync_chrome();
    };
    a.on_next_anim_frame = [this]() {
        m_canvas->step_anim_frame(1);
        update_anim_readout();
        set_anim_active(m_canvas->needs_animation_tick() || m_hide_timer_active);
        sync_chrome();
    };
    a.on_cycle_anim_speed = [this]() {
        m_canvas->cycle_anim_speed();
        update_anim_readout();
        sync_chrome();
    };
    a.on_show_shortcuts = [this]() { toggle_shortcuts_dialog(); };
    a.on_toggle_info = [this](bool on) { toggle_info_dialog(on); };
    a.on_toggle_fullscreen = [this](bool on) { set_fullscreen(on); };
    a.on_copy_path = [this]() {
        if (!m_current_path.empty()) {
            ktui::Clipboard::set_text(m_current_path);
            show_toast("已复制文件路径");
        }
    };
    a.on_reveal_in_explorer = [this]() { reveal_file_in_os(m_current_path); };
    a.on_open_settings = [this]() { set_settings_page(true); };
    a.on_close_settings = [this]() { set_settings_page(false); };
    return a;
}

void PhotoApp::register_shortcuts() {
    auto& fm = m_win->focus_manager();
    auto typing_in_dialog = [this]() noexcept { return m_rename_dialog_overlay_id != 0; };

    fm.register_shortcut({ktui::LogicalKey::arrow_left}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (m_navigator.has_prev()) { open_image_file(m_navigator.step(-1), false); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::arrow_right}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (m_navigator.has_next()) { open_image_file(m_navigator.step(1), false); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::home}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_navigator.count() > 1 && m_navigator.current_index() != 0) {
            open_image_file(m_navigator.jump_first(), false);
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::end}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_navigator.count() > 1 &&
            m_navigator.current_index() != static_cast<int>(m_navigator.count()) - 1) {
            open_image_file(m_navigator.jump_last(), false);
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::f1}, [this]() {
        toggle_shortcuts_dialog();
        return true;
    });
    fm.register_shortcut({ktui::LogicalKey::f2}, [this]() {
        if (!m_snap.in_settings && m_snap.has_image && !m_current_path.empty()) {
            trigger_rename_dialog();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::f5}, [this]() {
        if (!m_snap.in_settings && m_navigator.count() > 1) {
            set_slideshow_active(!m_snap.slideshow_active);
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::space}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && (m_snap.slideshow_active || m_navigator.count() > 1)) {
            set_slideshow_active(!m_snap.slideshow_active);
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::enter}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_canvas && m_canvas->is_crop_mode()) {
            apply_active_crop();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('k')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_snap.can_rotate) {
            toggle_eyedropper();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('x')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_snap.can_rotate) {
            toggle_crop_mode();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('p')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_snap.is_animated) {
            m_canvas->toggle_anim_paused();
            update_anim_readout();
            set_anim_active(m_canvas->needs_animation_tick() || m_hide_timer_active);
            sync_chrome();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('[')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_snap.is_animated) {
            m_canvas->step_anim_frame(-1);
            update_anim_readout();
            set_anim_active(m_canvas->needs_animation_tick() || m_hide_timer_active);
            sync_chrome();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey(']')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_snap.is_animated) {
            m_canvas->step_anim_frame(1);
            update_anim_readout();
            set_anim_active(m_canvas->needs_animation_tick() || m_hide_timer_active);
            sync_chrome();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('s'), true}, [this]() {
        if (!m_snap.in_settings && m_snap.can_rotate) { trigger_save_as_dialog(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::page_up}, [this]() {
        if (m_snap.is_multipage) { step_tiff_page(-1); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::page_down}, [this]() {
        if (m_snap.is_multipage) { step_tiff_page(1); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('o'), true}, [this]() {
        trigger_open_dialog();
        return true;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('l'), true}, [this]() {
        if (m_snap.can_rotate) {
            m_canvas->rotate_90(false);
            if (m_canvas->image() && m_canvas->image()->ok()) {
                char dbuf[48];
                std::snprintf(dbuf, sizeof(dbuf), "%u × %u",
                              m_canvas->image()->original_width, m_canvas->image()->original_height);
                m_snap.dimensions_text = dbuf;
                sync_chrome();
            }
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('r'), true}, [this]() {
        if (m_snap.can_rotate) {
            m_canvas->rotate_90(true);
            if (m_canvas->image() && m_canvas->image()->ok()) {
                char dbuf[48];
                std::snprintf(dbuf, sizeof(dbuf), "%u × %u",
                              m_canvas->image()->original_width, m_canvas->image()->original_height);
                m_snap.dimensions_text = dbuf;
                sync_chrome();
            }
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('h')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_snap.can_rotate) {
            m_canvas->flip(true);
            m_win->request_redraw();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('v')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_snap.can_rotate) {
            m_canvas->flip(false);
            m_win->request_redraw();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('c'), true}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_snap.can_rotate) {
            (void)copy_image_to_clipboard(m_canvas->image().get());
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('v'), true}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings) {
            paste_clipboard_image();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::del}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_snap.has_image) { delete_current_file(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('0')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (m_snap.has_image) { m_canvas->zoom_fit(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('1')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (m_snap.has_image) { m_canvas->zoom_set_percent(100.0f); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('=')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (m_snap.has_image) { m_canvas->zoom_in(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('-')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (m_snap.has_image) { m_canvas->zoom_out(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('c'), true, true}, [this]() {
        if (m_snap.has_image && !m_current_path.empty()) {
            ktui::Clipboard::set_text(m_current_path);
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('e'), true, true}, [this]() {
        if (m_snap.has_image) { reveal_file_in_os(m_current_path); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey(','), true}, [this]() {
        set_settings_page(!m_snap.in_settings);
        return true;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('i')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings) { toggle_info_dialog(!m_snap.info_open); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('t')}, [this, typing_in_dialog]() {
        if (typing_in_dialog()) return false;
        if (!m_snap.in_settings && m_navigator.count() > 1) {
            const bool is_hidden = (m_settings.filmstrip_mode_idx.get() == 2);
            const int next_mode = is_hidden ? std::clamp(m_settings.last_active_filmstrip_mode, 0, 1) : 2;
            m_settings.filmstrip_mode_idx.set(next_mode);
            save_settings_config(m_settings);
            update_filmstrip_visibility();
            sync_chrome();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::f11}, [this]() {
        if (!m_snap.in_settings) { set_fullscreen(!m_win->is_fullscreen()); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::escape}, [this]() {
        if (m_canvas && m_canvas->is_crop_mode()) { toggle_crop_mode(); return true; }
        if (m_canvas && m_canvas->is_eyedropper_active()) { toggle_eyedropper(); return true; }
        if (m_shortcuts_dialog_overlay_id != 0) { close_shortcuts_dialog(); return true; }
        if (m_snap.slideshow_active) { set_slideshow_active(false); return true; }
        if (m_info_dialog_overlay_id != 0) { close_info_dialog(); return true; }
        if (m_snap.in_settings) { set_settings_page(false); return true; }
        if (m_win->is_fullscreen()) { set_fullscreen(false); return true; }
        return false;
    });
}

void PhotoApp::build_window_content() {
    ktui::WidgetPtr top_bar_w = ktui::Visibility {
        std::make_shared<SharedNodeWidget<RenderPhotoTopBar>>(m_top_bar)
    }.visible(true).bind(&ktui::RenderVisibility::set_visible, m_show_top_bar);

    ktui::WidgetPtr viewer_host_w = std::make_shared<SharedNodeWidget<ktui::RenderDecoratedBox>>(m_viewer_host);

    ktui::WidgetPtr bottom_bar_w = ktui::Visibility {
        std::make_shared<SharedNodeWidget<RenderPhotoBottomBar>>(m_bottom_bar)
    }.visible(true).bind(&ktui::RenderVisibility::set_visible, m_show_bottom_bar);

    ktui::WidgetPtr viewer_page = ktui::Visibility {
        std::move(viewer_host_w)
    }.visible(true).bind(&ktui::RenderVisibility::set_visible, m_show_viewer);

    ktui::WidgetPtr loading_overlay = ktui::Align {
        ktui::Visibility {
            ktui::ProgressRing()
                .indeterminate(true)
                .size(36.0f)
                .show_track(true)
        }.visible(false).bind(&ktui::RenderVisibility::set_visible, m_is_loading)
    }.alignment(ktui::Alignment::center());

    ktui::WidgetPtr toast_overlay = ktui::Align {
        ktui::Visibility {
            ktui::Box {
                ktui::Box {
                    ktui::Text("")
                        .font_size(12.5f)
                        .bind(m_toast_text, [](ktui::RenderText& t, const std::string& s) {
                            t.set_text(s);
                        })
                }
                .padding(7.0f, 14.0f)
                .corner_radius(8.0f)
                .background(ktui::Color{0.10f, 0.11f, 0.13f, 0.88f})
            }.padding(12.0f, 0.0f, 0.0f, 0.0f)
        }
        .visible(false)
        .animate_slide(ktui::Vec2{0.0f, -12.0f})
        .bind(&ktui::RenderVisibility::set_visible, m_toast_visible)
    }.alignment(ktui::Alignment::top_center());

    ktui::WidgetPtr settings_page = ktui::Visibility {
        build_settings_page(m_settings)
    }.visible(false).bind(&ktui::RenderVisibility::set_visible, m_in_settings_state);

    m_win->set_content(
        ktui::VStack {
            std::move(top_bar_w),
            ktui::Expanded {
                ktui::ZStack {
                    std::move(viewer_page),
                    std::move(loading_overlay),
                    std::move(toast_overlay),
                    std::move(settings_page)
                }
                .fit(ktui::StackFit::Expand)
            },
            std::move(bottom_bar_w)
        }
        .align_items(ktui::AlignItems::Stretch)
        .spacing(0.0f)
    );
}

void PhotoApp::start_background_tickers() {
    m_anim_thread = std::thread([this]() {
        for (;;) {
            uint64_t seq = 0;
            uint32_t wait_ms = 50u;
            {
                std::unique_lock<std::mutex> lk(m_anim_mtx);
                m_anim_cv.wait(lk, [this]() { return m_anim_stop || m_anim_active; });
                if (m_anim_stop) break;
                seq = m_anim_wake_seq;
                wait_ms = std::clamp(m_anim_wait_ms, 16u, 250u);
                m_anim_cv.wait_for(
                    lk,
                    std::chrono::milliseconds(wait_ms),
                    [this, seq]() { return m_anim_stop || !m_anim_active || m_anim_wake_seq != seq; });
                if (m_anim_stop) break;
                if (!m_anim_active) continue;
            }
            ktui::Application::post_task_if_alive([this]() {
                bool redraw = false;
                if (m_canvas && m_canvas->tick_animation()) redraw = true;
                if (m_hide_timer_active && std::chrono::steady_clock::now() >= m_hide_deadline) {
                    m_hide_timer_active = false;
                    set_filmstrip_revealed(false);
                    redraw = true;
                }
                if (m_toast_timer_active && std::chrono::steady_clock::now() >= m_toast_deadline) {
                    m_toast_timer_active = false;
                    m_toast_visible.set(false);
                    redraw = true;
                }
                if (redraw && m_win) {
                    m_win->request_redraw();
                }
                const bool anim_on = (m_canvas && m_canvas->needs_animation_tick());
                if (!anim_on && !m_hide_timer_active && !m_toast_timer_active) {
                    set_anim_active(false);
                } else {
                    const uint32_t next_wait = m_hide_timer_active
                        ? 32u
                        : (anim_on ? m_canvas->ms_until_next_anim_frame() : 120u);
                    std::lock_guard<std::mutex> lk(m_anim_mtx);
                    m_anim_wait_ms = next_wait;
                }
            });
        }
    });

    m_slideshow_thread = std::thread([this]() {
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(m_slideshow_mtx);
                m_slideshow_cv.wait(lk, [this]() { return m_slideshow_stop || m_slideshow_active; });
                if (m_slideshow_stop) break;
                const uint64_t seq = m_slideshow_reset_seq;
                const int wait_ms = slideshow_interval_ms();
                const bool interrupted = m_slideshow_cv.wait_for(
                    lk,
                    std::chrono::milliseconds(wait_ms),
                    [this, seq]() {
                        return m_slideshow_stop || !m_slideshow_active || m_slideshow_reset_seq != seq;
                    });
                if (m_slideshow_stop) break;
                if (interrupted || !m_slideshow_active) continue;
            }
            ktui::Application::post_task_if_alive([this]() {
                if (!m_snap.slideshow_active || m_snap.in_settings) return;
                if (m_navigator.has_next()) {
                    open_image_file(m_navigator.step(1), false);
                } else {
                    set_slideshow_active(false);
                }
            });
        }
    });
}

void PhotoApp::stop_background_workers() {
    if (m_filmstrip) m_filmstrip->shutdown();

    {
        std::lock_guard<std::mutex> lk(m_slideshow_mtx);
        m_slideshow_stop = true;
    }
    m_slideshow_cv.notify_all();
    if (m_slideshow_thread.joinable()) m_slideshow_thread.join();

    {
        std::lock_guard<std::mutex> lk(m_anim_mtx);
        m_anim_stop = true;
    }
    m_anim_cv.notify_all();
    if (m_anim_thread.joinable()) m_anim_thread.join();

    if (m_loader) m_loader->shutdown();
}

int PhotoApp::run(int argc, char** argv) {
    m_app.set_theme(ktui::Theme::dark());

    m_settings.app = &m_app;
    load_settings_config(m_settings);

    ktui::WindowDesc desc;
    desc.title = "KPhoto";
    desc.size = {m_settings.window_width, m_settings.window_height};
    desc.min_size = {600.0f, 400.0f};
    desc.decorated = false;
    desc.custom_titlebar = true;

    m_win = m_app.create_window(desc);
    if (!m_win) return 1;

    m_win->set_backdrop(ktui::WindowBackdrop::Mica);
    m_win->titlebar().set_height(44.0f);
    m_win->set_extends_content_into_titlebar(true);
    m_settings.window = m_win.get();

    m_canvas = std::make_shared<RenderPhotoCanvas>();
    m_filmstrip = std::make_unique<PhotoFilmstrip>(&m_codecs);
    m_viewer_host = std::make_shared<ktui::RenderDecoratedBox>();
    m_viewer_host->on_pointer_hover = [this](ktui::PointerEvent& e) {
        if (!m_strip_available || m_strip_mode != FilmstripMode::AutoHide) return;
        const ktui::Vec2 sz = m_viewer_host->size();
        if (sz.x <= 1.0f || sz.y <= 1.0f) return;
        constexpr float kTrigger = 76.0f;
        constexpr float kKeep = PhotoFilmstrip::kStripThickness + 44.0f;
        const float zone = m_filmstrip_revealed.get() ? kKeep : kTrigger;
        bool in_zone = false;
        switch (m_strip_pos) {
            case FilmstripPosition::Bottom: in_zone = (e.local_position.y >= sz.y - zone); break;
            case FilmstripPosition::Top:    in_zone = (e.local_position.y <= zone); break;
            case FilmstripPosition::Left:   in_zone = (e.local_position.x <= zone); break;
            case FilmstripPosition::Right:  in_zone = (e.local_position.x >= sz.x - zone); break;
        }
        if (in_zone) {
            m_hide_timer_active = false;
            set_filmstrip_revealed(true);
        } else if (m_filmstrip_revealed.get() && !m_hide_timer_active) {
            m_hide_timer_active = true;
            m_hide_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(280);
            set_anim_active(true);
        }
    };
    m_viewer_host->on_pointer_exit = [this](ktui::PointerEvent&) {
        if (!m_strip_available || m_strip_mode != FilmstripMode::AutoHide) return;
        if (m_filmstrip_revealed.get() && !m_hide_timer_active) {
            m_hide_timer_active = true;
            m_hide_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(280);
            set_anim_active(true);
        }
    };
    m_snap.recent_files = m_settings.recent_files;
    m_snap.filmstrip_open = (m_settings.filmstrip_mode_idx.get() != 2);

    AsyncImageLoader::Callbacks loader_cb;
    loader_cb.on_decoded = [this](uint64_t gen, const std::string& p, std::shared_ptr<DecodedImage> img) {
        on_image_decoded(gen, p, std::move(img));
    };
    loader_cb.on_folder_scanned = [this](uint64_t gen, std::shared_ptr<FolderNavigator> scanned) {
        on_folder_scanned(gen, std::move(scanned));
    };
    m_loader = std::make_unique<AsyncImageLoader>(&m_codecs, std::move(loader_cb));

    m_canvas->set_on_zoom_changed([this](float z) { update_zoom_readout(z); });
    m_canvas->set_on_open_requested([this]() { trigger_open_dialog(); });
    m_canvas->set_on_edge_hover([this](bool near_bottom) {
        if (m_win && m_win->is_fullscreen()) {
            m_show_bottom_bar.set(near_bottom);
            m_win->request_redraw();
        }
    });
    m_canvas->set_on_navigate_step([this](int delta) {
        if (delta < 0 && m_navigator.has_prev()) {
            open_image_file(m_navigator.step(-1), false);
        } else if (delta > 0 && m_navigator.has_next()) {
            open_image_file(m_navigator.step(1), false);
        }
    });
    m_canvas->set_on_context_menu([this](ktui::PointF local_pos) {
        open_canvas_context_menu(local_pos);
    });
    m_canvas->set_on_anim_state_changed([this]() {
        update_anim_readout();
        if (m_bottom_bar) m_bottom_bar->update(m_snap);
    });
    m_canvas->set_on_eyedropper_hover(
        [this](bool valid, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
            if (!m_snap.eyedropper_active) return;
            if (!valid) {
                m_snap.eyedropper_text = "吸管已开启 — 悬停取色，单击复制";
            } else {
                char buf[64];
                if (a < 255) {
                    std::snprintf(buf, sizeof(buf), "(%u, %u)  #%02X%02X%02X%02X", x, y, r, g, b, a);
                } else {
                    std::snprintf(buf, sizeof(buf), "(%u, %u)  #%02X%02X%02X", x, y, r, g, b);
                }
                m_snap.eyedropper_text = buf;
            }
            sync_chrome();
        });
    m_canvas->set_on_eyedropper_pick([this](const std::string& hex) {
        if (!hex.empty()) {
            ktui::Clipboard::set_text(hex);
            m_snap.eyedropper_text = "已复制 " + hex;
            if (m_bottom_bar) m_bottom_bar->update(m_snap);
            show_toast("已复制色值 " + hex);
        }
    });

    m_filmstrip->set_on_select_index([this](int idx) {
        if (idx >= 0 && idx < static_cast<int>(m_navigator.count()) && idx != m_navigator.current_index()) {
            open_image_file(m_navigator.jump_to(idx), false);
        }
    });

    m_settings.on_chrome_sync = [this]() {
        m_snap.is_dark = m_settings.is_dark.get();
        m_snap.always_on_top = m_settings.always_on_top.get();
        sync_chrome();
    };
    m_settings.on_viewer_settings_changed = [this]() {
        m_canvas->set_transparent_bg_style(static_cast<TransparentBgStyle>(m_settings.transparent_bg_idx.get()));
        m_canvas->set_wheel_behavior(static_cast<WheelBehavior>(m_settings.wheel_behavior_idx.get()));
        m_canvas->set_upscale_small_images(m_settings.upscale_small_images.get());
        m_navigator.set_loop_navigation(m_settings.loop_navigation.get());
        update_filmstrip_visibility();
        reset_slideshow_timer();
        sync_chrome();
    };
    m_settings.on_folder_sort_changed = [this]() {
        apply_folder_sort();
    };
    m_snap.sort_by = std::clamp(m_settings.folder_sort_by.get(), 0, 2);
    m_snap.sort_asc = (m_settings.folder_sort_asc.get() != 0);

    const ChromeActions actions = build_chrome_actions();
    m_top_bar = std::make_shared<RenderPhotoTopBar>(actions);
    m_bottom_bar = std::make_shared<RenderPhotoBottomBar>(actions);
    apply_all_settings(m_settings);
    m_top_bar->update(m_snap);
    m_bottom_bar->update(m_snap);

    m_win->on_resize([this](ktui::Vec2 sz) {
        const bool fs = m_win->is_fullscreen();
        const bool maximized = m_win->is_maximized();
        const bool minimized = m_win->is_minimized();
        if (!fs && !maximized && !minimized && sz.x >= 600.0f && sz.y >= 400.0f) {
            m_settings.window_width = sz.x;
            m_settings.window_height = sz.y;
        }
        if (!fs && !minimized) {
            m_settings.window_maximized = maximized;
        }
        if (m_snap.is_fullscreen != fs) {
            m_snap.is_fullscreen = fs;
            m_win->set_show_titlebar(!fs);
            m_show_top_bar.set(!fs);
            m_show_bottom_bar.set(!fs);
            update_filmstrip_visibility();
            m_canvas->set_fullscreen_mode(fs);
            sync_chrome();
        }
    });

    m_win->set_custom_hit_test([w = m_win.get(), top = m_top_bar](ktui::PointF p) -> ktui::TitlebarHitTest {
        if (w->is_fullscreen()) return ktui::TitlebarHitTest::Client;
        if (p.y >= 0.0f && p.y < 44.0f) {
            if (top && top->is_interactive_at(p)) {
                return ktui::TitlebarHitTest::Client;
            }
            return ktui::TitlebarHitTest::Caption;
        }
        return ktui::TitlebarHitTest::Client;
    });

    m_win->on_files_dropped([this](const std::vector<std::string>& files, ktui::PointF) {
        if (!files.empty()) open_image_file(files.front(), true);
    });

    register_shortcuts();
    build_window_content();
    start_background_tickers();

    const std::string startup_file = get_startup_file_arg(argc, argv);
    if (!startup_file.empty()) {
        open_image_file(startup_file, true);
    }

    m_win->show();
    if (m_settings.window_maximized) {
        m_win->maximize();
    }
    const int rc = m_app.run();
    save_settings_config(m_settings);
    stop_background_workers();
    return rc;
}

} // namespace kphoto
