#include "app/folder_navigator.hpp"
#include "app/settings_page.hpp"
#include "app/settings_state.hpp"
#include "codec/codec_registry.hpp"
#include "codec/image_encoder.hpp"
#include "icons.hpp"
#include "kernetile.hpp"
#include "viewer/photo_canvas.hpp"
#include "viewer/photo_chrome.hpp"
#include "viewer/photo_filmstrip.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#if defined(_WIN32)
#include <Windows.h>
#include <shellapi.h>
#endif

namespace {

std::string format_file_size(uint64_t bytes) {
    char buf[48];
    if (bytes >= 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

std::string format_image_info_text(const kphoto::DecodedImage* img, const std::string& full_path) {
    if (!img || !img->ok()) return {};
    std::string out;
    auto add_line = [&](const char* label, const std::string& value) {
        if (value.empty()) return;
        out += label;
        out += ": ";
        out += value;
        out += "\n";
    };

    add_line("文件名称", img->file_name);
    std::string fmt = kphoto::image_format_name(img->format);
    if (!img->codec_name.empty()) {
        fmt += " (" + img->codec_name + ")";
    }
    add_line("图像格式", fmt);

    char dim_buf[64];
    std::snprintf(dim_buf, sizeof(dim_buf), "%u × %u px", img->original_width, img->original_height);
    add_line("分辨率", dim_buf);
    add_line("文件大小", format_file_size(img->file_size_bytes));

    if (img->is_animated()) {
        add_line("动画帧数", std::to_string(img->frame_count()) + " 帧");
    }
    if (img->is_multipage()) {
        add_line("当前页码",
                 "第 " + std::to_string(img->current_page + 1) + " / " + std::to_string(img->page_count()) + " 页");
    }
    if (!img->icc_profile_name.empty()) {
        std::string icc_text = img->icc_profile_name;
        if (img->icc_applied) icc_text += " → sRGB";
        add_line("色彩配置", icc_text);
    }
    add_line("文件路径", full_path);

    if (img->exif.present) {
        out += "\n[EXIF 拍摄信息]\n";
        if (!img->exif.make.empty() || !img->exif.model.empty()) {
            std::string cam = img->exif.model;
            if (!img->exif.make.empty() && cam.find(img->exif.make) == std::string::npos) {
                cam = img->exif.make + (cam.empty() ? "" : (" " + cam));
            }
            add_line("相机型号", cam);
        }
        add_line("拍摄时间", img->exif.date_time);
        add_line("焦距", img->exif.focal_length);
        add_line("光圈", img->exif.f_number);
        add_line("快门速度", img->exif.exposure_time);
        if (img->exif.iso > 0) add_line("ISO", std::to_string(img->exif.iso));
        add_line("处理软件", img->exif.software);
    }
    return out;
}

ktui::WidgetPtr build_info_dialog_content(const kphoto::DecodedImage* img, const std::string& full_path) {
    auto make_row = [](const std::string& label, const std::string& value) -> ktui::WidgetPtr {
        return ktui::HStack {
            ktui::Box {
                ktui::Text(label)
                    .font_size(13.0f)
                    .color(ktui::ThemeContext::current().colors.text_secondary)
            }
            .width(72.0f),
            ktui::Expanded {
                ktui::Text(value)
                    .font_size(13.0f)
                    .color(ktui::ThemeContext::current().colors.text_primary)
            }
        }
        .align_items(ktui::AlignItems::FlexStart)
        .spacing(8.0f);
    };

    std::vector<ktui::WidgetPtr> rows;
    if (!img) {
        rows.push_back(
            ktui::Text("当前尚未打开图片。打开图片后，此处将显示格式、分辨率、文件大小及 EXIF 拍摄参数。")
                .font_size(13.0f)
                .color(ktui::ThemeContext::current().colors.text_secondary)
        );
    } else if (!img->ok()) {
        rows.push_back(
            ktui::Text(std::string("加载失败：") + img->error_message)
                .font_size(13.0f)
                .color(ktui::ThemeContext::current().colors.text_secondary)
        );
    } else {
        rows.push_back(make_row("文件名称", img->file_name));

        std::string fmt = kphoto::image_format_name(img->format);
        if (!img->codec_name.empty()) {
            fmt += " (" + img->codec_name + ")";
        }
        rows.push_back(make_row("图像格式", fmt));

        char dim_buf[64];
        std::snprintf(dim_buf, sizeof(dim_buf), "%u × %u px", img->original_width, img->original_height);
        rows.push_back(make_row("分辨率", dim_buf));
        rows.push_back(make_row("文件大小", format_file_size(img->file_size_bytes)));

        if (img->is_animated()) {
            rows.push_back(make_row("动画帧数", std::to_string(img->frame_count()) + " 帧"));
        }
        if (img->is_multipage()) {
            rows.push_back(make_row("当前页码",
                "第 " + std::to_string(img->current_page + 1) + " / " + std::to_string(img->page_count()) + " 页"));
        }
        if (!img->icc_profile_name.empty()) {
            std::string icc_text = img->icc_profile_name;
            if (img->icc_applied) {
                icc_text += " → sRGB";
            }
            rows.push_back(make_row("色彩配置", icc_text));
        }
        if (!full_path.empty()) {
            rows.push_back(make_row("文件路径", full_path));
        }

        if (img->exif.present) {
            rows.push_back(
                ktui::Box {
                    ktui::Text("EXIF 拍摄信息")
                        .font_size(13.0f)
                        .font_weight(ktui::FontWeight::SemiBold)
                        .color(ktui::ThemeContext::current().colors.text_primary)
                }
                .padding(8.0f, 0.0f, 2.0f, 0.0f)
            );
            if (!img->exif.make.empty() || !img->exif.model.empty()) {
                std::string cam = img->exif.model;
                if (!img->exif.make.empty() && cam.find(img->exif.make) == std::string::npos) {
                    cam = img->exif.make + (cam.empty() ? "" : (" " + cam));
                }
                rows.push_back(make_row("相机型号", cam));
            }
            if (!img->exif.date_time.empty()) rows.push_back(make_row("拍摄时间", img->exif.date_time));
            if (!img->exif.focal_length.empty()) rows.push_back(make_row("焦距", img->exif.focal_length));
            if (!img->exif.f_number.empty()) rows.push_back(make_row("光圈", img->exif.f_number));
            if (!img->exif.exposure_time.empty()) rows.push_back(make_row("快门速度", img->exif.exposure_time));
            if (img->exif.iso > 0) rows.push_back(make_row("ISO", std::to_string(img->exif.iso)));
            if (!img->exif.software.empty()) rows.push_back(make_row("处理软件", img->exif.software));
        }
    }

    return ktui::VStack(std::move(rows))
        .align_items(ktui::AlignItems::Stretch)
        .spacing(8.0f);
}

void reveal_file_in_os(const std::string& utf8_path) {
    if (utf8_path.empty()) return;
#if defined(_WIN32)
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, nullptr, 0);
    if (wlen <= 0) return;
    std::wstring wpath(static_cast<size_t>(wlen - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, wpath.data(), wlen);
    std::wstring args = L"/select,\"" + wpath + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
#endif
}

bool copy_image_to_clipboard(const kphoto::DecodedImage* img) {
    if (!img || !img->ok() || img->is_svg || !img->buffer || !img->buffer->valid()) return false;
#if defined(_WIN32)
    const auto& buf = *img->buffer;
    const uint8_t* src = buf.frames.empty() ? buf.pixels.data() : buf.frames.front().pixels.data();
    const uint32_t w = buf.width;
    const uint32_t h = buf.height;
    if (!src || w == 0 || h == 0) return false;

    const size_t pixel_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
    const size_t total_bytes = sizeof(BITMAPV5HEADER) + pixel_bytes;
    HGLOBAL hmem = ::GlobalAlloc(GMEM_MOVEABLE, total_bytes);
    if (!hmem) return false;
    auto* dst = static_cast<uint8_t*>(::GlobalLock(hmem));
    if (!dst) {
        ::GlobalFree(hmem);
        return false;
    }

    BITMAPV5HEADER hdr{};
    hdr.bV5Size = sizeof(BITMAPV5HEADER);
    hdr.bV5Width = static_cast<LONG>(w);
    hdr.bV5Height = -static_cast<LONG>(h); // top-down
    hdr.bV5Planes = 1;
    hdr.bV5BitCount = 32;
    hdr.bV5Compression = BI_BITFIELDS;
    hdr.bV5SizeImage = static_cast<DWORD>(pixel_bytes);
    hdr.bV5RedMask   = 0x00FF0000u;
    hdr.bV5GreenMask = 0x0000FF00u;
    hdr.bV5BlueMask  = 0x000000FFu;
    hdr.bV5AlphaMask = 0xFF000000u;
    hdr.bV5CSType = LCS_sRGB;
    hdr.bV5Intent = LCS_GM_IMAGES;
    std::memcpy(dst, &hdr, sizeof(hdr));

    uint8_t* px = dst + sizeof(hdr);
    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
    for (size_t i = 0; i < count; ++i) {
        px[i * 4 + 0] = src[i * 4 + 2]; // B
        px[i * 4 + 1] = src[i * 4 + 1]; // G
        px[i * 4 + 2] = src[i * 4 + 0]; // R
        px[i * 4 + 3] = src[i * 4 + 3]; // A
    }
    ::GlobalUnlock(hmem);

    if (!::OpenClipboard(nullptr)) {
        ::GlobalFree(hmem);
        return false;
    }
    ::EmptyClipboard();
    if (!::SetClipboardData(CF_DIBV5, hmem)) {
        ::CloseClipboard();
        ::GlobalFree(hmem);
        return false;
    }
    ::CloseClipboard();
    return true;
#else
    return false;
#endif
}

bool move_file_to_recycle_bin(const std::string& utf8_path) {
    if (utf8_path.empty()) return false;
#if defined(_WIN32)
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, nullptr, 0);
    if (wlen <= 1) return false;
    std::wstring wpath(static_cast<size_t>(wlen + 1), L'\0'); // double-null terminated
    MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, wpath.data(), wlen);
    wpath[static_cast<size_t>(wlen)] = L'\0';

    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = wpath.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return ::SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
#else
    return false;
#endif
}

std::string get_startup_file_arg(int argc, char** argv) {
#if defined(_WIN32)
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        std::string res;
        if (wargc >= 2 && wargv[1] && wargv[1][0] != L'\0') {
            int ulen = WideCharToMultiByte(CP_UTF8, 0, wargv[1], -1, nullptr, 0, nullptr, nullptr);
            if (ulen > 1) {
                res.resize(static_cast<size_t>(ulen - 1));
                WideCharToMultiByte(CP_UTF8, 0, wargv[1], -1, res.data(), ulen, nullptr, nullptr);
            }
        }
        LocalFree(wargv);
        return res;
    }
#endif
    return (argc >= 2 && argv && argv[1]) ? std::string(argv[1]) : std::string{};
}

} // namespace

int main(int argc, char** argv) {
    ktui::Application app;
    app.set_theme(ktui::Theme::dark());

    kphoto::SettingsState settings_state;
    settings_state.app = &app;
    kphoto::load_settings_config(settings_state);

    ktui::WindowDesc desc;
    desc.title = "KPhoto";
    desc.size = {settings_state.window_width, settings_state.window_height};
    desc.min_size = {600.0f, 400.0f};
    desc.decorated = false;
    desc.custom_titlebar = true;

    auto win = app.create_window(desc);
    if (!win) return 1;

    win->set_backdrop(ktui::WindowBackdrop::Mica);
    win->titlebar().set_height(44.0f);
    win->set_extends_content_into_titlebar(true); // Keep native KerneTile - □ × & Snap Layouts, extend content to y=0

    kphoto::CodecRegistry codecs;
    kphoto::FolderNavigator navigator;
    kphoto::ChromeSnapshot snap{};
    settings_state.window = win.get();

    ktui::State<bool> show_top_bar{true};
    ktui::State<bool> show_filmstrip_bar{false};
    ktui::State<bool> show_bottom_bar{true};
    ktui::State<bool> show_viewer{true};
    ktui::State<bool> in_settings_state{false};
    uint64_t info_dialog_overlay_id{0};

    auto canvas = std::make_shared<kphoto::RenderPhotoCanvas>();
    auto filmstrip = std::make_shared<kphoto::RenderPhotoFilmstrip>(&codecs);
    std::shared_ptr<kphoto::RenderPhotoTopBar> top_bar;
    std::shared_ptr<kphoto::RenderPhotoBottomBar> bottom_bar;
    std::string current_path;

    snap.recent_files = settings_state.recent_files;
    snap.filmstrip_open = settings_state.show_filmstrip.get();

    auto update_filmstrip_visibility = [&]() {
        const bool enabled = settings_state.show_filmstrip.get();
        snap.filmstrip_open = enabled;
        const bool visible = enabled && !snap.in_settings && !snap.is_fullscreen && navigator.count() > 1;
        show_filmstrip_bar.set(visible);
    };

    auto sync_chrome = [&]() {
        if (top_bar) top_bar->update(snap);
        if (bottom_bar) bottom_bar->update(snap);
        win->request_redraw();
    };

    auto update_zoom_readout = [&](float zoom_pct) {
        char zbuf[24];
        std::snprintf(zbuf, sizeof(zbuf), "%.0f%%", std::round(zoom_pct));
        snap.zoom_text = zbuf;
        sync_chrome();
    };

    // Background async image loader + folder scanner + neighbor preloader (never blocks UI thread)
    struct LoadRequest {
        uint64_t generation{0};
        std::string path;
        bool rescan_folder{false};
        std::string preload_next;
        std::string preload_prev;
    };
    std::mutex loader_mtx;
    std::condition_variable loader_cv;
    bool loader_stop{false};
    bool has_pending_load{false};
    LoadRequest pending_load{};
    std::atomic<uint64_t> active_load_gen{0};

    // Small neighbor preload cache (up to 3 entries, consumed on hit to avoid mutating shared buffers)
    std::mutex preload_mtx;
    std::vector<std::pair<std::string, std::shared_ptr<kphoto::DecodedImage>>> preload_cache;
    auto take_preloaded = [&](const std::string& path) -> std::shared_ptr<kphoto::DecodedImage> {
        std::lock_guard<std::mutex> lk(preload_mtx);
        for (auto it = preload_cache.begin(); it != preload_cache.end(); ++it) {
            if (it->first == path) {
                auto img = std::move(it->second);
                preload_cache.erase(it);
                return img;
            }
        }
        return nullptr;
    };
    auto has_preloaded = [&](const std::string& path) -> bool {
        std::lock_guard<std::mutex> lk(preload_mtx);
        for (const auto& kv : preload_cache) {
            if (kv.first == path) return true;
        }
        return false;
    };
    auto put_preloaded = [&](const std::string& path, std::shared_ptr<kphoto::DecodedImage> img) {
        if (path.empty() || !img || !img->ok()) return;
        std::lock_guard<std::mutex> lk(preload_mtx);
        for (auto& kv : preload_cache) {
            if (kv.first == path) {
                kv.second = std::move(img);
                return;
            }
        }
        if (preload_cache.size() >= 3) {
            preload_cache.erase(preload_cache.begin());
        }
        preload_cache.emplace_back(path, std::move(img));
    };
    auto clear_preload_cache = [&]() {
        std::lock_guard<std::mutex> lk(preload_mtx);
        preload_cache.clear();
    };

    // Slideshow timer state (0% CPU when inactive)
    std::mutex slideshow_mtx;
    std::condition_variable slideshow_cv;
    bool slideshow_stop{false};
    bool slideshow_active{false};
    uint64_t slideshow_reset_seq{0};
    auto slideshow_interval_ms = [&]() -> int {
        static constexpr int kIntervalsMs[4] = {2000, 3000, 5000, 10000};
        const int idx = std::clamp(settings_state.slideshow_interval_idx.get(), 0, 3);
        return kIntervalsMs[idx];
    };
    auto set_slideshow_active = [&](bool active) {
        if (active && navigator.count() <= 1) active = false;
        {
            std::lock_guard<std::mutex> lk(slideshow_mtx);
            slideshow_active = active;
            ++slideshow_reset_seq;
        }
        slideshow_cv.notify_all();
        if (snap.slideshow_active != active) {
            snap.slideshow_active = active;
            sync_chrome();
        }
    };
    auto reset_slideshow_timer = [&]() {
        std::lock_guard<std::mutex> lk(slideshow_mtx);
        if (!slideshow_active) return;
        ++slideshow_reset_seq;
        slideshow_cv.notify_all();
    };

    // Animation ticker wakeup state (0% CPU when viewing static images)
    std::mutex anim_mtx;
    std::condition_variable anim_cv;
    bool anim_stop{false};
    bool anim_active{false};
    auto set_anim_active = [&](bool active) {
        {
            std::lock_guard<std::mutex> lk(anim_mtx);
            if (anim_active == active) return;
            anim_active = active;
        }
        anim_cv.notify_one();
    };

    auto extract_file_name = [](const std::string& p) -> std::string {
        const size_t pos = p.find_last_of("\\/");
        return (pos == std::string::npos) ? p : p.substr(pos + 1);
    };

    std::thread loader_thread([&]() {
        for (;;) {
            LoadRequest req;
            {
                std::unique_lock<std::mutex> lk(loader_mtx);
                loader_cv.wait(lk, [&]() { return loader_stop || has_pending_load; });
                if (loader_stop) break;
                req = std::move(pending_load);
                has_pending_load = false;
            }
            if (req.generation != active_load_gen.load(std::memory_order_acquire)) continue;

            // Phase 1: Decode image on worker thread (or consume preloaded hit) and deliver immediately
            auto decoded = take_preloaded(req.path);
            if (!decoded) {
                decoded = std::make_shared<kphoto::DecodedImage>(codecs.decode_file(req.path));
            }
            if (req.generation != active_load_gen.load(std::memory_order_acquire)) continue;

            const uint64_t gen = req.generation;
            const std::string loaded_path = req.path;
            ktui::Application::post_task_if_alive([&, gen, loaded_path, decoded]() {
                if (gen != active_load_gen.load(std::memory_order_acquire)) return;
                current_path = loaded_path;
                canvas->set_image(decoded);

                const bool ok = decoded->ok();
                snap.has_image = ok;
                snap.can_navigate = (navigator.count() > 1);
                snap.can_rotate = (ok && !decoded->is_svg);
                snap.file_name = decoded->file_name.empty() ? "KPhoto" : decoded->file_name;
                if (ok) {
                    char dbuf[48];
                    std::snprintf(dbuf, sizeof(dbuf), "%u × %u", decoded->original_width, decoded->original_height);
                    snap.dimensions_text = dbuf;
                    snap.is_multipage = decoded->is_multipage();
                    if (snap.is_multipage) {
                        snap.page_text = "第 " + std::to_string(decoded->current_page + 1) + " / " + std::to_string(decoded->page_count()) + " 页";
                    } else {
                        snap.page_text.clear();
                    }
                    kphoto::add_recent_file(settings_state, loaded_path);
                    snap.recent_files = settings_state.recent_files;
                    if (!decoded->is_svg && decoded->buffer && decoded->buffer->valid()) {
                        filmstrip->seed_thumbnail(loaded_path, *decoded->buffer);
                    }
                } else {
                    snap.dimensions_text.clear();
                    snap.is_multipage = false;
                    snap.page_text.clear();
                }
                if (navigator.count() > 1) {
                    snap.index_text = std::to_string(navigator.current_index() + 1) + " / " + std::to_string(navigator.count());
                    filmstrip->set_current_index(navigator.current_index());
                } else {
                    snap.index_text.clear();
                }
                update_filmstrip_visibility();
                set_anim_active(ok && decoded->is_animated());
                update_zoom_readout(canvas->current_zoom_percent());
            });

            // Phase 2: Scan sibling folder in background after image is already visible
            std::string preload_next = req.preload_next;
            std::string preload_prev = req.preload_prev;
            if (req.rescan_folder) {
                auto scanned = std::make_shared<kphoto::FolderNavigator>();
                scanned->set_loop_navigation(settings_state.loop_navigation.get());
                scanned->scan_for_file(req.path);
                if (req.generation != active_load_gen.load(std::memory_order_acquire)) continue;
                preload_next = scanned->peek(1);
                preload_prev = scanned->peek(-1);
                ktui::Application::post_task_if_alive([&, gen, scanned]() {
                    if (gen != active_load_gen.load(std::memory_order_acquire)) return;
                    navigator = std::move(*scanned);
                    navigator.set_loop_navigation(settings_state.loop_navigation.get());
                    snap.can_navigate = (navigator.count() > 1);
                    if (navigator.count() > 1) {
                        snap.index_text = std::to_string(navigator.current_index() + 1) + " / " + std::to_string(navigator.count());
                    } else {
                        snap.index_text.clear();
                    }
                    filmstrip->set_items(navigator.files(), navigator.current_index());
                    update_filmstrip_visibility();
                    sync_chrome();
                });
            }

            // Phase 3: Opportunistically preload immediate neighbor images while idle
            const std::string neighbors[2] = {preload_next, preload_prev};
            for (const auto& nb : neighbors) {
                if (nb.empty() || nb == req.path) continue;
                if (req.generation != active_load_gen.load(std::memory_order_acquire)) break;
                {
                    std::lock_guard<std::mutex> lk(loader_mtx);
                    if (loader_stop || has_pending_load) break;
                }
                if (has_preloaded(nb)) continue;
                auto pre = std::make_shared<kphoto::DecodedImage>(codecs.decode_file(nb));
                if (pre && pre->ok()) {
                    put_preloaded(nb, std::move(pre));
                }
            }
        }
    });

    auto open_image_file = [&](const std::string& path, bool rescan_folder) {
        if (path.empty()) return;
        if (rescan_folder) {
            clear_preload_cache();
            set_slideshow_active(false);
        } else {
            reset_slideshow_timer();
        }
        const uint64_t gen = active_load_gen.fetch_add(1, std::memory_order_acq_rel) + 1;
        const std::string fname = extract_file_name(path);
        snap.file_name = fname.empty() ? "KPhoto" : fname;
        if (!canvas->image()) {
            canvas->set_loading(true, snap.file_name);
        }
        sync_chrome();
        {
            std::lock_guard<std::mutex> lk(loader_mtx);
            pending_load = LoadRequest{
                gen,
                path,
                rescan_folder,
                rescan_folder ? std::string{} : navigator.peek(1),
                rescan_folder ? std::string{} : navigator.peek(-1)
            };
            has_pending_load = true;
        }
        loader_cv.notify_one();
    };

    auto trigger_open_dialog = [&]() {
        ktui::FileDialogOptions opt{};
        opt.kind = ktui::FileDialogKind::OpenFile;
        opt.title = "打开图像 - KPhoto";
        opt.filters = kphoto::CodecRegistry::file_dialog_filters();
        ktui::FileDialog::open_file(opt, [&](const ktui::FileDialogResult& res) {
            if (res.accepted && !res.paths.empty()) {
                open_image_file(res.first_path(), true);
            }
        });
    };

    canvas->set_on_zoom_changed([&](float z) {
        update_zoom_readout(z);
    });
    canvas->set_on_open_requested(trigger_open_dialog);
    canvas->set_on_edge_hover([&](bool near_bottom) {
        if (win->is_fullscreen()) {
            show_bottom_bar.set(near_bottom);
            win->request_redraw();
        }
    });
    canvas->set_on_navigate_step([&](int delta) {
        if (delta < 0 && navigator.has_prev()) {
            open_image_file(navigator.step(-1), false);
        } else if (delta > 0 && navigator.has_next()) {
            open_image_file(navigator.step(1), false);
        }
    });

    settings_state.on_chrome_sync = [&]() {
        snap.is_dark = settings_state.is_dark.get();
        snap.always_on_top = settings_state.always_on_top.get();
        sync_chrome();
    };
    settings_state.on_viewer_settings_changed = [&]() {
        canvas->set_transparent_bg_style(static_cast<kphoto::TransparentBgStyle>(settings_state.transparent_bg_idx.get()));
        canvas->set_wheel_behavior(static_cast<kphoto::WheelBehavior>(settings_state.wheel_behavior_idx.get()));
        canvas->set_upscale_small_images(settings_state.upscale_small_images.get());
        navigator.set_loop_navigation(settings_state.loop_navigation.get());
        update_filmstrip_visibility();
        reset_slideshow_timer();
        sync_chrome();
    };

    filmstrip->set_on_select_index([&](int idx) {
        if (idx >= 0 && idx < static_cast<int>(navigator.count()) && idx != navigator.current_index()) {
            open_image_file(navigator.jump_to(idx), false);
        }
    });

    kphoto::ChromeActions actions;
    actions.on_open = trigger_open_dialog;
    actions.on_open_recent = [&](const std::string& path) {
        open_image_file(path, true);
    };
    actions.on_clear_recent = [&]() {
        kphoto::clear_recent_files(settings_state);
        snap.recent_files.clear();
        sync_chrome();
    };
    actions.on_toggle_filmstrip = [&](bool on) {
        settings_state.show_filmstrip.set(on);
        kphoto::save_settings_config(settings_state);
        update_filmstrip_visibility();
        sync_chrome();
    };
    actions.on_prev = [&]() {
        if (navigator.has_prev()) open_image_file(navigator.step(-1), false);
    };
    actions.on_next = [&]() {
        if (navigator.has_next()) open_image_file(navigator.step(1), false);
    };
    auto step_tiff_page = [&](int delta) {
        if (!canvas->step_page(delta)) return;
        if (canvas->image() && canvas->image()->ok()) {
            char dbuf[48];
            std::snprintf(dbuf, sizeof(dbuf), "%u × %u", canvas->image()->original_width, canvas->image()->original_height);
            snap.dimensions_text = dbuf;
            snap.page_text = "第 " + std::to_string(canvas->image()->current_page + 1) + " / " + std::to_string(canvas->image()->page_count()) + " 页";
            sync_chrome();
        }
    };
    actions.on_prev_page = [&]() { step_tiff_page(-1); };
    actions.on_next_page = [&]() { step_tiff_page(1); };
    actions.on_zoom_out = [&]() { canvas->zoom_out(); };
    actions.on_zoom_in = [&]() { canvas->zoom_in(); };
    actions.on_zoom_fit = [&]() { canvas->zoom_fit(); };
    actions.on_zoom_set_percent = [&](float pct) { canvas->zoom_set_percent(pct); };
    actions.on_rotate_left = [&]() {
        canvas->rotate_90(false);
        if (canvas->image() && canvas->image()->ok()) {
            char dbuf[48];
            std::snprintf(dbuf, sizeof(dbuf), "%u × %u", canvas->image()->original_width, canvas->image()->original_height);
            snap.dimensions_text = dbuf;
            sync_chrome();
        }
    };
    actions.on_rotate_right = [&]() {
        canvas->rotate_90(true);
        if (canvas->image() && canvas->image()->ok()) {
            char dbuf[48];
            std::snprintf(dbuf, sizeof(dbuf), "%u × %u", canvas->image()->original_width, canvas->image()->original_height);
            snap.dimensions_text = dbuf;
            sync_chrome();
        }
    };
    actions.on_flip_horizontal = [&]() {
        canvas->flip(true);
        win->request_redraw();
    };
    actions.on_flip_vertical = [&]() {
        canvas->flip(false);
        win->request_redraw();
    };
    actions.on_toggle_slideshow = [&]() {
        set_slideshow_active(!snap.slideshow_active);
    };
    actions.on_save_as = [&]() {
        const auto img = canvas->image();
        if (!img || !img->ok() || img->is_svg || !img->buffer || !img->buffer->valid()) return;

        ktui::FileDialogOptions opt{};
        opt.kind = ktui::FileDialogKind::SaveFile;
        opt.title = "另存为 - KPhoto";
        opt.filters = {
            {"PNG 图像", "*.png"},
            {"BMP 位图", "*.bmp"},
        };
        if (!current_path.empty()) {
            const size_t sep = current_path.find_last_of("\\/");
            if (sep != std::string::npos) {
                opt.default_dir = current_path.substr(0, sep);
            }
            std::string stem = (sep == std::string::npos) ? current_path : current_path.substr(sep + 1);
            const size_t dot = stem.find_last_of('.');
            if (dot != std::string::npos && dot > 0) {
                stem = stem.substr(0, dot);
            }
            opt.default_name = stem + ".png";
        } else {
            opt.default_name = "image.png";
        }

        ktui::FileDialog::save_file(opt, [img](const ktui::FileDialogResult& res) {
            if (!res.accepted || res.paths.empty()) return;
            std::string err;
            (void)kphoto::save_image_to_file(*img->buffer, res.first_path(), &err);
        });
    };
    actions.on_copy_image = [&]() {
        copy_image_to_clipboard(canvas->image().get());
    };
    actions.on_delete_file = [&]() {
        if (current_path.empty()) return;
        if (!move_file_to_recycle_bin(current_path)) return;
        clear_preload_cache();
        const std::string next = navigator.remove_current();
        filmstrip->set_items(navigator.files(), navigator.current_index());
        update_filmstrip_visibility();
        if (!next.empty()) {
            if (navigator.count() <= 1) set_slideshow_active(false);
            open_image_file(next, false);
        } else {
            set_slideshow_active(false);
            current_path.clear();
            canvas->set_image(nullptr);
            set_anim_active(false);
            snap.has_image = false;
            snap.can_navigate = false;
            snap.can_rotate = false;
            snap.is_multipage = false;
            snap.file_name = "KPhoto";
            snap.dimensions_text.clear();
            snap.index_text.clear();
            snap.page_text.clear();
            snap.zoom_text = "100%";
            sync_chrome();
        }
    };
    auto close_info_dialog = [&]() {
        if (info_dialog_overlay_id != 0) {
            win->hide_overlay(info_dialog_overlay_id);
            info_dialog_overlay_id = 0;
        }
        if (snap.info_open) {
            snap.info_open = false;
            sync_chrome();
        }
    };

    actions.on_toggle_info = [&](bool on) {
        if (!on || info_dialog_overlay_id != 0) {
            close_info_dialog();
            return;
        }
        snap.info_open = true;
        sync_chrome();

        auto img_ptr = canvas->image();
        const std::string info_copy_text = format_image_info_text(img_ptr.get(), current_path);

        auto dlg = ktui::ContentDialog("图片信息")
            .child(build_info_dialog_content(img_ptr.get(), current_path))
            .close_button("关闭")
            .width(440.0f)
            .dismiss_on_outside_click(true)
            .on_result([&, info_copy_text](ktui::ContentDialogResult res) {
                if (res == ktui::ContentDialogResult::Primary && !info_copy_text.empty()) {
                    ktui::Clipboard::set_text(info_copy_text);
                }
                info_dialog_overlay_id = 0;
                snap.info_open = false;
                sync_chrome();
            });
        if (!info_copy_text.empty()) {
            dlg.primary_button("复制信息");
        }
        info_dialog_overlay_id = dlg.show(win.get());
        if (info_dialog_overlay_id == 0) {
            snap.info_open = false;
            sync_chrome();
        }
    };
    actions.on_toggle_fullscreen = [&](bool on) {
        win->set_fullscreen(on);
        const bool fs = win->is_fullscreen();
        snap.is_fullscreen = fs;
        win->set_show_titlebar(!fs);
        show_top_bar.set(!fs);
        show_bottom_bar.set(!fs);
        update_filmstrip_visibility();
        if (fs) {
            close_info_dialog();
        }
        canvas->set_fullscreen_mode(fs);
        sync_chrome();
    };
    actions.on_copy_path = [&]() {
        if (!current_path.empty()) ktui::Clipboard::set_text(current_path);
    };
    actions.on_reveal_in_explorer = [&]() {
        reveal_file_in_os(current_path);
    };
    auto set_settings_page = [&](bool open) {
        if (snap.in_settings == open) return;
        if (open) {
            set_slideshow_active(false);
            close_info_dialog();
        }
        if (open && win->is_fullscreen()) {
            win->set_fullscreen(false);
            win->set_show_titlebar(true);
            canvas->set_fullscreen_mode(false);
            snap.is_fullscreen = false;
        }
        snap.in_settings = open;
        in_settings_state.set(open);
        show_viewer.set(!open);
        show_top_bar.set(true);
        show_bottom_bar.set(!open);
        update_filmstrip_visibility();
        sync_chrome();
    };

    actions.on_open_settings = [&]() { set_settings_page(true); };
    actions.on_close_settings = [&]() { set_settings_page(false); };

    top_bar = std::make_shared<kphoto::RenderPhotoTopBar>(actions);
    bottom_bar = std::make_shared<kphoto::RenderPhotoBottomBar>(actions);
    kphoto::apply_all_settings(settings_state);
    top_bar->update(snap);
    bottom_bar->update(snap);

    win->on_resize([&](ktui::Vec2 sz) {
        const bool fs = win->is_fullscreen();
        if (!fs && sz.x >= 600.0f && sz.y >= 400.0f) {
            settings_state.window_width = sz.x;
            settings_state.window_height = sz.y;
        }
        if (snap.is_fullscreen != fs) {
            snap.is_fullscreen = fs;
            win->set_show_titlebar(!fs);
            show_top_bar.set(!fs);
            show_bottom_bar.set(!fs);
            update_filmstrip_visibility();
            canvas->set_fullscreen_mode(fs);
            sync_chrome();
        }
    });

    // Native caption drag over empty top bar area (disabled in pure-image fullscreen)
    win->set_custom_hit_test([w = win.get(), top_bar](ktui::PointF p) -> ktui::TitlebarHitTest {
        if (w->is_fullscreen()) return ktui::TitlebarHitTest::Client;
        if (p.y >= 0.0f && p.y < 44.0f) {
            if (top_bar && top_bar->is_interactive_at(p)) {
                return ktui::TitlebarHitTest::Client;
            }
            return ktui::TitlebarHitTest::Caption;
        }
        return ktui::TitlebarHitTest::Client;
    });

    win->on_files_dropped([&](const std::vector<std::string>& files, ktui::PointF) {
        if (!files.empty()) {
            open_image_file(files.front(), true);
        }
    });

    auto& fm = win->focus_manager();
    fm.register_shortcut({ktui::LogicalKey::arrow_left}, [&]() {
        if (navigator.has_prev()) { open_image_file(navigator.step(-1), false); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::arrow_right}, [&]() {
        if (navigator.has_next()) { open_image_file(navigator.step(1), false); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::home}, [&]() {
        if (!snap.in_settings && navigator.count() > 1 && navigator.current_index() != 0) {
            open_image_file(navigator.jump_first(), false);
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::end}, [&]() {
        if (!snap.in_settings && navigator.count() > 1 &&
            navigator.current_index() != static_cast<int>(navigator.count()) - 1) {
            open_image_file(navigator.jump_last(), false);
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::f5}, [&]() {
        if (!snap.in_settings && navigator.count() > 1) {
            actions.on_toggle_slideshow();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::space}, [&]() {
        if (!snap.in_settings && (snap.slideshow_active || navigator.count() > 1)) {
            actions.on_toggle_slideshow();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('s'), true}, [&]() {
        if (!snap.in_settings && snap.can_rotate) {
            actions.on_save_as();
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::page_up}, [&]() {
        if (snap.is_multipage) { actions.on_prev_page(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::page_down}, [&]() {
        if (snap.is_multipage) { actions.on_next_page(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('o'), true}, [&]() {
        trigger_open_dialog();
        return true;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('l'), true}, [&]() {
        if (snap.can_rotate) { actions.on_rotate_left(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('r'), true}, [&]() {
        if (snap.can_rotate) { actions.on_rotate_right(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('h')}, [&]() {
        if (!snap.in_settings && snap.can_rotate) { actions.on_flip_horizontal(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('v')}, [&]() {
        if (!snap.in_settings && snap.can_rotate) { actions.on_flip_vertical(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('c'), true}, [&]() {
        if (!snap.in_settings && snap.can_rotate) { actions.on_copy_image(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::del}, [&]() {
        if (!snap.in_settings && snap.has_image) { actions.on_delete_file(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('0')}, [&]() {
        if (snap.has_image) { canvas->zoom_fit(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('1')}, [&]() {
        if (snap.has_image) { canvas->zoom_set_percent(100.0f); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('=')}, [&]() {
        if (snap.has_image) { canvas->zoom_in(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('-')}, [&]() {
        if (snap.has_image) { canvas->zoom_out(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('c'), true, true}, [&]() {
        if (snap.has_image) { actions.on_copy_path(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('e'), true, true}, [&]() {
        if (snap.has_image) { actions.on_reveal_in_explorer(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey(','), true}, [&]() {
        set_settings_page(!snap.in_settings);
        return true;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('i')}, [&]() {
        if (!snap.in_settings) { actions.on_toggle_info(!snap.info_open); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('t')}, [&]() {
        if (!snap.in_settings && navigator.count() > 1) {
            actions.on_toggle_filmstrip(!settings_state.show_filmstrip.get());
            return true;
        }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::f11}, [&]() {
        if (!snap.in_settings) { actions.on_toggle_fullscreen(!win->is_fullscreen()); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::escape}, [&]() {
        if (snap.slideshow_active) {
            set_slideshow_active(false);
            return true;
        }
        if (info_dialog_overlay_id != 0) {
            close_info_dialog();
            return true;
        }
        if (snap.in_settings) {
            set_settings_page(false);
            return true;
        }
        if (win->is_fullscreen()) {
            actions.on_toggle_fullscreen(false);
            return true;
        }
        return false;
    });

    ktui::WidgetPtr top_bar_w = ktui::Visibility {
        std::make_shared<kphoto::SharedNodeWidget<kphoto::RenderPhotoTopBar>>(top_bar)
    }.visible(true).bind(&ktui::RenderVisibility::set_visible, show_top_bar);
    ktui::WidgetPtr canvas_w = std::make_shared<kphoto::PhotoCanvasWidget>(canvas);
    ktui::WidgetPtr filmstrip_w = ktui::Visibility {
        std::make_shared<kphoto::SharedNodeWidget<kphoto::RenderPhotoFilmstrip>>(filmstrip)
    }.visible(false).bind(&ktui::RenderVisibility::set_visible, show_filmstrip_bar);
    ktui::WidgetPtr bottom_bar_w = ktui::Visibility {
        std::make_shared<kphoto::SharedNodeWidget<kphoto::RenderPhotoBottomBar>>(bottom_bar)
    }.visible(true).bind(&ktui::RenderVisibility::set_visible, show_bottom_bar);

    ktui::WidgetPtr viewer_page = ktui::Visibility {
        std::move(canvas_w)
    }.visible(true).bind(&ktui::RenderVisibility::set_visible, show_viewer);

    ktui::WidgetPtr settings_page = ktui::Visibility {
        kphoto::build_settings_page(settings_state)
    }.visible(false).bind(&ktui::RenderVisibility::set_visible, in_settings_state);

    win->set_content(
        ktui::VStack {
            std::move(top_bar_w),
            ktui::Expanded {
                ktui::ZStack {
                    std::move(viewer_page),
                    std::move(settings_page)
                }
                .fit(ktui::StackFit::Expand)
            },
            std::move(filmstrip_w),
            std::move(bottom_bar_w)
        }
        .align_items(ktui::AlignItems::Stretch)
        .spacing(0.0f)
    );

    std::thread anim_ticker([&]() {
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(anim_mtx);
                anim_cv.wait(lk, [&]() { return anim_stop || anim_active; });
                if (anim_stop) break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            {
                std::lock_guard<std::mutex> lk(anim_mtx);
                if (anim_stop || !anim_active) continue;
            }
            ktui::Application::post_task_if_alive([&]() {
                if (canvas->tick_animation()) {
                    win->request_redraw();
                }
            });
        }
    });

    std::thread slideshow_thread([&]() {
        for (;;) {
            uint64_t seq = 0;
            int wait_ms = 3000;
            {
                std::unique_lock<std::mutex> lk(slideshow_mtx);
                slideshow_cv.wait(lk, [&]() { return slideshow_stop || slideshow_active; });
                if (slideshow_stop) break;
                seq = slideshow_reset_seq;
                wait_ms = slideshow_interval_ms();
                const bool interrupted = slideshow_cv.wait_for(
                    lk,
                    std::chrono::milliseconds(wait_ms),
                    [&]() { return slideshow_stop || !slideshow_active || slideshow_reset_seq != seq; });
                if (slideshow_stop) break;
                if (interrupted || !slideshow_active) continue;
            }
            ktui::Application::post_task_if_alive([&]() {
                if (!snap.slideshow_active || snap.in_settings) return;
                if (navigator.has_next()) {
                    open_image_file(navigator.step(1), false);
                } else {
                    set_slideshow_active(false);
                }
            });
        }
    });

    const std::string startup_file = get_startup_file_arg(argc, argv);
    if (!startup_file.empty()) {
        open_image_file(startup_file, true);
    }

    win->show();
    const int rc = app.run();
    kphoto::save_settings_config(settings_state);
    filmstrip->shutdown();

    {
        std::lock_guard<std::mutex> lk(slideshow_mtx);
        slideshow_stop = true;
    }
    slideshow_cv.notify_all();
    if (slideshow_thread.joinable()) slideshow_thread.join();

    {
        std::lock_guard<std::mutex> lk(anim_mtx);
        anim_stop = true;
    }
    anim_cv.notify_all();
    if (anim_ticker.joinable()) anim_ticker.join();

    {
        std::lock_guard<std::mutex> lk(loader_mtx);
        loader_stop = true;
    }
    loader_cv.notify_all();
    if (loader_thread.joinable()) loader_thread.join();
    return rc;
}
