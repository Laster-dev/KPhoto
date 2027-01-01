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

// Async horizontally scrollable thumbnail filmstrip rendered above the bottom bar
class RenderPhotoFilmstrip final : public ktui::RenderBox {
public:
    explicit RenderPhotoFilmstrip(const CodecRegistry* codecs);
    ~RenderPhotoFilmstrip() override;

    void set_on_select_index(std::function<void(int)> cb) { m_on_select_index = std::move(cb); }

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

    float content_width() const noexcept;
    float max_scroll_x() const noexcept;
    float item_origin_x(int index) const noexcept;
    int hit_test_item(ktui::PointF p) const noexcept;
    void clamp_scroll() noexcept;
    void ensure_index_visible(int index) noexcept;
    void request_visible_thumbnails();
    void worker_loop();

    const CodecRegistry* m_codecs{nullptr};
    std::function<void(int)> m_on_select_index;

    std::vector<std::string> m_files;
    int m_current_index{-1};
    int m_hovered_index{-1};
    int m_pressed_index{-1};

    float m_scroll_x{0.0f};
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

} // namespace kphoto
