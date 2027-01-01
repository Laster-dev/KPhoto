#pragma once

#include "icons.hpp"
#include "kernetile.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace kphoto {

struct ChromeActions {
    std::function<void()> on_open;
    std::function<void(const std::string&)> on_open_recent;
    std::function<void()> on_clear_recent;
    std::function<void()> on_prev;
    std::function<void()> on_next;
    std::function<void()> on_prev_page;
    std::function<void()> on_next_page;
    std::function<void()> on_zoom_out;
    std::function<void()> on_zoom_in;
    std::function<void()> on_zoom_fit;
    std::function<void(float)> on_zoom_set_percent; // e.g. 25, 50, 100, 200, 400
    std::function<void()> on_rotate_left;
    std::function<void()> on_rotate_right;
    std::function<void()> on_flip_horizontal;
    std::function<void()> on_flip_vertical;
    std::function<void(bool)> on_toggle_info;
    std::function<void(bool)> on_toggle_filmstrip;
    std::function<void(bool)> on_toggle_fullscreen;
    std::function<void()> on_toggle_slideshow;
    std::function<void()> on_save_as;
    std::function<void()> on_copy_image;
    std::function<void()> on_paste_image;
    std::function<void()> on_copy_path;
    std::function<void()> on_reveal_in_explorer;
    std::function<void()> on_set_wallpaper;
    std::function<void()> on_rename_file;
    std::function<void()> on_delete_file;
    std::function<void(int by, bool asc)> on_set_sort;
    std::function<void()> on_toggle_eyedropper;
    std::function<void()> on_toggle_crop;
    std::function<void(float)> on_set_crop_aspect;
    std::function<void()> on_apply_crop;
    std::function<void()> on_toggle_anim_play;
    std::function<void()> on_prev_anim_frame;
    std::function<void()> on_next_anim_frame;
    std::function<void()> on_cycle_anim_speed;
    std::function<void()> on_show_shortcuts;
    std::function<void()> on_open_settings;
    std::function<void()> on_close_settings;
};

struct ChromeSnapshot {
    std::string file_name{"KPhoto"};
    std::string dimensions_text;   // e.g. "1920 × 1080"
    std::string index_text;        // e.g. "3 / 18"
    std::string page_text;         // e.g. "第 1 / 5 页" (for multi-page TIFF)
    std::string anim_text;         // e.g. "帧 3/24 · 1x"
    std::string eyedropper_text;   // e.g. "(120, 45) #1E2430"
    std::string zoom_text{"100%"};
    int sort_by{0};
    bool sort_asc{true};
    bool has_image{false};
    bool can_navigate{false};
    bool can_rotate{false};
    bool is_multipage{false};
    bool is_animated{false};
    bool anim_paused{false};
    bool eyedropper_active{false};
    bool crop_active{false};
    float crop_aspect{0.0f};
    bool info_open{false};
    bool filmstrip_open{true};
    bool is_fullscreen{false};
    bool slideshow_active{false};
    bool in_settings{false};
    bool is_dark{true};
    bool always_on_top{false};
    std::vector<std::string> recent_files;
};

// ==================== Windows 11 Photos-Style Sleek Top Bar ====================
// Left:  [Open pill button] [Rotate CW] [Rotate CCW] [...]
// Center: filename (e.g. 9059.png)
// Right: compact index badge (when folder has multiple images)
class RenderPhotoTopBar final : public ktui::RenderBox {
public:
    explicit RenderPhotoTopBar(ChromeActions actions);
    ~RenderPhotoTopBar() override { m_popup.close(); }

    void update(const ChromeSnapshot& snap);

    // Returns true if the given point in top-bar coordinates hits an interactive button (not draggable caption)
    [[nodiscard]] bool is_interactive_at(ktui::PointF p) const noexcept;

    void perform_layout() override;
    void paint(ktui::PaintContext& ctx) override;
    ktui::InputMessageResult handle_input_message(const ktui::InputMessage& msg) override;

private:
    struct Btn {
        ktui::Rect rect{};
        std::string label;
        const char* svg{nullptr};
        bool primary_pill{false};
        bool disabled{false};
        int id{0};
    };

    void rebuild_layout();
    void setup_behavior();
    int hit_test_button(ktui::PointF p) const noexcept;
    void trigger(int id, const ktui::Rect& rect);
    void open_more_menu(const ktui::Rect& anchor_rect);

    ChromeActions m_actions;
    ChromeSnapshot m_snap;
    std::vector<Btn> m_btns;
    int m_hovered{-1};
    int m_pressed{-1};
    ktui::TapGestureRecognizer m_tap{nullptr};
    ktui::PopupHandle m_popup;
};

// ==================== Windows 11 Photos-Style Bottom Status & Zoom Bar ====================
// Left:   [<] [>] [dimensions e.g. 800 × 450]
// Center: [i Info] [Fit]
// Right:  [1:1] [100% v Zoom dropdown] [Fullscreen]
class RenderPhotoBottomBar final : public ktui::RenderBox {
public:
    explicit RenderPhotoBottomBar(ChromeActions actions);
    ~RenderPhotoBottomBar() override { m_popup.close(); }

    void update(const ChromeSnapshot& snap);

    // Returns true if the given point in top-bar coordinates hits an interactive button (not draggable caption)
    [[nodiscard]] bool is_interactive_at(ktui::PointF p) const noexcept;

    void perform_layout() override;
    void paint(ktui::PaintContext& ctx) override;
    ktui::InputMessageResult handle_input_message(const ktui::InputMessage& msg) override;

private:
    struct Btn {
        ktui::Rect rect{};
        std::string label;
        const char* svg{nullptr};
        bool pill{false};
        bool chevron{false};
        bool toggle{false};
        bool checked{false};
        bool disabled{false};
        int id{0};
    };

    void rebuild_layout();
    void setup_behavior();
    int hit_test_button(ktui::PointF p) const noexcept;
    void trigger(int id, const ktui::Rect& rect);
    void open_zoom_menu(const ktui::Rect& anchor_rect);

    ChromeActions m_actions;
    ChromeSnapshot m_snap;
    std::vector<Btn> m_btns;
    float m_dims_x{16.0f};
    float m_page_text_x{0.0f};
    bool m_show_page_controls{false};
    int m_hovered{-1};
    int m_pressed{-1};
    ktui::TapGestureRecognizer m_tap{nullptr};
    ktui::PopupHandle m_popup;
};

template <typename RenderT>
class SharedNodeWidget final : public ktui::Widget {
public:
    explicit SharedNodeWidget(std::shared_ptr<RenderT> node) : m_node(std::move(node)) {}
    std::shared_ptr<ktui::RenderBox> create_render_node() override {
        if (m_node && m_node->parent()) {
            m_node->parent()->remove_child(m_node.get());
        }
        return m_node;
    }
    void update_render_node(std::shared_ptr<ktui::RenderBox>) override {}
private:
    std::shared_ptr<RenderT> m_node;
};

} // namespace kphoto
