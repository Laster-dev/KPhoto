#pragma once

#include "codec/codec_registry.hpp"
#include "kernetile.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace kphoto {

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

// Async scrollable floating thumbnail filmstrip supporting horizontal (top/bottom) and vertical (left/right)
class RenderPhotoFilmstrip final : public ktui::RenderBox {
public:
    static constexpr float kStripThickness = 72.0f;

    explicit RenderPhotoFilmstrip(const CodecRegistry* codecs);
    ~RenderPhotoFilmstrip() override;

    void set_on_select_index(std::function<void(int)> cb) { m_on_select_index = std::move(cb); }
    void set_orientation(FilmstripOrientation orient);
    [[nodiscard]] FilmstripOrientation orientation() const noexcept { return m_orientation; }
    [[nodiscard]] bool is_dragging() const noexcept { return m_dragging; }
    [[nodiscard]] float preferred_extent() const noexcept { return content_extent(); }

    // Updates the directory file list and active index (resets queue when list changes)
    void set_items(const std::vector<std::string>& files, int current_index);

    // Updates only the active index and scrolls it into view
    void set_current_index(int current_index);

    // Fast-path: seed a thumbnail directly from an already-decoded main image buffer
    void seed_thumbnail(const std::string& path, const ktui::ImageBuffer& src);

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
    void ensure_index_visible(int index) noexcept;
    void request_visible_thumbnails();
    void worker_loop();

    const CodecRegistry* m_codecs{nullptr};
    std::function<void(int)> m_on_select_index;
    FilmstripOrientation m_orientation{FilmstripOrientation::Horizontal};

    std::vector<std::string> m_files;
    int m_current_index{-1};
    int m_hovered_index{-1};
    int m_pressed_index{-1};

    float m_scroll{0.0f};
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

// Full-bleed viewer container: [canvas] always fills 100% of the viewport;
// [filmstrip] floats on top along Top / Bottom / Left / Right and auto-hides unless pointer approaches that edge.
class RenderViewerSplit final : public ktui::RenderBox {
public:
    RenderViewerSplit(std::shared_ptr<ktui::RenderBox> canvas,
                      std::shared_ptr<RenderPhotoFilmstrip> filmstrip);
    ~RenderViewerSplit() override;

    void set_filmstrip_config(bool enabled, FilmstripPosition pos);

    void perform_layout() override;
    void paint(ktui::PaintContext& ctx) override;
    ktui::InputMessageResult handle_input_message(const ktui::InputMessage& msg) override;

private:
    void layout_filmstrip();
    void set_revealed(bool revealed);
    [[nodiscard]] bool pointer_in_edge_zone(ktui::PointF p, float zone) const noexcept;

    std::shared_ptr<ktui::RenderBox> m_canvas;
    std::shared_ptr<RenderPhotoFilmstrip> m_filmstrip;
    bool m_enabled{false};
    bool m_revealed{false};
    FilmstripPosition m_position{FilmstripPosition::Bottom};
};

} // namespace kphoto
