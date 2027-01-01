#include "photo_chrome.hpp"

#include <algorithm>
#include <cmath>

namespace kphoto {

namespace {

constexpr float kBarHeight = 44.0f;
constexpr float kIconBtnSz = 32.0f;
constexpr float kIconGlyphSz = 17.0f;
constexpr float kNativeCaptionReservedW = 138.0f; // 3 x 46px native KerneTile caption buttons

enum TopBtnId {
    kTopOpen = 1,
    kTopRotateRight,
    kTopRotateLeft,
    kTopMore,
    kTopBack,
};

enum BottomBtnId {
    kBotPrev = 1,
    kBotNext,
    kBotPrevPage,
    kBotNextPage,
    kBotAnimPrev,
    kBotAnimPlay,
    kBotAnimNext,
    kBotAnimSpeed,
    kBotInfo,
    kBotFilmstrip,
    kBotFit,
    kBotActual,
    kBotZoomPill,
    kBotFullscreen,
};

} // namespace

// ==================== RenderPhotoTopBar ====================

RenderPhotoTopBar::RenderPhotoTopBar(ChromeActions actions)
    : m_actions(std::move(actions)) {
    cursor_shape = ktui::CursorShape::Arrow;
    setup_behavior();
}

void RenderPhotoTopBar::setup_behavior() {
    m_tap.allow_pointer_predicate = [this](const ktui::PointerEvent& e) {
        return e.button == ktui::PointerButton::Primary && hit_test_button(e.local_position) >= 0;
    };
    m_tap.on_tap_down = [this](const ktui::PointerEvent& e) {
        m_pressed = hit_test_button(e.local_position);
        mark_needs_paint();
    };
    m_tap.on_tap = [this](const ktui::PointerEvent& e) {
        const int p = m_pressed;
        m_pressed = -1;
        mark_needs_paint();
        if (p >= 0 && hit_test_button(e.local_position) == p && p < static_cast<int>(m_btns.size())) {
            trigger(m_btns[static_cast<size_t>(p)].id, m_btns[static_cast<size_t>(p)].rect);
        }
    };
    m_tap.on_tap_cancel = [this]() {
        if (m_pressed != -1) {
            m_pressed = -1;
            mark_needs_paint();
        }
    };
    add_recognizer(&m_tap);

    on_pointer_hover = [this](ktui::PointerEvent& e) {
        const int h = hit_test_button(e.local_position);
        if (h != m_hovered) {
            m_hovered = h;
            cursor_shape = (h >= 0) ? ktui::CursorShape::PointingHand : ktui::CursorShape::Arrow;
            mark_needs_paint();
        }
    };
    on_pointer_exit = [this](ktui::PointerEvent&) {
        if (m_hovered != -1 || m_pressed != -1) {
            m_hovered = -1;
            m_pressed = -1;
            cursor_shape = ktui::CursorShape::Arrow;
            mark_needs_paint();
        }
    };
}

void RenderPhotoTopBar::update(const ChromeSnapshot& snap) {
    m_snap = snap;
    rebuild_layout();
    mark_needs_paint();
}

void RenderPhotoTopBar::perform_layout() {
    const auto c = constraints();
    const float w = std::isfinite(c.max_width) ? c.max_width : 800.0f;
    set_size({std::max(1.0f, w), kBarHeight});
    rebuild_layout();
}

void RenderPhotoTopBar::rebuild_layout() {
    m_btns.clear();
    const float y = std::round((kBarHeight - kIconBtnSz) * 0.5f);
    float x = 10.0f;

    if (m_snap.in_settings) {
        m_btns.push_back(Btn{
            ktui::Rect::from_xywh(x, y, kIconBtnSz, kIconBtnSz),
            "", icons::kSvgBack, false, false, kTopBack
        });
        return;
    }

    // Pure icon-only buttons (zero button text)
    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(x, y, kIconBtnSz, kIconBtnSz),
        "", icons::kSvgOpen, true, false, kTopOpen
    });
    x += kIconBtnSz + 6.0f;

    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(x, y, kIconBtnSz, kIconBtnSz),
        "", icons::kSvgRotateRight, false, !m_snap.can_rotate, kTopRotateRight
    });
    x += kIconBtnSz + 4.0f;

    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(x, y, kIconBtnSz, kIconBtnSz),
        "", icons::kSvgRotateLeft, false, !m_snap.can_rotate, kTopRotateLeft
    });
    x += kIconBtnSz + 4.0f;

    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(x, y, kIconBtnSz, kIconBtnSz),
        "", icons::kSvgMore, false, false, kTopMore
    });
}

bool RenderPhotoTopBar::is_interactive_at(ktui::PointF p) const noexcept {
    for (const auto& b : m_btns) {
        if (b.rect.contains(p)) return true;
    }
    return false;
}

void RenderPhotoTopBar::paint(ktui::PaintContext& ctx) {
    const auto& theme = ktui::ThemeContext::current();
    const ktui::Vec2 sz = size();

    const ktui::Color fg_norm = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.90f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.86f};
    const ktui::Color fg_muted = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.62f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.56f};
    const ktui::Color fg_dis = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.28f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.28f};

    const ktui::Color icon_hov = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.07f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.05f};
    const ktui::Color icon_prs = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.04f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.03f};

    float left_end = 10.0f;
    const float right_start = sz.x - kNativeCaptionReservedW;
    for (int i = 0; i < static_cast<int>(m_btns.size()); ++i) {
        const auto& b = m_btns[static_cast<size_t>(i)];
        left_end = std::max(left_end, b.rect.max_x);
        const bool hov = (!b.disabled && m_hovered == i);
        const bool prs = (!b.disabled && m_pressed == i);

        if (prs) {
            ctx.draw_rect(b.rect, icon_prs, 6.0f, 0.0f);
        } else if (hov) {
            ctx.draw_rect(b.rect, icon_hov, 6.0f, 0.0f);
        }

        const ktui::Color fg = b.disabled ? fg_dis : fg_norm;
        if (b.svg) {
            const ktui::Rect ir = ktui::Rect::from_xywh(
                std::round(b.rect.min_x + (b.rect.width() - kIconGlyphSz) * 0.5f),
                std::round(b.rect.min_y + (b.rect.height() - kIconGlyphSz) * 0.5f),
                kIconGlyphSz, kIconGlyphSz);
            ktui::SvgEngine::draw_svg_xml(ctx, b.svg, ir, fg);
        }
    }

    // Centered calm filename (or "设置" when on Settings page)
    const std::string title = m_snap.in_settings ? std::string("设置") : m_snap.file_name;
    if (!title.empty()) {
        const ktui::Vec2 ts = ktui::TextMeasure::measure(title, 13.0f);
        const float min_x = left_end + 16.0f;
        const float max_x = right_start - 16.0f;
        if (max_x > min_x + 24.0f) {
            const float ideal_x = std::round((sz.x - ts.x) * 0.5f);
            const float tx = std::clamp(ideal_x, min_x, std::max(min_x, max_x - ts.x));
            ctx.push_clip(ktui::Rect::from_xywh(min_x, 0.0f, max_x - min_x, sz.y), 0.0f);
            ctx.draw_text(title,
                          ktui::PointF{tx, std::round((sz.y - ts.y) * 0.5f)},
                          13.0f, (m_snap.in_settings || m_snap.has_image) ? fg_norm : fg_muted);
            ctx.pop_clip();
        }
    }

    // Subtle index counter to the left of window caption buttons when browsing a folder
    if (!m_snap.in_settings && !m_snap.index_text.empty()) {
        const std::string badge = m_snap.slideshow_active
            ? (std::string("▶ ") + m_snap.index_text)
            : m_snap.index_text;
        const ktui::Vec2 is = ktui::TextMeasure::measure(badge, 12.0f);
        if (right_start - is.x - 14.0f > left_end + 160.0f) {
            ctx.draw_text(badge,
                          ktui::PointF{std::round(right_start - is.x - 14.0f),
                                       std::round((sz.y - is.y) * 0.5f)},
                          12.0f, m_snap.slideshow_active ? fg_norm : fg_muted);
        }
    }
}

int RenderPhotoTopBar::hit_test_button(ktui::PointF p) const noexcept {
    for (int i = 0; i < static_cast<int>(m_btns.size()); ++i) {
        if (!m_btns[static_cast<size_t>(i)].disabled && m_btns[static_cast<size_t>(i)].rect.contains(p)) {
            return i;
        }
    }
    return -1;
}

void RenderPhotoTopBar::open_more_menu(const ktui::Rect& anchor_rect) {
    ktui::Window* win = ktui::Window::for_node(this);
    if (!win) return;

    const bool no_img = !m_snap.has_image;
    const bool no_rot = !m_snap.can_rotate;
    std::vector<ktui::MenuFlyoutItem> items;

    std::vector<ktui::MenuFlyoutItem> recent_sub;
    if (m_snap.recent_files.empty()) {
        recent_sub.push_back(ktui::MenuFlyoutItem("暂无历史记录").disabled(true));
    } else {
        for (const auto& path : m_snap.recent_files) {
            const size_t sep = path.find_last_of("\\/");
            std::string label = (sep == std::string::npos) ? path : path.substr(sep + 1);
            if (label.empty()) label = path;
            recent_sub.push_back(ktui::MenuFlyoutItem(std::move(label))
                .on_click([cb = m_actions.on_open_recent, path]() { if (cb) cb(path); }));
        }
        recent_sub.push_back(ktui::MenuFlyoutItem::separator());
        recent_sub.push_back(ktui::MenuFlyoutItem("清空历史记录")
            .on_click([cb = m_actions.on_clear_recent]() { if (cb) cb(); }));
    }
    items.push_back(ktui::MenuFlyoutItem("最近打开")
        .sub_items(std::move(recent_sub)));

    // Sort submenu
    {
        auto mark = [](bool active, const char* label) -> std::string {
            return active ? (std::string("✓ ") + label) : std::string(label);
        };
        std::vector<ktui::MenuFlyoutItem> sort_sub;
        sort_sub.push_back(ktui::MenuFlyoutItem(mark(m_snap.sort_by == 0, "按文件名"))
            .on_click([cb = m_actions.on_set_sort, asc = m_snap.sort_asc]() { if (cb) cb(0, asc); }));
        sort_sub.push_back(ktui::MenuFlyoutItem(mark(m_snap.sort_by == 1, "按修改时间"))
            .on_click([cb = m_actions.on_set_sort, asc = m_snap.sort_asc]() { if (cb) cb(1, asc); }));
        sort_sub.push_back(ktui::MenuFlyoutItem(mark(m_snap.sort_by == 2, "按文件大小"))
            .on_click([cb = m_actions.on_set_sort, asc = m_snap.sort_asc]() { if (cb) cb(2, asc); }));
        sort_sub.push_back(ktui::MenuFlyoutItem::separator());
        sort_sub.push_back(ktui::MenuFlyoutItem(mark(m_snap.sort_asc, "升序"))
            .on_click([cb = m_actions.on_set_sort, by = m_snap.sort_by]() { if (cb) cb(by, true); }));
        sort_sub.push_back(ktui::MenuFlyoutItem(mark(!m_snap.sort_asc, "降序"))
            .on_click([cb = m_actions.on_set_sort, by = m_snap.sort_by]() { if (cb) cb(by, false); }));
        items.push_back(ktui::MenuFlyoutItem("排序方式")
            .sub_items(std::move(sort_sub)));
    }
    items.push_back(ktui::MenuFlyoutItem::separator());

    items.push_back(ktui::MenuFlyoutItem(m_snap.slideshow_active ? "停止幻灯片" : "幻灯片播放")
        .shortcut("F5")
        .disabled(!m_snap.can_navigate)
        .on_click([cb = m_actions.on_toggle_slideshow]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem("另存为...")
        .shortcut("Ctrl+S")
        .disabled(no_rot)
        .on_click([cb = m_actions.on_save_as]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem::separator());
    items.push_back(ktui::MenuFlyoutItem(m_snap.eyedropper_active ? "✓ 像素吸管" : "像素吸管")
        .shortcut("K")
        .disabled(no_rot)
        .on_click([cb = m_actions.on_toggle_eyedropper]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem(m_snap.crop_active ? "退出裁剪" : "框选裁剪")
        .shortcut("X")
        .disabled(no_rot)
        .on_click([cb = m_actions.on_toggle_crop]() { if (cb) cb(); }));
    if (m_snap.crop_active) {
        items.push_back(ktui::MenuFlyoutItem("应用裁剪")
            .shortcut("Enter")
            .on_click([cb = m_actions.on_apply_crop]() { if (cb) cb(); }));
        auto aspect_mark = [a = m_snap.crop_aspect](float target, const char* lbl) -> std::string {
            const bool eq = (target == 0.0f) ? (a <= 0.01f) : (std::abs(a - target) < 0.02f);
            return eq ? (std::string("✓ ") + lbl) : std::string(lbl);
        };
        std::vector<ktui::MenuFlyoutItem> aspect_sub;
        aspect_sub.push_back(ktui::MenuFlyoutItem(aspect_mark(0.0f, "自由比例"))
            .on_click([cb = m_actions.on_set_crop_aspect]() { if (cb) cb(0.0f); }));
        aspect_sub.push_back(ktui::MenuFlyoutItem(aspect_mark(1.0f, "1:1 正方形"))
            .on_click([cb = m_actions.on_set_crop_aspect]() { if (cb) cb(1.0f); }));
        aspect_sub.push_back(ktui::MenuFlyoutItem(aspect_mark(16.0f / 9.0f, "16:9 宽屏"))
            .on_click([cb = m_actions.on_set_crop_aspect]() { if (cb) cb(16.0f / 9.0f); }));
        aspect_sub.push_back(ktui::MenuFlyoutItem(aspect_mark(4.0f / 3.0f, "4:3 标准"))
            .on_click([cb = m_actions.on_set_crop_aspect]() { if (cb) cb(4.0f / 3.0f); }));
        items.push_back(ktui::MenuFlyoutItem("裁剪比例")
            .sub_items(std::move(aspect_sub)));
    }
    items.push_back(ktui::MenuFlyoutItem("水平翻转")
        .shortcut("H")
        .disabled(no_rot)
        .on_click([cb = m_actions.on_flip_horizontal]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem("垂直翻转")
        .shortcut("V")
        .disabled(no_rot)
        .on_click([cb = m_actions.on_flip_vertical]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem::separator());
    items.push_back(ktui::MenuFlyoutItem("复制图像")
        .svg(icons::kPathCopy)
        .shortcut("Ctrl+C")
        .disabled(no_rot)
        .on_click([cb = m_actions.on_copy_image]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem("粘贴图像")
        .shortcut("Ctrl+V")
        .on_click([cb = m_actions.on_paste_image]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem("复制为路径")
        .svg(icons::kPathCopy)
        .shortcut("Ctrl+Shift+C")
        .disabled(no_img)
        .on_click([cb = m_actions.on_copy_path]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem("在资源管理器中显示")
        .svg(icons::kPathExplorer)
        .shortcut("Ctrl+Shift+E")
        .disabled(no_img)
        .on_click([cb = m_actions.on_reveal_in_explorer]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem("设为桌面壁纸")
        .disabled(no_rot)
        .on_click([cb = m_actions.on_set_wallpaper]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem("重命名...")
        .shortcut("F2")
        .disabled(no_img)
        .on_click([cb = m_actions.on_rename_file]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem("移至回收站")
        .shortcut("Delete")
        .disabled(no_img)
        .on_click([cb = m_actions.on_delete_file]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem::separator());
    items.push_back(ktui::MenuFlyoutItem("快捷键一览")
        .shortcut("F1")
        .on_click([cb = m_actions.on_show_shortcuts]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem("设置")
        .svg(icons::kPathSettings)
        .shortcut("Ctrl+,")
        .on_click([cb = m_actions.on_open_settings]() { if (cb) cb(); }));

    ktui::Vec2 g = global_offset();
    g.y += win->window_origin_y_for_node(this);
    ktui::Vec2 anchor{g.x + anchor_rect.min_x, g.y + anchor_rect.max_y + 4.0f};
    m_popup.close();
    const uint64_t oid = ktui::MenuFlyout::show_at(items, anchor, nullptr);
    m_popup.attach_external(win, oid);
}

void RenderPhotoTopBar::trigger(int id, const ktui::Rect& rect) {
    switch (id) {
        case kTopOpen:        if (m_actions.on_open) m_actions.on_open(); break;
        case kTopRotateRight: if (m_actions.on_rotate_right) m_actions.on_rotate_right(); break;
        case kTopRotateLeft:  if (m_actions.on_rotate_left) m_actions.on_rotate_left(); break;
        case kTopMore:        open_more_menu(rect); break;
        case kTopBack:        if (m_actions.on_close_settings) m_actions.on_close_settings(); break;
        default: break;
    }
}

ktui::InputMessageResult RenderPhotoTopBar::handle_input_message(const ktui::InputMessage& msg) {
    if (msg.kind == ktui::InputMessageKind::Pointer) {
        return route_pointer_input(msg);
    }
    return ktui::InputMessageResult::Ignored;
}

// ==================== RenderPhotoBottomBar ====================

RenderPhotoBottomBar::RenderPhotoBottomBar(ChromeActions actions)
    : m_actions(std::move(actions)) {
    cursor_shape = ktui::CursorShape::Arrow;
    setup_behavior();
}

void RenderPhotoBottomBar::setup_behavior() {
    m_tap.allow_pointer_predicate = [this](const ktui::PointerEvent& e) {
        return e.button == ktui::PointerButton::Primary && hit_test_button(e.local_position) >= 0;
    };
    m_tap.on_tap_down = [this](const ktui::PointerEvent& e) {
        m_pressed = hit_test_button(e.local_position);
        mark_needs_paint();
    };
    m_tap.on_tap = [this](const ktui::PointerEvent& e) {
        const int p = m_pressed;
        m_pressed = -1;
        mark_needs_paint();
        if (p >= 0 && hit_test_button(e.local_position) == p && p < static_cast<int>(m_btns.size())) {
            trigger(m_btns[static_cast<size_t>(p)].id, m_btns[static_cast<size_t>(p)].rect);
        }
    };
    m_tap.on_tap_cancel = [this]() {
        if (m_pressed != -1) {
            m_pressed = -1;
            mark_needs_paint();
        }
    };
    add_recognizer(&m_tap);

    on_pointer_hover = [this](ktui::PointerEvent& e) {
        const int h = hit_test_button(e.local_position);
        if (h != m_hovered) {
            m_hovered = h;
            cursor_shape = (h >= 0) ? ktui::CursorShape::PointingHand : ktui::CursorShape::Arrow;
            mark_needs_paint();
        }
    };
    on_pointer_exit = [this](ktui::PointerEvent&) {
        if (m_hovered != -1 || m_pressed != -1) {
            m_hovered = -1;
            m_pressed = -1;
            cursor_shape = ktui::CursorShape::Arrow;
            mark_needs_paint();
        }
    };
}

void RenderPhotoBottomBar::update(const ChromeSnapshot& snap) {
    m_snap = snap;
    rebuild_layout();
    mark_needs_paint();
}

void RenderPhotoBottomBar::perform_layout() {
    const auto c = constraints();
    const float w = std::isfinite(c.max_width) ? c.max_width : 800.0f;
    set_size({std::max(1.0f, w), kBarHeight});
    rebuild_layout();
}

void RenderPhotoBottomBar::rebuild_layout() {
    m_btns.clear();
    const float w = size().x;
    const float y = std::round((kBarHeight - kIconBtnSz) * 0.5f);

    // Left: [<] [>] + dimensions readout
    float lx = 12.0f;
    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(lx, y, kIconBtnSz, kIconBtnSz),
        "", icons::kSvgPrev, false, false, false, false, !m_snap.can_navigate, kBotPrev
    });
    lx += kIconBtnSz + 2.0f;

    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(lx, y, kIconBtnSz, kIconBtnSz),
        "", icons::kSvgNext, false, false, false, false, !m_snap.can_navigate, kBotNext
    });
    lx += kIconBtnSz + 10.0f;
    m_dims_x = lx;

    // Center: [i Info] [Filmstrip] [Fit]
    const float center_w = kIconBtnSz * 3.0f + 12.0f;
    const float cx0 = std::round((w - center_w) * 0.5f);
    if (cx0 > m_dims_x + 110.0f) {
        m_btns.push_back(Btn{
            ktui::Rect::from_xywh(cx0, y, kIconBtnSz, kIconBtnSz),
            "", icons::kSvgInfo, false, false, true, m_snap.info_open, false, kBotInfo
        });
        m_btns.push_back(Btn{
            ktui::Rect::from_xywh(cx0 + kIconBtnSz + 6.0f, y, kIconBtnSz, kIconBtnSz),
            "", icons::kSvgFilmstrip, false, false, true, m_snap.filmstrip_open && m_snap.can_navigate,
            !m_snap.can_navigate, kBotFilmstrip
        });
        m_btns.push_back(Btn{
            ktui::Rect::from_xywh(cx0 + (kIconBtnSz + 6.0f) * 2.0f, y, kIconBtnSz, kIconBtnSz),
            "", icons::kSvgZoomFit, false, false, false, false, !m_snap.has_image, kBotFit
        });
    }

    // Right: [1:1] [100% v] [Fullscreen] (matching Win11 Photos bottom right)
    float rx = w - 12.0f;
    rx -= kIconBtnSz;
    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(rx, y, kIconBtnSz, kIconBtnSz),
        "", m_snap.is_fullscreen ? icons::kSvgExitFullscreen : icons::kSvgFullscreen,
        false, false, true, m_snap.is_fullscreen, false, kBotFullscreen
    });
    rx -= 8.0f;

    const float pill_w = 74.0f;
    const float pill_h = 28.0f;
    const float pill_y = std::round((kBarHeight - pill_h) * 0.5f);
    rx -= pill_w;
    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(rx, pill_y, pill_w, pill_h),
        m_snap.zoom_text, nullptr, true, true, false, false, !m_snap.has_image, kBotZoomPill
    });
    rx -= 6.0f;

    rx -= kIconBtnSz;
    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(rx, y, kIconBtnSz, kIconBtnSz),
        "", icons::kSvgActualSize, false, false, false, false, !m_snap.has_image, kBotActual
    });

    // Multi-page TIFF pager or Animated playback controls to the left of [1:1] when active
    m_show_page_controls = false;
    if (m_snap.is_multipage && !m_snap.page_text.empty()) {
        const float text_w = ktui::TextMeasure::measure(m_snap.page_text, 12.0f).x;
        const float pager_w = kIconBtnSz + 6.0f + text_w + 6.0f + kIconBtnSz;
        const float center_end = cx0 + center_w;
        if (rx - 14.0f - pager_w > center_end + 12.0f) {
            m_show_page_controls = true;
            rx -= 14.0f;
            rx -= kIconBtnSz;
            m_btns.push_back(Btn{
                ktui::Rect::from_xywh(rx, y, kIconBtnSz, kIconBtnSz),
                "", icons::kSvgNext, false, false, false, false, false, kBotNextPage
            });
            rx -= (6.0f + text_w);
            m_page_text_x = rx;
            rx -= (6.0f + kIconBtnSz);
            m_btns.push_back(Btn{
                ktui::Rect::from_xywh(rx, y, kIconBtnSz, kIconBtnSz),
                "", icons::kSvgPrev, false, false, false, false, false, kBotPrevPage
            });
        }
    } else if (m_snap.is_animated && !m_snap.anim_text.empty()) {
        const float speed_w = std::max(72.0f, ktui::TextMeasure::measure(m_snap.anim_text, 12.0f).x + 16.0f);
        const float play_w = 28.0f;
        const float ctrl_w = kIconBtnSz + 2.0f + play_w + 2.0f + kIconBtnSz + 6.0f + speed_w;
        const float center_end = cx0 + center_w;
        if (rx - 12.0f - ctrl_w > center_end + 12.0f) {
            rx -= 12.0f;
            rx -= speed_w;
            m_btns.push_back(Btn{
                ktui::Rect::from_xywh(rx, pill_y, speed_w, pill_h),
                m_snap.anim_text, nullptr, true, false, false, false, false, kBotAnimSpeed
            });
            rx -= (6.0f + kIconBtnSz);
            m_btns.push_back(Btn{
                ktui::Rect::from_xywh(rx, y, kIconBtnSz, kIconBtnSz),
                "", icons::kSvgNext, false, false, false, false, false, kBotAnimNext
            });
            rx -= (2.0f + play_w);
            m_btns.push_back(Btn{
                ktui::Rect::from_xywh(rx, pill_y, play_w, pill_h),
                m_snap.anim_paused ? "▶" : "⏸", nullptr, true, false, true, m_snap.anim_paused, false, kBotAnimPlay
            });
            rx -= (2.0f + kIconBtnSz);
            m_btns.push_back(Btn{
                ktui::Rect::from_xywh(rx, y, kIconBtnSz, kIconBtnSz),
                "", icons::kSvgPrev, false, false, false, false, false, kBotAnimPrev
            });
        }
    }
}

void RenderPhotoBottomBar::paint(ktui::PaintContext& ctx) {
    const auto& theme = ktui::ThemeContext::current();
    const ktui::Vec2 sz = size();

    // Subtle frosted footer surface + hairline divider
    const ktui::Color bar_bg = theme.is_dark
        ? ktui::Color{0.08f, 0.085f, 0.10f, 0.36f}
        : ktui::Color{1.0f, 1.0f, 1.0f, 0.45f};
    const ktui::Color top_line = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.06f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.06f};
    ctx.draw_rect(ktui::Rect::from_xywh(0.0f, 0.0f, sz.x, sz.y), bar_bg, 0.0f, 0.0f);
    ctx.draw_rect(ktui::Rect::from_xywh(0.0f, 0.0f, sz.x, 1.0f), top_line, 0.0f, 0.0f);

    const ktui::Color fg_norm = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.88f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.84f};
    const ktui::Color fg_muted = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.60f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.54f};
    const ktui::Color fg_dis = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.28f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.28f};

    const ktui::Color icon_hov = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.075f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.05f};
    const ktui::Color icon_prs = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.045f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.03f};
    const ktui::Color toggle_bg = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.11f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.08f};

    // Left readout: eyedropper color readout (when active) or dimensions (e.g. [icon] 800 × 450)
    if (m_snap.eyedropper_active && !m_snap.eyedropper_text.empty()) {
        const ktui::Vec2 es = ktui::TextMeasure::measure(m_snap.eyedropper_text, 12.0f);
        ctx.draw_text(m_snap.eyedropper_text,
                      ktui::PointF{m_dims_x, std::round((sz.y - es.y) * 0.5f)},
                      12.0f, fg_norm);
    } else if (!m_snap.dimensions_text.empty()) {
        const ktui::Rect dr = ktui::Rect::from_xywh(
            m_dims_x, std::round((sz.y - 15.0f) * 0.5f), 15.0f, 15.0f);
        ktui::SvgEngine::draw_svg_xml(ctx, icons::kSvgDimensions, dr, fg_muted);
        const ktui::Vec2 ds = ktui::TextMeasure::measure(m_snap.dimensions_text, 12.0f);
        ctx.draw_text(m_snap.dimensions_text,
                      ktui::PointF{m_dims_x + 21.0f, std::round((sz.y - ds.y) * 0.5f)},
                      12.0f, fg_muted);
    }

    if (m_show_page_controls && !m_snap.page_text.empty()) {
        const ktui::Vec2 ps = ktui::TextMeasure::measure(m_snap.page_text, 12.0f);
        ctx.draw_text(m_snap.page_text,
                      ktui::PointF{m_page_text_x, std::round((sz.y - ps.y) * 0.5f)},
                      12.0f, fg_muted);
    }

    for (int i = 0; i < static_cast<int>(m_btns.size()); ++i) {
        const auto& b = m_btns[static_cast<size_t>(i)];
        const bool hov = (!b.disabled && m_hovered == i);
        const bool prs = (!b.disabled && m_pressed == i);

        if (b.toggle && b.checked) {
            ctx.draw_rect(b.rect, toggle_bg, 6.0f, 0.0f);
        } else if (prs) {
            ctx.draw_rect(b.rect, icon_prs, 6.0f, 0.0f);
        } else if (hov) {
            ctx.draw_rect(b.rect, icon_hov, 6.0f, 0.0f);
        }

        const ktui::Color fg = b.disabled ? fg_dis : fg_norm;
        if (b.pill) {
            const ktui::Vec2 ls = ktui::TextMeasure::measure(b.label, 12.0f);
            const float tx = b.chevron
                ? std::round(b.rect.min_x + 10.0f)
                : std::round(b.rect.min_x + (b.rect.width() - ls.x) * 0.5f);
            const float ty = std::round(b.rect.min_y + (b.rect.height() - ls.y) * 0.5f);
            ctx.draw_text(b.label, ktui::PointF{tx, ty}, 12.0f, fg);
            if (b.chevron) {
                const ktui::Rect cr = ktui::Rect::from_xywh(
                    std::round(b.rect.max_x - 18.0f),
                    std::round(b.rect.min_y + (b.rect.height() - 12.0f) * 0.5f),
                    12.0f, 12.0f);
                ktui::SvgEngine::draw_svg_xml(ctx, icons::kSvgChevronDown, cr, b.disabled ? fg_dis : fg_muted);
            }
        } else if (b.svg) {
            const ktui::Rect ir = ktui::Rect::from_xywh(
                std::round(b.rect.min_x + (b.rect.width() - kIconGlyphSz) * 0.5f),
                std::round(b.rect.min_y + (b.rect.height() - kIconGlyphSz) * 0.5f),
                kIconGlyphSz, kIconGlyphSz);
            ktui::SvgEngine::draw_svg_xml(ctx, b.svg, ir, fg);
        }
    }
}

int RenderPhotoBottomBar::hit_test_button(ktui::PointF p) const noexcept {
    for (int i = 0; i < static_cast<int>(m_btns.size()); ++i) {
        if (!m_btns[static_cast<size_t>(i)].disabled && m_btns[static_cast<size_t>(i)].rect.contains(p)) {
            return i;
        }
    }
    return -1;
}

void RenderPhotoBottomBar::open_zoom_menu(const ktui::Rect& anchor_rect) {
    ktui::Window* win = ktui::Window::for_node(this);
    if (!win) return;

    std::vector<ktui::MenuFlyoutItem> items;
    items.push_back(ktui::MenuFlyoutItem("适应窗口")
        .shortcut("0")
        .on_click([cb = m_actions.on_zoom_fit]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem::separator());
    for (float pct : {25.0f, 50.0f, 100.0f, 200.0f, 400.0f}) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%.0f%%", pct);
        items.push_back(ktui::MenuFlyoutItem(buf)
            .on_click([cb = m_actions.on_zoom_set_percent, pct]() { if (cb) cb(pct); }));
    }

    ktui::Vec2 g = global_offset();
    g.y += win->window_origin_y_for_node(this);
    // Open upward above the bottom zoom pill
    ktui::Vec2 anchor{g.x + anchor_rect.min_x - 36.0f, std::max(8.0f, g.y - 235.0f)};
    m_popup.close();
    const uint64_t oid = ktui::MenuFlyout::show_at(items, anchor, nullptr);
    m_popup.attach_external(win, oid);
}

void RenderPhotoBottomBar::trigger(int id, const ktui::Rect& rect) {
    switch (id) {
        case kBotPrev:       if (m_actions.on_prev) m_actions.on_prev(); break;
        case kBotNext:       if (m_actions.on_next) m_actions.on_next(); break;
        case kBotPrevPage:   if (m_actions.on_prev_page) m_actions.on_prev_page(); break;
        case kBotNextPage:   if (m_actions.on_next_page) m_actions.on_next_page(); break;
        case kBotAnimPrev:   if (m_actions.on_prev_anim_frame) m_actions.on_prev_anim_frame(); break;
        case kBotAnimPlay:   if (m_actions.on_toggle_anim_play) m_actions.on_toggle_anim_play(); break;
        case kBotAnimNext:   if (m_actions.on_next_anim_frame) m_actions.on_next_anim_frame(); break;
        case kBotAnimSpeed:  if (m_actions.on_cycle_anim_speed) m_actions.on_cycle_anim_speed(); break;
        case kBotInfo:       if (m_actions.on_toggle_info) m_actions.on_toggle_info(!m_snap.info_open); break;
        case kBotFilmstrip:  if (m_actions.on_toggle_filmstrip) m_actions.on_toggle_filmstrip(!m_snap.filmstrip_open); break;
        case kBotFit:        if (m_actions.on_zoom_fit) m_actions.on_zoom_fit(); break;
        case kBotActual:     if (m_actions.on_zoom_set_percent) m_actions.on_zoom_set_percent(100.0f); break;
        case kBotZoomPill:   open_zoom_menu(rect); break;
        case kBotFullscreen: if (m_actions.on_toggle_fullscreen) m_actions.on_toggle_fullscreen(!m_snap.is_fullscreen); break;
        default: break;
    }
}

ktui::InputMessageResult RenderPhotoBottomBar::handle_input_message(const ktui::InputMessage& msg) {
    if (msg.kind == ktui::InputMessageKind::Pointer) {
        return route_pointer_input(msg);
    }
    return ktui::InputMessageResult::Ignored;
}

} // namespace kphoto
