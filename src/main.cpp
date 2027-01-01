#include "app/folder_navigator.hpp"
#include "codec/codec_registry.hpp"
#include "command_bar.hpp"
#include "icons.hpp"
#include "kernetile.hpp"
#include "viewer/photo_canvas.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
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

std::string build_info_text(const kphoto::DecodedImage& img) {
    if (!img.ok()) {
        return std::string("加载失败：") + img.error_message;
    }
    std::string out;
    out += "文件：" + img.file_name + "\n";
    out += "格式：" + std::string(kphoto::image_format_name(img.format));
    if (!img.codec_name.empty()) {
        out += " (" + img.codec_name + ")";
    }
    out += "\n";

    char dim_buf[64];
    std::snprintf(dim_buf, sizeof(dim_buf), "%u × %u px", img.original_width, img.original_height);
    out += std::string("尺寸：") + dim_buf + "\n";
    out += "大小：" + format_file_size(img.file_size_bytes) + "\n";
    if (img.is_animated()) {
        out += "动图：" + std::to_string(img.frame_count()) + " 帧\n";
    }

    if (img.exif.present) {
        out += "\nEXIF 拍摄信息\n";
        if (!img.exif.make.empty() || !img.exif.model.empty()) {
            std::string cam = img.exif.model;
            if (!img.exif.make.empty() && cam.find(img.exif.make) == std::string::npos) {
                cam = img.exif.make + (cam.empty() ? "" : (" " + cam));
            }
            out += "相机：" + cam + "\n";
        }
        if (!img.exif.date_time.empty()) out += "时间：" + img.exif.date_time + "\n";
        if (!img.exif.focal_length.empty()) out += "焦距：" + img.exif.focal_length + "\n";
        if (!img.exif.f_number.empty()) out += "光圈：" + img.exif.f_number + "\n";
        if (!img.exif.exposure_time.empty()) out += "快门：" + img.exif.exposure_time + "\n";
        if (img.exif.iso > 0) out += "ISO：" + std::to_string(img.exif.iso) + "\n";
        if (!img.exif.software.empty()) out += "软件：" + img.exif.software + "\n";
    }
    return out;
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

    ktui::WindowDesc desc;
    desc.title = "KPhoto";
    desc.size = {1120.0f, 720.0f};
    desc.min_size = {640.0f, 420.0f};

    auto win = app.create_window(desc);
    if (!win) return 1;

    win->set_backdrop(ktui::WindowBackdrop::Mica);
    win->titlebar().set_height(42.0f);
    win->titlebar().set_icon_painter([](ktui::PaintContext& ctx, ktui::Rect r) {
        ktui::SvgEngine::draw_svg_xml_color(ctx, kphoto::icons::kSvgAppBrand, r, 1.0f);
    });

    kphoto::CodecRegistry codecs;
    kphoto::FolderNavigator navigator;
    kphoto::CommandBarState cmd_state;
    ktui::State<std::string> info_body{"打开图片后，此处将显示格式、分辨率、文件大小及 EXIF 拍摄参数。"};

    auto canvas = std::make_shared<kphoto::RenderPhotoCanvas>();
    std::string current_path;

    auto update_summary = [&](float zoom_pct) {
        const auto& img = canvas->image();
        if (!img || !img->ok()) {
            cmd_state.summary_text.set("尚未打开图片");
            cmd_state.notify_changed();
            return;
        }
        char zbuf[32];
        std::snprintf(zbuf, sizeof(zbuf), "%.0f%%", std::round(zoom_pct));
        std::string s = img->file_name;
        if (navigator.count() > 1) {
            s += " (" + std::to_string(navigator.current_index() + 1) + "/" + std::to_string(navigator.count()) + ")";
        }
        char dbuf[48];
        std::snprintf(dbuf, sizeof(dbuf), " · %u×%u · %s", img->original_width, img->original_height, zbuf);
        s += dbuf;
        cmd_state.summary_text.set(std::move(s));
        cmd_state.notify_changed();
    };

    auto open_image_file = [&](const std::string& path, bool rescan_folder) {
        if (path.empty()) return;
        if (rescan_folder) {
            navigator.scan_for_file(path);
        }
        auto decoded = std::make_shared<kphoto::DecodedImage>(codecs.decode_file(path));
        current_path = path;
        canvas->set_image(decoded);

        const bool ok = decoded->ok();
        cmd_state.has_image.set(ok);
        cmd_state.can_navigate.set(navigator.count() > 1);
        cmd_state.can_rotate.set(ok && !decoded->is_svg);
        info_body.set(build_info_text(*decoded));
        update_summary(canvas->current_zoom_percent());
        win->request_redraw();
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
        update_summary(z);
    });
    canvas->set_on_open_requested(trigger_open_dialog);

    kphoto::CommandBarActions cmd_actions;
    cmd_actions.on_open = trigger_open_dialog;
    cmd_actions.on_prev = [&]() {
        if (navigator.has_prev()) open_image_file(navigator.step(-1), false);
    };
    cmd_actions.on_next = [&]() {
        if (navigator.has_next()) open_image_file(navigator.step(1), false);
    };
    cmd_actions.on_zoom_out = [&]() { canvas->zoom_out(); };
    cmd_actions.on_zoom_in = [&]() { canvas->zoom_in(); };
    cmd_actions.on_zoom_fit = [&]() { canvas->zoom_fit(); };
    cmd_actions.on_rotate_left = [&]() {
        canvas->rotate_90(false);
        if (canvas->image()) info_body.set(build_info_text(*canvas->image()));
    };
    cmd_actions.on_rotate_right = [&]() {
        canvas->rotate_90(true);
        if (canvas->image()) info_body.set(build_info_text(*canvas->image()));
    };
    cmd_actions.on_toggle_info = [&](bool on) {
        cmd_state.info_panel_open.set(on);
        cmd_state.notify_changed();
    };
    cmd_actions.on_toggle_fullscreen = [&](bool on) {
        cmd_state.is_fullscreen.set(on);
        if (on) win->maximize();
        else win->restore();
        cmd_state.notify_changed();
    };
    cmd_actions.on_copy_path = [&]() {
        if (!current_path.empty()) {
            ktui::Clipboard::set_text(current_path);
        }
    };
    cmd_actions.on_reveal_in_explorer = [&]() {
        reveal_file_in_os(current_path);
    };
    cmd_actions.on_toggle_theme = [&]() {
        const bool next_dark = !cmd_state.is_dark.get();
        cmd_state.is_dark.set(next_dark);
        app.set_theme(next_dark ? ktui::Theme::dark() : ktui::Theme::light());
        cmd_state.notify_changed();
    };
    cmd_actions.on_toggle_always_on_top = [&](bool on) {
        cmd_state.always_on_top.set(on);
        win->set_always_on_top(on);
        cmd_state.notify_changed();
    };

    // Drag & drop support
    win->on_files_dropped([&](const std::vector<std::string>& files, ktui::PointF) {
        if (!files.empty()) {
            open_image_file(files.front(), true);
        }
    });

    // Global keyboard shortcuts
    auto& fm = win->focus_manager();
    fm.register_shortcut({ktui::LogicalKey::arrow_left}, [&]() {
        if (navigator.has_prev()) { open_image_file(navigator.step(-1), false); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKey::arrow_right}, [&]() {
        if (navigator.has_next()) { open_image_file(navigator.step(1), false); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('o'), true}, [&]() {
        trigger_open_dialog();
        return true;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('l'), true}, [&]() {
        if (cmd_state.can_rotate.get()) { cmd_actions.on_rotate_left(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('r'), true}, [&]() {
        if (cmd_state.can_rotate.get()) { cmd_actions.on_rotate_right(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('0')}, [&]() {
        if (cmd_state.has_image.get()) { canvas->zoom_fit(); return true; }
        return false;
    });
    fm.register_shortcut({ktui::LogicalKeyboardKey('i')}, [&]() {
        cmd_actions.on_toggle_info(!cmd_state.info_panel_open.get());
        return true;
    });
    fm.register_shortcut({ktui::LogicalKey::f11}, [&]() {
        cmd_actions.on_toggle_fullscreen(!cmd_state.is_fullscreen.get());
        return true;
    });

    auto info_panel = ktui::Visibility {
        ktui::Box {
            ktui::ScrollView {
                ktui::VStack {
                    ktui::Text("图片信息")
                        .font_size(15.0f)
                        .font_weight(ktui::FontWeight::SemiBold),
                    ktui::Text(info_body.get())
                        .font_size(12.5f)
                        .color(ktui::ThemeContext::current().colors.text_secondary)
                        .bind(&ktui::RenderText::set_text, info_body)
                }
                .align_items(ktui::AlignItems::Stretch)
                .spacing(10.0f)
            }
        }
        .theme_card(true)
        .corner_radius(8.0f)
        .padding(16.0f)
        .width(270.0f)
    }
    .visible(false)
    .bind(&ktui::RenderVisibility::set_visible, cmd_state.info_panel_open);

    ktui::WidgetPtr canvas_widget = std::make_shared<kphoto::PhotoCanvasWidget>(canvas);

    win->set_content(
        ktui::VStack {
            ktui::Box {
                kphoto::build_command_bar(cmd_state, cmd_actions)
            }
            .padding(4.0f, 12.0f, 4.0f, 12.0f),
            ktui::Expanded {
                ktui::Box {
                    ktui::HStack {
                        ktui::Expanded { std::move(canvas_widget) },
                        std::move(info_panel)
                    }
                    .align_items(ktui::AlignItems::Stretch)
                    .spacing(12.0f)
                }
                .padding(8.0f, 12.0f, 12.0f, 12.0f)
            }
        }
        .align_items(ktui::AlignItems::Stretch)
        .spacing(0.0f)
    );

    // Lightweight animated-image (GIF / WebP) redraw ticker (sleeps completely idle for static images)
    std::atomic<bool> stop_ticker{false};
    std::thread anim_ticker([&]() {
        while (!stop_ticker.load(std::memory_order_relaxed)) {
            if (canvas->needs_animation_tick()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
                if (!stop_ticker.load(std::memory_order_relaxed)) {
                    canvas->mark_needs_paint();
                    win->request_redraw();
                }
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(120));
            }
        }
    });

    const std::string startup_file = get_startup_file_arg(argc, argv);
    if (!startup_file.empty()) {
        open_image_file(startup_file, true);
    }

    win->show();
    const int rc = app.run();

    stop_ticker.store(true, std::memory_order_relaxed);
    if (anim_ticker.joinable()) anim_ticker.join();
    return rc;
}
