#pragma once

#include "icons.hpp"
#include "kernetile.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kphoto {

struct CommandBarState {
    ktui::State<std::string> summary_text{"尚未打开图片"};
    ktui::State<bool> has_image{false};
    ktui::State<bool> can_navigate{false};
    ktui::State<bool> can_rotate{false};
    ktui::State<bool> info_panel_open{false};
    ktui::State<bool> is_fullscreen{false};
    ktui::State<bool> is_dark{true};
    ktui::State<bool> always_on_top{false};
    ktui::State<uint64_t> revision{0};

    void notify_changed() {
        revision.set(revision.get() + 1u);
    }
};

struct CommandBarActions {
    std::function<void()> on_open;
    std::function<void()> on_prev;
    std::function<void()> on_next;
    std::function<void()> on_zoom_out;
    std::function<void()> on_zoom_in;
    std::function<void()> on_zoom_fit;
    std::function<void()> on_rotate_left;
    std::function<void()> on_rotate_right;
    std::function<void(bool)> on_toggle_info;
    std::function<void(bool)> on_toggle_fullscreen;
    std::function<void()> on_copy_path;
    std::function<void()> on_reveal_in_explorer;
    std::function<void()> on_toggle_theme;
    std::function<void(bool)> on_toggle_always_on_top;
};

inline std::vector<ktui::CommandBarItem> make_primary_commands(const CommandBarState& st, const CommandBarActions& act) {
    const bool no_img = !st.has_image.get();
    const bool no_nav = !st.can_navigate.get();
    const bool no_rot = !st.can_rotate.get();

    return {
        ktui::CommandBarItem("打开")
            .svg(icons::kPathOpen)
            .shortcut("Ctrl+O")
            .on_click([cb = act.on_open]() { if (cb) cb(); }),
        ktui::CommandBarItem::separator(),
        ktui::CommandBarItem("上一张")
            .svg(icons::kPathPrev)
            .shortcut("Left")
            .disabled(no_nav)
            .on_click([cb = act.on_prev]() { if (cb) cb(); }),
        ktui::CommandBarItem("下一张")
            .svg(icons::kPathNext)
            .shortcut("Right")
            .disabled(no_nav)
            .on_click([cb = act.on_next]() { if (cb) cb(); }),
        ktui::CommandBarItem::separator(),
        ktui::CommandBarItem("缩小")
            .svg(icons::kPathZoomOut)
            .shortcut("-")
            .disabled(no_img)
            .on_click([cb = act.on_zoom_out]() { if (cb) cb(); }),
        ktui::CommandBarItem("放大")
            .svg(icons::kPathZoomIn)
            .shortcut("+")
            .disabled(no_img)
            .on_click([cb = act.on_zoom_in]() { if (cb) cb(); }),
        ktui::CommandBarItem("适应窗口")
            .svg(icons::kPathZoomFit)
            .shortcut("0")
            .disabled(no_img)
            .on_click([cb = act.on_zoom_fit]() { if (cb) cb(); }),
        ktui::CommandBarItem::separator(),
        ktui::CommandBarItem("左旋")
            .svg(icons::kPathRotateLeft)
            .shortcut("Ctrl+L")
            .disabled(no_rot)
            .on_click([cb = act.on_rotate_left]() { if (cb) cb(); }),
        ktui::CommandBarItem("右旋")
            .svg(icons::kPathRotateRight)
            .shortcut("Ctrl+R")
            .disabled(no_rot)
            .on_click([cb = act.on_rotate_right]() { if (cb) cb(); }),
        ktui::CommandBarItem::separator(),
        ktui::CommandBarItem("信息")
            .svg(icons::kPathInfo)
            .shortcut("I")
            .toggle(true)
            .checked(st.info_panel_open.get())
            .on_toggle([cb = act.on_toggle_info](bool on) { if (cb) cb(on); }),
        ktui::CommandBarItem("全屏")
            .svg(icons::kPathFullscreen)
            .shortcut("F11")
            .toggle(true)
            .checked(st.is_fullscreen.get())
            .on_toggle([cb = act.on_toggle_fullscreen](bool on) { if (cb) cb(on); }),
    };
}

inline std::vector<ktui::CommandBarItem> make_secondary_commands(const CommandBarState& st, const CommandBarActions& act) {
    const bool no_img = !st.has_image.get();
    return {
        ktui::CommandBarItem("复制文件路径")
            .svg(icons::kPathCopy)
            .shortcut("Ctrl+C")
            .disabled(no_img)
            .on_click([cb = act.on_copy_path]() { if (cb) cb(); }),
        ktui::CommandBarItem("在资源管理器中显示")
            .svg(icons::kPathExplorer)
            .shortcut("Ctrl+Shift+E")
            .disabled(no_img)
            .on_click([cb = act.on_reveal_in_explorer]() { if (cb) cb(); }),
        ktui::CommandBarItem::separator(),
        ktui::CommandBarItem(st.is_dark.get() ? "切换为浅色主题" : "切换为深色主题")
            .svg(icons::kPathTheme)
            .on_click([cb = act.on_toggle_theme]() { if (cb) cb(); }),
        ktui::CommandBarItem("窗口置顶")
            .svg(icons::kPathPin)
            .toggle(true)
            .checked(st.always_on_top.get())
            .on_toggle([cb = act.on_toggle_always_on_top](bool on) { if (cb) cb(on); }),
    };
}

inline ktui::WidgetPtr build_command_bar(const CommandBarState& st, const CommandBarActions& act) {
    return ktui::CommandBar()
        .content(st.summary_text.get())
        .default_label_position(ktui::CommandBarDefaultLabelPosition::Right)
        .primary_commands(make_primary_commands(st, act))
        .secondary_commands(make_secondary_commands(st, act))
        .bind(st.revision, [st, act](ktui::RenderCommandBar& bar, uint64_t) {
            bar.set_properties(
                st.summary_text.get(),
                make_primary_commands(st, act),
                make_secondary_commands(st, act),
                ktui::CommandBarDefaultLabelPosition::Right,
                0.0f);
        });
}

} // namespace kphoto
