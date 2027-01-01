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

enum class FilmstripMode : int {
    AutoHide = 0, // 悬浮自动隐藏（不占画布空间，靠近边缘弹出）
    Docked = 1,   // 常驻停靠（固定占边，不遮挡图片）
    Hidden = 2,   // 隐藏
};

enum class FilmstripPosition : int {
    Bottom = 0, // 底部（横向）
    Top = 1,    // 顶部（横向）
    Left = 2,   // 左侧（竖向）
    Right = 3,  // 右侧（竖向）
};

// Pure native KTUI widget filmstrip controller (zero custom paint / zero custom RenderBox):
// Uses native ktui::Box, ktui::Image, ktui::ScrollView, ktui::HStack/VStack, ktui::ZStack, ktui::Align, ktui::Visibility.
class PhotoFilmstrip {
public:
    static constexpr float kStripThickness = 76.0f;

    explicit PhotoFilmstrip(const CodecRegistry* codecs);
    ~PhotoFilmstrip();

    PhotoFilmstrip(const PhotoFilmstrip&) = delete;
    PhotoFilmstrip& operator=(const PhotoFilmstrip&) = delete;

    void set_on_select_index(std::function<void(int)> cb) { m_on_select_index = std::move(cb); }

    // Updates file list and active index; returns true if the file list changed (caller should rebuild strip widget)
    bool set_items(const std::vector<std::string>& files, int current_index);

    // Updates active index reactively via ktui::State (no widget rebuild needed)
    void set_current_index(int current_index);

    // Enable/disable lazy background thumbnail decoding (off while AutoHide is collapsed or Hidden)
    void set_decoding_enabled(bool enabled);

    // Fast-path: seed a thumbnail directly from an already-decoded main image buffer
    void seed_thumbnail(const std::string& path, const ktui::ImageBuffer& src);

    // Builds a 100% native KTUI viewer subtree combining [canvas_widget] and the native filmstrip widgets.
    [[nodiscard]] ktui::WidgetPtr build_viewer_widget(
        ktui::WidgetPtr canvas_widget,
        bool available,
        FilmstripMode mode,
        FilmstripPosition pos,
        ktui::State<bool>& revealed_state,
        ktui::State<bool>& handle_visible_state);

    void shutdown();

private:
    static std::shared_ptr<ktui::ImageBuffer> build_square_thumbnail(const ktui::ImageBuffer& src,
                                                                     uint32_t target_dim);

    void enqueue_thumbnails_around(int center_index);
    void worker_loop();

    const CodecRegistry* m_codecs{nullptr};
    std::function<void(int)> m_on_select_index;

    std::vector<std::string> m_files;
    ktui::State<int> m_selected_idx{-1};
    bool m_decoding_enabled{false};
    std::vector<std::shared_ptr<ktui::State<std::shared_ptr<ktui::ImageBuffer>>>> m_thumb_states;
    std::vector<std::shared_ptr<ktui::State<std::shared_ptr<ktui::ImageBuffer>>>> m_retired_thumb_states;

    std::mutex m_mtx;
    std::condition_variable m_cv;
    bool m_stop{false};
    uint64_t m_generation{0};
    std::vector<std::pair<size_t, std::string>> m_pending_jobs;
    std::thread m_worker;
};

} // namespace kphoto
