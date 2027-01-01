#include "app/image_loader.hpp"

namespace kphoto {

AsyncImageLoader::AsyncImageLoader(const CodecRegistry* codecs, Callbacks callbacks)
    : m_codecs(codecs), m_callbacks(std::move(callbacks)) {
    m_worker = std::thread([this]() { worker_loop(); });
}

AsyncImageLoader::~AsyncImageLoader() {
    shutdown();
}

void AsyncImageLoader::shutdown() {
    {
        std::lock_guard<std::mutex> lk(m_loader_mtx);
        if (m_stop) return;
        m_stop = true;
    }
    m_loader_cv.notify_all();
    if (m_worker.joinable()) {
        m_worker.join();
    }
    clear_preload_cache();
}

uint64_t AsyncImageLoader::request_load(const std::string& path,
                                        bool rescan_folder,
                                        bool loop_navigation,
                                        FolderSortBy sort_by,
                                        bool sort_asc,
                                        const std::string& preload_next,
                                        const std::string& preload_prev) {
    if (rescan_folder) {
        clear_preload_cache();
    }
    const uint64_t gen = m_active_gen.fetch_add(1, std::memory_order_acq_rel) + 1;
    {
        std::lock_guard<std::mutex> lk(m_loader_mtx);
        m_pending = LoadRequest{
            gen,
            path,
            rescan_folder,
            loop_navigation,
            sort_by,
            sort_asc,
            preload_next,
            preload_prev
        };
        m_has_pending = true;
    }
    m_loader_cv.notify_one();
    return gen;
}

void AsyncImageLoader::clear_preload_cache() {
    std::lock_guard<std::mutex> lk(m_preload_mtx);
    m_preload_cache.clear();
}

std::shared_ptr<DecodedImage> AsyncImageLoader::take_preloaded(const std::string& path) {
    std::lock_guard<std::mutex> lk(m_preload_mtx);
    for (auto it = m_preload_cache.begin(); it != m_preload_cache.end(); ++it) {
        if (it->first == path) {
            auto img = std::move(it->second);
            m_preload_cache.erase(it);
            return img;
        }
    }
    return nullptr;
}

bool AsyncImageLoader::has_preloaded(const std::string& path) {
    std::lock_guard<std::mutex> lk(m_preload_mtx);
    for (const auto& kv : m_preload_cache) {
        if (kv.first == path) return true;
    }
    return false;
}

void AsyncImageLoader::put_preloaded(const std::string& path, std::shared_ptr<DecodedImage> img) {
    if (path.empty() || !img || !img->ok()) return;
    std::lock_guard<std::mutex> lk(m_preload_mtx);
    for (auto& kv : m_preload_cache) {
        if (kv.first == path) {
            kv.second = std::move(img);
            return;
        }
    }
    if (m_preload_cache.size() >= 3) {
        m_preload_cache.erase(m_preload_cache.begin());
    }
    m_preload_cache.emplace_back(path, std::move(img));
}

void AsyncImageLoader::worker_loop() {
    for (;;) {
        LoadRequest req;
        {
            std::unique_lock<std::mutex> lk(m_loader_mtx);
            m_loader_cv.wait(lk, [this]() { return m_stop || m_has_pending; });
            if (m_stop) break;
            req = std::move(m_pending);
            m_has_pending = false;
        }
        if (!m_codecs || req.generation != m_active_gen.load(std::memory_order_acquire)) continue;

        // Phase 1: Decode image (or consume preloaded cache hit) and deliver immediately
        const uint64_t gen = req.generation;
        const std::string loaded_path = req.path;
        std::vector<uint8_t> deferred_gif_bytes;
        std::string deferred_gif_name;

        auto decoded = take_preloaded(req.path);
        if (!decoded) {
            std::vector<uint8_t> raw_bytes;
            const size_t slash = req.path.find_last_of("\\/");
            const std::string fname = (slash == std::string::npos) ? req.path : req.path.substr(slash + 1);
            const size_t dot = fname.find_last_of('.');
            std::string ext;
            if (dot != std::string::npos) {
                ext = fname.substr(dot + 1);
                for (char& c : ext) {
                    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
                }
            }

            if (read_file_bytes(req.path, raw_bytes)) {
                const ImageFormat fmt = detect_image_format(raw_bytes, ext);
                DecodeOptions opt{};
                opt.cancel_token = &m_active_gen;
                opt.cancel_expected = gen;
                if (fmt == ImageFormat::Gif) {
                    // Instant Frame-0 preview (< 2ms), then decode remaining frames in background
                    opt.first_frame_only = true;
                    auto first = std::make_shared<DecodedImage>(m_codecs->decode_memory(raw_bytes, fname, opt));
                    first->file_path = req.path;
                    first->file_name = fname;
                    first->file_size_bytes = raw_bytes.size();
                    decoded = std::move(first);
                    deferred_gif_bytes = std::move(raw_bytes);
                    deferred_gif_name = fname;
                } else {
                    auto img = std::make_shared<DecodedImage>(m_codecs->decode_memory(raw_bytes, fname, opt));
                    img->file_path = req.path;
                    img->file_name = fname;
                    img->file_size_bytes = raw_bytes.size();
                    decoded = std::move(img);
                }
            } else {
                decoded = std::make_shared<DecodedImage>();
                decoded->file_path = req.path;
                decoded->file_name = fname;
                decoded->error_message = "无法读取文件（路径不存在、无权限或超过 256 MB 上限）";
            }
        }
        if (req.generation != m_active_gen.load(std::memory_order_acquire)) continue;

        if (m_callbacks.on_decoded) {
            auto cb = m_callbacks.on_decoded;
            ktui::Application::post_task_if_alive([cb, gen, loaded_path, decoded]() {
                cb(gen, loaded_path, decoded);
            });
        }

        // Phase 1b: For GIFs, decode all animation frames in background and seamlessly upgrade
        if (!deferred_gif_bytes.empty() && decoded && decoded->ok() &&
            req.generation == m_active_gen.load(std::memory_order_acquire)) {
            DecodeOptions full_opt{};
            full_opt.first_frame_only = false;
            full_opt.cancel_token = &m_active_gen;
            full_opt.cancel_expected = gen;
            auto full = std::make_shared<DecodedImage>(
                m_codecs->decode_memory(deferred_gif_bytes, deferred_gif_name, full_opt));
            full->file_path = loaded_path;
            full->file_name = deferred_gif_name;
            full->file_size_bytes = deferred_gif_bytes.size();
            deferred_gif_bytes.clear();
            deferred_gif_bytes.shrink_to_fit();

            if (full->ok() && full->is_animated() &&
                req.generation == m_active_gen.load(std::memory_order_acquire) &&
                m_callbacks.on_animation_ready) {
                auto cb = m_callbacks.on_animation_ready;
                ktui::Application::post_task_if_alive([cb, gen, loaded_path, full]() {
                    cb(gen, loaded_path, full);
                });
            }
        }

        // Phase 2: Scan sibling folder in background after image is already visible
        std::string preload_next = req.preload_next;
        std::string preload_prev = req.preload_prev;
        if (req.rescan_folder) {
            auto scanned = std::make_shared<FolderNavigator>();
            scanned->set_loop_navigation(req.loop_navigation);
            scanned->set_sort(req.sort_by, req.sort_asc);
            scanned->scan_for_file(req.path);
            if (req.generation != m_active_gen.load(std::memory_order_acquire)) continue;
            preload_next = scanned->peek(1);
            preload_prev = scanned->peek(-1);
            if (m_callbacks.on_folder_scanned) {
                auto cb = m_callbacks.on_folder_scanned;
                ktui::Application::post_task_if_alive([cb, gen, scanned]() {
                    cb(gen, scanned);
                });
            }
        }

        // Phase 3: Opportunistically preload immediate neighbor images while idle
        const std::string neighbors[2] = {preload_next, preload_prev};
        for (const auto& nb : neighbors) {
            if (nb.empty() || nb == req.path) continue;
            if (req.generation != m_active_gen.load(std::memory_order_acquire)) break;
            {
                std::lock_guard<std::mutex> lk(m_loader_mtx);
                if (m_stop || m_has_pending) break;
            }
            if (has_preloaded(nb)) continue;
            DecodeOptions pre_opt{};
            pre_opt.cancel_token = &m_active_gen;
            pre_opt.cancel_expected = gen;
            auto pre = std::make_shared<DecodedImage>(m_codecs->decode_file(nb, pre_opt));
            if (pre && pre->ok()) {
                put_preloaded(nb, std::move(pre));
            }
        }
    }
}

} // namespace kphoto
