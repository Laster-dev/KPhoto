#pragma once

#include "codec/codec_registry.hpp"
#include "kernetile.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace kphoto {

enum class FilmstripMode : int {
    AutoHide = 0, // 悬浮自动隐藏（不占画布空间，靠近边缘触发）
    Docked = 1,   // 常驻停靠（固定占边，不遮挡图片）
    Hidden = 2,   // 隐藏
};

enum class FilmstripPosition : int {
    Bottom = 0, // 底部（横向）
    Top = 1,    // 顶部（横向）
    Left = 2,   // 左侧（竖向）
    Right = 3,  // 右侧（竖向）
};

enum class FilmstripOrientation : int {
    Horizontal = 0,
    Vertical = 1,
};

[[nodiscard]] inline FilmstripOrientation orientation_for_position(FilmstripPosition pos) noexcept {
    return (pos == FilmstripPosition::Left || pos == FilmstripPosition::Right)
        ? FilmstripOrientation::Vertical
        : FilmstripOrientation::Horizontal;
}

// Async scrollable thumbnail filmstrip supporting horizontal (top/bottom) and vertical (left/right),
// both as a docked bar and as a floating frosted pill with smooth scroll and opacity.
class RenderPhotoFilmstrip final : public ktui::RenderBox {
public:
    static constexpr float kStripThickness = 72.0f;

    explicit RenderPhotoFilmstrip(const CodecRegistry* codecs);
    ~RenderPhotoFilmstrip() override;

    void set_on_select_index(std::function<void(int)> cb) { m_on_select_index = std::move(cb); }
    void set_on_request_tick(std::function<void()> cb) { m_on_request_tick = std::move(cb); }
    void set_orientation(FilmstripOrientation orient);
    void set_dock_position(FilmstripPosition pos) noexcept { m_dock_position = pos; }
    void set_floating(bool floating) noexcept { m_floating = floating; }
    void set_opacity(float opacity) noexcept { m_opacity = opacity; }

    [[nodiscard]] FilmstripOrientation orientation() const noexcept { return m_orientation; }
    [[nodiscard]] bool is_dragging() const noexcept { return m_dragging; }
    [[nodiscard]] float preferred_extent() const noexcept { return content_extent(); }

    // Updates the directory file list and active index (resets queue when list changes)
    void set_items(const std::vector<std::string>& files, int current_index);

    // Updates only the active index and smoothly scrolls it into view
    void set_current_index(int current_index);

    // Fast-path: seed a thumbnail directly from an already-decoded main image buffer
    void seed_thumbnail(const std::string& path, const ktui::ImageBuffer& src);

    // Advances smooth scroll animation; returns true if redraw is needed
    [[nodiscard]] bool tick_scroll(float dt_sec);
    [[nodiscard]] bool needs_scroll_tick() const noexcept;

    // Stops the background thumbnail worker cleanly before application exit
    void shutdown();

    void perform_layout() override;
    void paint(ktui::PaintContext& ctx) override;
    ktui::InputMessageResult handle_input_message(const ktui::InputMessage& msg) override;

private:
    struct ThumbEntry {
        std::string path;
        std::shared_ptr<ktui::ImageBuffer> buffer;
        uint64_t cache_key{0};
        uint64_t last_used{0};
        bool failed{false};
    };

    static std::shared_ptr<ktui::ImageBuffer> build_square_thumbnail(const ktui::ImageBuffer& src,
                                                                     uint32_t target_dim);

    [[nodiscard]] bool is_vertical() const noexcept {
        return m_orientation == FilmstripOrientation::Vertical;
    }
    [[nodiscard]] float viewport_extent() const noexcept;
    [[nodiscard]] float content_extent() const noexcept;
    [[nodiscard]] float max_scroll() const noexcept;
    [[nodiscard]] float item_origin(int index) const noexcept;
    [[nodiscard]] int hit_test_item(ktui::PointF p) const noexcept;
    void clamp_scroll() noexcept;
    void ensure_index_visible(int index, bool animate) noexcept;
    void request_visible_thumbnails();
    void worker_loop();

    const CodecRegistry* m_codecs{nullptr};
    std::function<void(int)> m_on_select_index;
    std::function<void()> m_on_request_tick;
    FilmstripOrientation m_orientation{FilmstripOrientation::Horizontal};
    FilmstripPosition m_dock_position{FilmstripPosition::Bottom};
    bool m_floating{true};
    float m_opacity{1.0f};

    std::vector<std::string> m_files;
    int m_current_index{-1};
    int m_hovered_index{-1};
    int m_pressed_index{-1};

    float m_scroll{0.0f};
    float m_target_scroll{0.0f};
    bool m_dragging{false};
    bool m_drag_moved{false};
    ktui::PointF m_drag_start{};
    float m_drag_start_scroll{0.0f};

    // Thumbnail LRU cache & worker queue
    std::mutex m_mtx;
    std::condition_variable m_cv;
    bool m_stop{false};
    uint64_t m_generation{0};
    uint64_t m_lru_tick{0};
    std::vector<ThumbEntry> m_cache;
    std::vector<std::string> m_pending_paths;
    std::thread m_worker;
};

// Industry-standard viewer container supporting:
// - AutoHide (floating overlay with 120ms enter intent delay, 350ms leave grace delay,
//   160ms ease-out slide+fade animation, and subtle edge handle affordance)
// - Docked (fixed edge bar; canvas yields space cleanly without overlap)
// - Hidden (canvas fills 100%, zero filmstrip UI)
class RenderViewerSplit final : public ktui::RenderBox {
public:
    RenderViewerSplit(std::shared_ptr<ktui::RenderBox> canvas,
                      std::shared_ptr<RenderPhotoFilmstrip> filmstrip);
    ~RenderViewerSplit() override;

    void set_on_request_tick(std::function<void()> cb);
    void set_filmstrip_config(bool available, FilmstripMode mode, FilmstripPosition pos);

    // Advances pending hysteresis timers & physics spring / scroll animations; returns true if redraw needed
    [[nodiscard]] bool tick();
    [[nodiscard]] bool needs_tick() const noexcept;
    [[nodiscard]] bool needs_anim_frame() const noexcept;

    void perform_layout() override;
    void paint(ktui::PaintContext& ctx) override;
    ktui::InputMessageResult handle_input_message(const ktui::InputMessage& msg) override;

private:
    enum class PendingTimer : uint8_t {
        None = 0,
        Reveal,
        Hide,
    };

    void layout_children();
    void layout_floating_filmstrip(bool visible);
    [[nodiscard]] ktui::Vec2 floating_slide_offset(float eased_progress) const noexcept;
    void schedule_timer(PendingTimer timer, int delay_ms);
    void cancel_timer() noexcept { m_pending_timer = PendingTimer::None; }
    void set_target_revealed(bool revealed);
    void notify_tick_needed();
    [[nodiscard]] bool pointer_in_edge_zone(ktui::PointF p, float zone) const noexcept;
    void paint_edge_handle(ktui::PaintContext& ctx, float alpha);

    std::shared_ptr<ktui::RenderBox> m_canvas;
    std::shared_ptr<RenderPhotoFilmstrip> m_filmstrip;
    std::function<void()> m_on_request_tick;

    bool m_available{false};
    FilmstripMode m_mode{FilmstripMode::AutoHide};
    FilmstripPosition m_position{FilmstripPosition::Bottom};

    bool m_target_revealed{false};
    bool m_handle_hot{false};
    float m_reveal_progress{0.0f}; // spring position: 0.0 = hidden, 1.0 = fully visible
    float m_reveal_velocity{0.0f}; // spring velocity (units/sec) for seamless interruption
    PendingTimer m_pending_timer{PendingTimer::None};
    std::chrono::steady_clock::time_point m_timer_deadline{};
    std::chrono::steady_clock::time_point m_last_tick_time{};
};

} // namespace kphoto
