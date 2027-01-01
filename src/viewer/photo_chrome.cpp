#include "photo_chrome.hpp"

#include <algorithm>
#include <cmath>

namespace kphoto {

namespace {

constexpr float kBarHeight = 44.0f;
constexpr float kIconBtnSz = 32.0f;
constexpr float kIconGlyphSz = 16.0f;
constexpr float kCaptionBtnW = 46.0f;

// Crisp 24x24 Windows 11 caption button paths (Minimize, Maximize, Restore, Close)
constexpr const char* kPathWinMin =
    "M5 12.25a.75.75 0 0 1 .75-.75h12.5a.75.75 0 0 1 0 1.5H5.75a.75.75 0 0 1-.75-.75Z";
constexpr const char* kPathWinMax =
    "M6.5 5A1.5 1.5 0 0 0 5 6.5v11A1.5 1.5 0 0 0 6.5 19h11a1.5 1.5 0 0 0 1.5-1.5v-11A1.5 1.5 0 0 0 17.5 5h-11Zm0 1.5h11v11h-11v-11Z";
constexpr const char* kPathWinRestore =
    "M8.5 5A1.5 1.5 0 0 0 7 6.5V7h-.5A1.5 1.5 0 0 0 5 8.5v9A1.5 1.5 0 0 0 6.5 19h9a1.5 1.5 0 0 0 1.5-1.5V17h.5a1.5 1.5 0 0 0 1.5-1.5v-9A1.5 1.5 0 0 0 17.5 5h-9Zm0 1.5h9v9H17v-7A1.5 1.5 0 0 0 15.5 7h-7v-.5Zm-2 2h9v9h-9v-9Z";
constexpr const char* kPathWinClose =
    "M6.22 6.22a.75.75 0 0 1 1.06 0L12 10.94l4.72-4.72a.75.75 0 1 1 1.06 1.06L13.06 12l4.72 4.72a.75.75 0 1 1-1.06 1.06L12 13.06l-4.72 4.72a.75.75 0 0 1-1.06-1.06L10.94 12 6.22 7.28a.75.75 0 0 1 0-1.06Z";

// Small crisp 24x24 chevron-down & dimensions glyph
constexpr const char* kPathChevronDown =
    "M5.47 8.47a.75.75 0 0 1 1.06 0L12 13.94l5.47-5.47a.75.75 0 1 1 1.06 1.06l-6 6a.75.75 0 0 1-1.06 0l-6-6a.75.75 0 0 1 0-1.06Z";

constexpr const char* kPathMoreDots =
    "M6.5 12a1.5 1.5 0 1 1-3 0 1.5 1.5 0 0 1 3 0Zm7 0a1.5 1.5 0 1 1-3 0 1.5 1.5 0 0 1 3 0Zm7 0a1.5 1.5 0 1 1-3 0 1.5 1.5 0 0 1 3 0Z";

constexpr const char* kPathDimensions =
    "M4.75 4A1.75 1.75 0 0 0 3 5.75v12.5C3 19.216 3.784 20 4.75 20h14.5A1.75 1.75 0 0 0 21 18.25V5.75A1.75 1.75 0 0 0 19.25 4H4.75Zm-.25 1.75a.25.25 0 0 1 .25-.25h14.5a.25.25 0 0 1 .25.25v12.5a.25.25 0 0 1-.25.25H4.75a.25.25 0 0 1-.25-.25V5.75Zm3 2.5a.75.75 0 0 0 0 1.5h2.75a.75.75 0 0 0 0-1.5H7.5Zm6.25 6a.75.75 0 0 0 0 1.5h2.75a.75.75 0 0 0 0-1.5h-2.75Z";

constexpr const char* kPathActualSize =
    "M4.75 5A1.75 1.75 0 0 0 3 6.75v10.5C3 18.216 3.784 19 4.75 19h14.5A1.75 1.75 0 0 0 21 17.25V6.75A1.75 1.75 0 0 0 19.25 5H4.75Zm-.25 1.75a.25.25 0 0 1 .25-.25h14.5a.25.25 0 0 1 .25.25v10.5a.25.25 0 0 1-.25.25H4.75a.25.25 0 0 1-.25-.25V6.75ZM8.5 9.25a.75.75 0 0 0-1.5 0v5.5a.75.75 0 0 0 1.5 0v-5.5Zm4.25 1a1 1 0 1 1-2 0 1 1 0 0 1 2 0Zm0 3.5a1 1 0 1 1-2 0 1 1 0 0 1 2 0Zm3.75-4.5a.75.75 0 0 0-1.5 0v5.5a.75.75 0 0 0 1.5 0v-5.5Z";

enum TopBtnId {
    kTopOpen = 1,
    kTopRotateRight,
    kTopRotateLeft,
    kTopMore,
    kTopMinimize,
    kTopMaximize,
    kTopClose,
};

enum BottomBtnId {
    kBotPrev = 1,
    kBotNext,
    kBotInfo,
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
    const float w = size().x;
    const float y = std::round((kBarHeight - kIconBtnSz) * 0.5f);
    float x = 10.0f;

    // 1. Primary elevated pill button: [Open icon] 打开 (matches Win11 Photos "编辑" pill)
    const ktui::Vec2 open_ts = ktui::TextMeasure::measure("打开", 13.0f);
    const float open_w = std::round(12.0f + kIconGlyphSz + 7.0f + open_ts.x + 12.0f);
    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(x, y, open_w, kIconBtnSz),
        "打开", icons::kPathOpen, true, false, kTopOpen
    });
    x += open_w + 8.0f;

    // 2. Clean borderless icon-only buttons
    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(x, y, kIconBtnSz, kIconBtnSz),
        "", icons::kPathRotateRight, false, !m_snap.can_rotate, kTopRotateRight
    });
    x += kIconBtnSz + 4.0f;

    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(x, y, kIconBtnSz, kIconBtnSz),
        "", icons::kPathRotateLeft, false, !m_snap.can_rotate, kTopRotateLeft
    });
    x += kIconBtnSz + 4.0f;

    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(x, y, kIconBtnSz, kIconBtnSz),
        "", kPathMoreDots, false, false, kTopMore
    });

    // 3. Integrated Windows 11 caption buttons on far right: [-] [□] [×]
    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(w - kCaptionBtnW * 3.0f, 0.0f, kCaptionBtnW, kBarHeight),
        "", kPathWinMin, false, false, kTopMinimize
    });
    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(w - kCaptionBtnW * 2.0f, 0.0f, kCaptionBtnW, kBarHeight),
        "", m_snap.is_maximized ? kPathWinRestore : kPathWinMax, false, false, kTopMaximize
    });
    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(w - kCaptionBtnW, 0.0f, kCaptionBtnW, kBarHeight),
        "", kPathWinClose, false, false, kTopClose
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

    const ktui::Color pill_bg = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.065f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.045f};
    const ktui::Color pill_hov = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.105f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.075f};
    const ktui::Color pill_prs = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.045f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.030f};
    const ktui::Color pill_border = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.09f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.08f};

    const ktui::Color icon_hov = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.07f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.05f};
    const ktui::Color icon_prs = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.04f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.03f};

    float left_end = 10.0f;
    const float right_start = sz.x - kCaptionBtnW * 3.0f;
    for (int i = 0; i < static_cast<int>(m_btns.size()); ++i) {
        const auto& b = m_btns[static_cast<size_t>(i)];
        const bool is_caption_btn = (b.id == kTopMinimize || b.id == kTopMaximize || b.id == kTopClose);
        if (!is_caption_btn) {
            left_end = std::max(left_end, b.rect.max_x);
        }
        const bool hov = (!b.disabled && m_hovered == i);
        const bool prs = (!b.disabled && m_pressed == i);

        if (b.id == kTopClose) {
            if (prs) {
                ctx.draw_rect(b.rect, ktui::Color{0.77f, 0.17f, 0.11f, 0.85f}, 0.0f, 0.0f);
            } else if (hov) {
                ctx.draw_rect(b.rect, ktui::Color{0.77f, 0.17f, 0.11f, 1.0f}, 0.0f, 0.0f);
            }
        } else if (is_caption_btn) {
            if (prs) ctx.draw_rect(b.rect, icon_prs, 0.0f, 0.0f);
            else if (hov) ctx.draw_rect(b.rect, icon_hov, 0.0f, 0.0f);
        } else if (b.primary_pill) {
            const ktui::Color bg = prs ? pill_prs : (hov ? pill_hov : pill_bg);
            ctx.draw_rect(b.rect, bg, 6.0f, 0.0f);
            ctx.draw_rect(b.rect, pill_border, 6.0f, 1.0f);
        } else if (prs) {
            ctx.draw_rect(b.rect, icon_prs, 6.0f, 0.0f);
        } else if (hov) {
            ctx.draw_rect(b.rect, icon_hov, 6.0f, 0.0f);
        }

        const ktui::Color fg = (b.id == kTopClose && (hov || prs))
            ? ktui::Color{1.0f, 1.0f, 1.0f, 1.0f}
            : (b.disabled ? fg_dis : fg_norm);
        if (b.primary_pill && !b.label.empty()) {
            const ktui::Rect ir = ktui::Rect::from_xywh(
                std::round(b.rect.min_x + 11.0f),
                std::round(b.rect.min_y + (b.rect.height() - kIconGlyphSz) * 0.5f),
                kIconGlyphSz, kIconGlyphSz);
            if (b.svg) ktui::SvgEngine::draw_svg_path(ctx, b.svg, 24.0f, 24.0f, ir, fg);
            const ktui::Vec2 ts = ktui::TextMeasure::measure(b.label, 13.0f);
            ctx.draw_text(b.label,
                          ktui::PointF{std::round(ir.max_x + 7.0f),
                                       std::round(b.rect.min_y + (b.rect.height() - ts.y) * 0.5f)},
                          13.0f, fg);
        } else if (b.svg) {
            const float gsz = is_caption_btn ? 13.0f : kIconGlyphSz;
            const ktui::Rect ir = ktui::Rect::from_xywh(
                std::round(b.rect.min_x + (b.rect.width() - gsz) * 0.5f),
                std::round(b.rect.min_y + (b.rect.height() - gsz) * 0.5f),
                gsz, gsz);
            ktui::SvgEngine::draw_svg_path(ctx, b.svg, 24.0f, 24.0f, ir, fg);
        }
    }

    // Centered calm filename (matching Win11 Photos "9059.png")
    const std::string& title = m_snap.file_name;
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
                          13.0f, m_snap.has_image ? fg_norm : fg_muted);
            ctx.pop_clip();
        }
    }

    // Subtle index counter to the left of window caption buttons when browsing a folder
    if (!m_snap.index_text.empty()) {
        const ktui::Vec2 is = ktui::TextMeasure::measure(m_snap.index_text, 12.0f);
        if (right_start - is.x - 14.0f > left_end + 160.0f) {
            ctx.draw_text(m_snap.index_text,
                          ktui::PointF{std::round(right_start - is.x - 14.0f),
                                       std::round((sz.y - is.y) * 0.5f)},
                          12.0f, fg_muted);
        }
    }
}

int RenderPhotoTopBar::hit_test(ktui::PointF p) const noexcept {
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
    std::vector<ktui::MenuFlyoutItem> items;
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
    items.push_back(ktui::MenuFlyoutItem::separator());
    items.push_back(ktui::MenuFlyoutItem("适应窗口")
        .svg(icons::kPathZoomFit)
        .shortcut("0")
        .disabled(no_img)
        .on_click([cb = m_actions.on_zoom_fit]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem("100% 实际大小")
        .svg(kPathActualSize)
        .shortcut("1")
        .disabled(no_img)
        .on_click([cb = m_actions.on_zoom_set_percent]() { if (cb) cb(100.0f); }));
    items.push_back(ktui::MenuFlyoutItem::separator());
    items.push_back(ktui::MenuFlyoutItem(m_snap.is_dark ? "切换为浅色主题" : "切换为深色主题")
        .svg(icons::kPathTheme)
        .on_click([cb = m_actions.on_toggle_theme]() { if (cb) cb(); }));
    items.push_back(ktui::MenuFlyoutItem("窗口置顶")
        .svg(icons::kPathPin)
        .is_checkable(true)
        .checked(m_snap.always_on_top)
        .on_click([cb = m_actions.on_toggle_always_on_top, cur = m_snap.always_on_top]() {
            if (cb) cb(!cur);
        }));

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
        case kTopMinimize:    if (m_actions.on_minimize) m_actions.on_minimize(); break;
        case kTopMaximize:    if (m_actions.on_maximize_toggle) m_actions.on_maximize_toggle(); break;
        case kTopClose:       if (m_actions.on_close) m_actions.on_close(); break;
        default: break;
    }
}

ktui::InputMessageResult RenderPhotoTopBar::handle_input_message(const ktui::InputMessage& msg) {
    if (msg.kind != ktui::InputMessageKind::Pointer || !msg.pointer) {
        return ktui::InputMessageResult::Ignored;
    }
    const auto& ev = *msg.pointer;
    if (ev.kind_tag == ktui::PointerEventKind::Hover || ev.kind_tag == ktui::PointerEventKind::Move) {
        const int h = hit_test(ev.local_position);
        if (h != m_hovered) {
            m_hovered = h;
            cursor_shape = (h >= 0) ? ktui::CursorShape::PointingHand : ktui::CursorShape::Arrow;
            mark_needs_paint();
        }
        return (h >= 0 || m_pressed >= 0) ? ktui::InputMessageResult::Handled : ktui::InputMessageResult::Ignored;
    }
    if (ev.kind_tag == ktui::PointerEventKind::Exit) {
        if (m_hovered != -1 || m_pressed != -1) {
            m_hovered = -1;
            m_pressed = -1;
            cursor_shape = ktui::CursorShape::Arrow;
            mark_needs_paint();
        }
        return ktui::InputMessageResult::Ignored;
    }
    if (ev.kind_tag == ktui::PointerEventKind::Down && ev.button == ktui::PointerButton::Primary) {
        const int h = hit_test(ev.local_position);
        if (h >= 0) {
            m_pressed = h;
            mark_needs_paint();
            return ktui::InputMessageResult::Handled;
        }
    }
    if (ev.kind_tag == ktui::PointerEventKind::Up && m_pressed >= 0) {
        const int p = m_pressed;
        m_pressed = -1;
        mark_needs_paint();
        if (hit_test(ev.local_position) == p && p < static_cast<int>(m_btns.size())) {
            trigger(m_btns[static_cast<size_t>(p)].id, m_btns[static_cast<size_t>(p)].rect);
        }
        return ktui::InputMessageResult::Handled;
    }
    return ktui::InputMessageResult::Ignored;
}

// ==================== RenderPhotoBottomBar ====================

RenderPhotoBottomBar::RenderPhotoBottomBar(ChromeActions actions)
    : m_actions(std::move(actions)) {
    cursor_shape = ktui::CursorShape::Arrow;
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
        "", icons::kPathPrev, false, false, false, false, !m_snap.can_navigate, kBotPrev
    });
    lx += kIconBtnSz + 2.0f;

    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(lx, y, kIconBtnSz, kIconBtnSz),
        "", icons::kPathNext, false, false, false, false, !m_snap.can_navigate, kBotNext
    });
    lx += kIconBtnSz + 10.0f;
    m_dims_x = lx;

    // Center: [i Info] [Fit] (matching Win11 Photos bottom center)
    const float center_w = kIconBtnSz * 2.0f + 6.0f;
    const float cx0 = std::round((w - center_w) * 0.5f);
    if (cx0 > m_dims_x + 110.0f) {
        m_btns.push_back(Btn{
            ktui::Rect::from_xywh(cx0, y, kIconBtnSz, kIconBtnSz),
            "", icons::kPathInfo, false, false, true, m_snap.info_open, false, kBotInfo
        });
        m_btns.push_back(Btn{
            ktui::Rect::from_xywh(cx0 + kIconBtnSz + 6.0f, y, kIconBtnSz, kIconBtnSz),
            "", icons::kPathZoomFit, false, false, false, false, !m_snap.has_image, kBotFit
        });
    }

    // Right: [1:1] [100% v] [Fullscreen] (matching Win11 Photos bottom right)
    float rx = w - 12.0f;
    rx -= kIconBtnSz;
    m_btns.push_back(Btn{
        ktui::Rect::from_xywh(rx, y, kIconBtnSz, kIconBtnSz),
        "", icons::kPathFullscreen, false, false, true, m_snap.is_fullscreen, false, kBotFullscreen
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
        "", kPathActualSize, false, false, false, false, !m_snap.has_image, kBotActual
    });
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
    const ktui::Color pill_bg = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.065f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.045f};
    const ktui::Color pill_border = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.08f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.07f};

    // Left dimensions readout (e.g. [icon] 800 × 450)
    if (!m_snap.dimensions_text.empty()) {
        const ktui::Rect dr = ktui::Rect::from_xywh(
            m_dims_x, std::round((sz.y - 14.0f) * 0.5f), 14.0f, 14.0f);
        ktui::SvgEngine::draw_svg_path(ctx, kPathDimensions, 24.0f, 24.0f, dr, fg_muted);
        const ktui::Vec2 ds = ktui::TextMeasure::measure(m_snap.dimensions_text, 12.0f);
        ctx.draw_text(m_snap.dimensions_text,
                      ktui::PointF{m_dims_x + 20.0f, std::round((sz.y - ds.y) * 0.5f)},
                      12.0f, fg_muted);
    }

    for (int i = 0; i < static_cast<int>(m_btns.size()); ++i) {
        const auto& b = m_btns[static_cast<size_t>(i)];
        const bool hov = (!b.disabled && m_hovered == i);
        const bool prs = (!b.disabled && m_pressed == i);

        if (b.pill) {
            ctx.draw_rect(b.rect, prs ? icon_prs : (hov ? toggle_bg : pill_bg), 5.0f, 0.0f);
            ctx.draw_rect(b.rect, pill_border, 5.0f, 1.0f);
        } else if (b.toggle && b.checked) {
            ctx.draw_rect(b.rect, toggle_bg, 6.0f, 0.0f);
        } else if (prs) {
            ctx.draw_rect(b.rect, icon_prs, 6.0f, 0.0f);
        } else if (hov) {
            ctx.draw_rect(b.rect, icon_hov, 6.0f, 0.0f);
        }

        const ktui::Color fg = b.disabled ? fg_dis : fg_norm;
        if (b.pill) {
            const ktui::Vec2 ls = ktui::TextMeasure::measure(b.label, 12.0f);
            const float tx = std::round(b.rect.min_x + 10.0f);
            const float ty = std::round(b.rect.min_y + (b.rect.height() - ls.y) * 0.5f);
            ctx.draw_text(b.label, ktui::PointF{tx, ty}, 12.0f, fg);
            if (b.chevron) {
                const ktui::Rect cr = ktui::Rect::from_xywh(
                    std::round(b.rect.max_x - 18.0f),
                    std::round(b.rect.min_y + (b.rect.height() - 12.0f) * 0.5f),
                    12.0f, 12.0f);
                ktui::SvgEngine::draw_svg_path(ctx, kPathChevronDown, 24.0f, 24.0f, cr, b.disabled ? fg_dis : fg_muted);
            }
        } else if (b.svg) {
            const ktui::Rect ir = ktui::Rect::from_xywh(
                std::round(b.rect.min_x + (b.rect.width() - kIconGlyphSz) * 0.5f),
                std::round(b.rect.min_y + (b.rect.height() - kIconGlyphSz) * 0.5f),
                kIconGlyphSz, kIconGlyphSz);
            ktui::SvgEngine::draw_svg_path(ctx, b.svg, 24.0f, 24.0f, ir, fg);
        }
    }
}

int RenderPhotoBottomBar::hit_test(ktui::PointF p) const noexcept {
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
        case kBotInfo:       if (m_actions.on_toggle_info) m_actions.on_toggle_info(!m_snap.info_open); break;
        case kBotFit:        if (m_actions.on_zoom_fit) m_actions.on_zoom_fit(); break;
        case kBotActual:     if (m_actions.on_zoom_set_percent) m_actions.on_zoom_set_percent(100.0f); break;
        case kBotZoomPill:   open_zoom_menu(rect); break;
        case kBotFullscreen: if (m_actions.on_toggle_fullscreen) m_actions.on_toggle_fullscreen(!m_snap.is_fullscreen); break;
        default: break;
    }
}

ktui::InputMessageResult RenderPhotoBottomBar::handle_input_message(const ktui::InputMessage& msg) {
    if (msg.kind != ktui::InputMessageKind::Pointer || !msg.pointer) {
        return ktui::InputMessageResult::Ignored;
    }
    const auto& ev = *msg.pointer;
    if (ev.kind_tag == ktui::PointerEventKind::Hover || ev.kind_tag == ktui::PointerEventKind::Move) {
        const int h = hit_test(ev.local_position);
        if (h != m_hovered) {
            m_hovered = h;
            cursor_shape = (h >= 0) ? ktui::CursorShape::PointingHand : ktui::CursorShape::Arrow;
            mark_needs_paint();
        }
        return (h >= 0 || m_pressed >= 0) ? ktui::InputMessageResult::Handled : ktui::InputMessageResult::Ignored;
    }
    if (ev.kind_tag == ktui::PointerEventKind::Exit) {
        if (m_hovered != -1 || m_pressed != -1) {
            m_hovered = -1;
            m_pressed = -1;
            cursor_shape = ktui::CursorShape::Arrow;
            mark_needs_paint();
        }
        return ktui::InputMessageResult::Ignored;
    }
    if (ev.kind_tag == ktui::PointerEventKind::Down && ev.button == ktui::PointerButton::Primary) {
        const int h = hit_test(ev.local_position);
        if (h >= 0) {
            m_pressed = h;
            mark_needs_paint();
            return ktui::InputMessageResult::Handled;
        }
    }
    if (ev.kind_tag == ktui::PointerEventKind::Up && m_pressed >= 0) {
        const int p = m_pressed;
        m_pressed = -1;
        mark_needs_paint();
        if (hit_test(ev.local_position) == p && p < static_cast<int>(m_btns.size())) {
            trigger(m_btns[static_cast<size_t>(p)].id, m_btns[static_cast<size_t>(p)].rect);
        }
        return ktui::InputMessageResult::Handled;
    }
    return ktui::InputMessageResult::Ignored;
}

} // namespace kphoto
