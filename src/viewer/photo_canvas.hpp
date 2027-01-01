#pragma once

#include "codec/decoded_image.hpp"
#include "kernetile.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <string>

namespace kphoto {

enum class TransparentBgStyle : int {
    Checkerboard = 0,
    SolidDark = 1,
    SolidLight = 2,
    Transparent = 3,
};

enum class WheelBehavior : int {
    Zoom = 0,
    Navigate = 1,
};

class RenderPhotoCanvas final : public ktui::RenderBox {
public:
    RenderPhotoCanvas();

    void set_image(std::shared_ptr<DecodedImage> img);
    void upgrade_image_buffer(std::shared_ptr<DecodedImage> img);
    void set_loading(bool loading);
    [[nodiscard]] const std::shared_ptr<DecodedImage>& image() const noexcept { return m_image; }

    void set_on_zoom_changed(std::function<void(float)> cb) { m_on_zoom_changed = std::move(cb); }
    void set_on_open_requested(std::function<void()> cb) { m_on_open_requested = std::move(cb); }
    void set_on_edge_hover(std::function<void(bool near_bottom)> cb) { m_on_edge_hover = std::move(cb); }
    void set_on_navigate_step(std::function<void(int delta)> cb) { m_on_navigate_step = std::move(cb); }
    void set_on_context_menu(std::function<void(ktui::PointF local_pos)> cb) { m_on_context_menu = std::move(cb); }
    void set_on_anim_state_changed(std::function<void()> cb) { m_on_anim_state_changed = std::move(cb); }
    void set_on_eyedropper_hover(
        std::function<void(bool valid, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a)> cb) {
        m_on_eyedropper_hover = std::move(cb);
    }
    void set_on_eyedropper_pick(std::function<void(const std::string& hex)> cb) {
        m_on_eyedropper_pick = std::move(cb);
    }

    void set_transparent_bg_style(TransparentBgStyle style);
    void set_wheel_behavior(WheelBehavior behavior) noexcept { m_wheel_behavior = behavior; }
    void set_upscale_small_images(bool upscale);

    void set_fullscreen_mode(bool fs);
    void zoom_in();
    void zoom_out();
    void zoom_fit();
    void zoom_actual_size();
    void zoom_set_percent(float pct);
    void rotate_90(bool clockwise);
    void flip(bool horizontal);
    bool set_page(size_t page_index);
    bool step_page(int delta);

    // Animated image playback controls
    void toggle_anim_paused();
    void step_anim_frame(int delta);
    void cycle_anim_speed();
    [[nodiscard]] bool is_anim_paused() const noexcept { return m_anim_paused; }
    [[nodiscard]] float anim_speed() const noexcept { return m_anim_speed; }
    [[nodiscard]] size_t current_anim_frame() const noexcept { return m_anim_frame_idx; }
    [[nodiscard]] size_t total_anim_frames() const noexcept;

    // Pixel eyedropper
    void set_eyedropper_active(bool active);
    [[nodiscard]] bool is_eyedropper_active() const noexcept { return m_eyedropper_active; }

    // Interactive crop
    void set_crop_mode(bool active);
    [[nodiscard]] bool is_crop_mode() const noexcept { return m_crop_active; }
    void set_crop_aspect(float aspect);
    [[nodiscard]] float crop_aspect() const noexcept { return m_crop_aspect; }
    bool apply_crop();

    [[nodiscard]] float current_zoom_percent() const noexcept;

    void perform_layout() override;
    void paint(ktui::PaintContext& ctx) override;
    ktui::InputMessageResult handle_input_message(const ktui::InputMessage& msg) override;

    // Called on UI thread from animation ticker; returns true only when frame index actually advanced
    [[nodiscard]] bool tick_animation();
    [[nodiscard]] bool needs_animation_tick() const noexcept;
    [[nodiscard]] uint32_t ms_until_next_anim_frame() const noexcept;

private:
    [[nodiscard]] float compute_fit_scale() const noexcept;
    [[nodiscard]] float effective_scale() const noexcept;
    [[nodiscard]] ktui::Rect image_display_rect() const noexcept;
    [[nodiscard]] bool sample_pixel_at(ktui::PointF local_pos,
                                       uint32_t& out_x, uint32_t& out_y,
                                       uint8_t& r, uint8_t& g, uint8_t& b, uint8_t& a) const noexcept;
    enum class CropDragMode : uint8_t {
        None = 0,
        Create,
        Move,
        ResizeTL,
        ResizeTR,
        ResizeBL,
        ResizeBR,
        ResizeL,
        ResizeR,
        ResizeT,
        ResizeB,
    };

    [[nodiscard]] ktui::PointF canvas_to_image_px(ktui::PointF local_pos) const noexcept;
    [[nodiscard]] CropDragMode hit_test_crop_handle(ktui::PointF local_pos) const noexcept;
    [[nodiscard]] ktui::CursorShape cursor_for_crop_mode(CropDragMode mode) const noexcept;
    void update_crop_rect_from_drag(ktui::PointF cur_px) noexcept;
    void zoom_at_point(float target_scale, ktui::PointF local_anchor);
    void clamp_pan() noexcept;
    void notify_zoom();

    std::shared_ptr<DecodedImage> m_image;
    bool m_loading{false};
    bool m_fullscreen_mode{false};
    bool m_edge_bottom_active{false};
    bool m_fit_mode{true};
    float m_scale{1.0f};
    ktui::Vec2 m_pan{0.0f, 0.0f};

    bool m_dragging{false};
    ktui::PointF m_drag_last{0.0f, 0.0f};
    uint64_t m_last_click_ms{0};
    ktui::PointF m_last_click_pos{0.0f, 0.0f};

    // Animation playback state
    size_t m_anim_frame_idx{0};
    uint32_t m_anim_revision{0};
    bool m_anim_paused{false};
    float m_anim_speed{1.0f};
    double m_anim_accum_ms{0.0};
    std::chrono::steady_clock::time_point m_anim_last_tick{};

    // Eyedropper & crop state
    bool m_eyedropper_active{false};
    bool m_crop_active{false};
    bool m_crop_dragging{false};
    bool m_crop_has_rect{false};
    CropDragMode m_crop_drag_mode{CropDragMode::None};
    float m_crop_aspect{0.0f};
    ktui::PointF m_crop_anchor_px{0.0f, 0.0f};
    ktui::Rect m_crop_orig_rect_px{};
    ktui::Rect m_crop_rect_px{};

    std::function<void(float)> m_on_zoom_changed;
    std::function<void()> m_on_open_requested;
    std::function<void(bool)> m_on_edge_hover;
    std::function<void(int)> m_on_navigate_step;
    std::function<void(ktui::PointF)> m_on_context_menu;
    std::function<void()> m_on_anim_state_changed;
    std::function<void(bool, uint32_t, uint32_t, uint8_t, uint8_t, uint8_t, uint8_t)> m_on_eyedropper_hover;
    std::function<void(const std::string&)> m_on_eyedropper_pick;
    TransparentBgStyle m_transparent_bg{TransparentBgStyle::Checkerboard};
    WheelBehavior m_wheel_behavior{WheelBehavior::Zoom};
    bool m_upscale_small_images{false};
};

class PhotoCanvasWidget final : public ktui::Widget {
public:
    explicit PhotoCanvasWidget(std::shared_ptr<RenderPhotoCanvas> shared_node)
        : m_node(std::move(shared_node)) {}

    std::shared_ptr<ktui::RenderBox> create_render_node() override {
        if (m_node && m_node->parent()) {
            m_node->parent()->remove_child(m_node.get());
        }
        return m_node;
    }

    void update_render_node(std::shared_ptr<ktui::RenderBox>) override {}

private:
    std::shared_ptr<RenderPhotoCanvas> m_node;
};

} // namespace kphoto
