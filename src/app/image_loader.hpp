#pragma once

#include "app/folder_navigator.hpp"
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
#include <utility>
#include <vector>

namespace kphoto {

// Background image decoder + directory scanner + neighbor preload cache.
// Never blocks the UI thread; all callbacks are marshaled onto the UI thread via Application::post_task_if_alive.
class AsyncImageLoader {
public:
    struct Callbacks {
        std::function<void(uint64_t gen, const std::string& path, std::shared_ptr<DecodedImage> img)> on_decoded;
        std::function<void(uint64_t gen, const std::string& path, std::shared_ptr<DecodedImage> full_img)> on_animation_ready;
        std::function<void(uint64_t gen, std::shared_ptr<FolderNavigator> scanned)> on_folder_scanned;
    };

    AsyncImageLoader(const CodecRegistry* codecs, Callbacks callbacks);
    ~AsyncImageLoader();

    AsyncImageLoader(const AsyncImageLoader&) = delete;
    AsyncImageLoader& operator=(const AsyncImageLoader&) = delete;

    // Enqueues an asynchronous load; returns the new monotonic generation token.
    uint64_t request_load(const std::string& path,
                          bool rescan_folder,
                          bool loop_navigation,
                          FolderSortBy sort_by,
                          bool sort_asc,
                          const std::string& preload_next = {},
                          const std::string& preload_prev = {});

    [[nodiscard]] uint64_t current_generation() const noexcept {
        return m_active_gen.load(std::memory_order_acquire);
    }

    void clear_preload_cache();
    void shutdown();

private:
    struct LoadRequest {
        uint64_t generation{0};
        std::string path;
        bool rescan_folder{false};
        bool loop_navigation{true};
        FolderSortBy sort_by{FolderSortBy::Name};
        bool sort_asc{true};
        std::string preload_next;
        std::string preload_prev;
    };

    std::shared_ptr<DecodedImage> take_preloaded(const std::string& path);
    bool has_preloaded(const std::string& path);
    void put_preloaded(const std::string& path, std::shared_ptr<DecodedImage> img);
    void worker_loop();

    const CodecRegistry* m_codecs{nullptr};
    Callbacks m_callbacks;

    std::mutex m_loader_mtx;
    std::condition_variable m_loader_cv;
    bool m_stop{false};
    bool m_has_pending{false};
    LoadRequest m_pending{};
    std::atomic<uint64_t> m_active_gen{0};

    std::mutex m_preload_mtx;
    std::vector<std::pair<std::string, std::shared_ptr<DecodedImage>>> m_preload_cache;

    std::thread m_worker;
};

} // namespace kphoto
