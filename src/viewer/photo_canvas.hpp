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
    void set_loading(bool loading, std::string loading_name = {});
    [[nodiscard]] const std::shared_ptr<DecodedImage>& image() const noexcept { return m_image; }

    void set_on_zoom_changed(std::function<void(float)> cb) { m_on_zoom_changed = std::move(cb); }
    void set_on_open_requested(std::function<void()> cb) { m_on_open_requested = std::move(cb); }
    void set_on_edge_hover(std::function<void(bool near_bottom)> cb) { m_on_edge_hover = std::move(cb); }
    void set_on_navigate_step(std::function<void(int delta)> cb) { m_on_navigate_step = std::move(cb); }
    void set_on_context_menu(std::function<void(ktui::PointF local_pos)> cb) { m_on_context_menu = std::move(cb); }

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

    [[nodiscard]] float current_zoom_percent() const noexcept;

    void perform_layout() override;
    void paint(ktui::PaintContext& ctx) override;
    ktui::InputMessageResult handle_input_message(const ktui::InputMessage& msg) override;

    // Called on UI thread from animation ticker; returns true only when frame index actually advanced
    [[nodiscard]] bool tick_animation();
    [[nodiscard]] bool needs_animation_tick() const noexcept;

private:
    [[nodiscard]] float compute_fit_scale() const noexcept;
    [[nodiscard]] float effective_scale() const noexcept;
    void zoom_at_point(float target_scale, ktui::PointF local_anchor);
    void clamp_pan() noexcept;
    void notify_zoom();

    std::shared_ptr<DecodedImage> m_image;
    bool m_loading{false};
    std::string m_loading_name;
    bool m_fullscreen_mode{false};
    bool m_edge_bottom_active{false};
    bool m_fit_mode{true};
    float m_scale{1.0f};
    ktui::Vec2 m_pan{0.0f, 0.0f};

    bool m_dragging{false};
    ktui::PointF m_drag_last{0.0f, 0.0f};
    uint64_t m_last_click_ms{0};
    ktui::PointF m_last_click_pos{0.0f, 0.0f};
    size_t m_last_anim_frame{0};
    uint32_t m_anim_revision{0};

    std::function<void(float)> m_on_zoom_changed;
    std::function<void()> m_on_open_requested;
    std::function<void(bool)> m_on_edge_hover;
    std::function<void(int)> m_on_navigate_step;
    std::function<void(ktui::PointF)> m_on_context_menu;
    TransparentBgStyle m_transparent_bg{TransparentBgStyle::Checkerboard};
    WheelBehavior m_wheel_behavior{WheelBehavior::Zoom};
    bool m_upscale_small_images{false};
};

class PhotoCanvasWidget final : public ktui::Widget {
public:
    explicit PhotoCanvasWidget(std::shared_ptr<RenderPhotoCanvas> shared_node)
        : m_node(std::move(shared_node)) {}

    std::shared_ptr<ktui::RenderBox> create_render_node() override {
        return m_node;
    }

    void update_render_node(std::shared_ptr<ktui::RenderBox>) override {}

private:
    std::shared_ptr<RenderPhotoCanvas> m_node;
};

} // namespace kphoto
