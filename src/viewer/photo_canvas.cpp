#include "photo_canvas.hpp"

#include <algorithm>
#include <cmath>

namespace kphoto {

namespace {

constexpr float kMinZoom = 0.05f;
constexpr float kMaxZoom = 32.0f;
constexpr float kZoomStep = 1.20f;
constexpr float kFitMargin = 24.0f;

} // namespace

RenderPhotoCanvas::RenderPhotoCanvas() {
    cursor_shape = ktui::CursorShape::Arrow;
}

void RenderPhotoCanvas::set_image(std::shared_ptr<DecodedImage> img) {
    m_image = std::move(img);
    m_loading = false;
    m_loading_name.clear();
    m_fit_mode = true;
    m_pan = {0.0f, 0.0f};
    m_last_anim_frame = 0;
    m_anim_revision = 0;
    m_scale = compute_fit_scale();
    mark_needs_paint();
    notify_zoom();
}

void RenderPhotoCanvas::set_loading(bool loading, std::string loading_name) {
    m_loading = loading;
    m_loading_name = std::move(loading_name);
    mark_needs_paint();
}

void RenderPhotoCanvas::set_transparent_bg_style(TransparentBgStyle style) {
    if (m_transparent_bg == style) return;
    m_transparent_bg = style;
    mark_needs_paint();
}

void RenderPhotoCanvas::set_upscale_small_images(bool upscale) {
    if (m_upscale_small_images == upscale) return;
    m_upscale_small_images = upscale;
    if (m_fit_mode) {
        m_pan = {0.0f, 0.0f};
        m_scale = compute_fit_scale();
        mark_needs_paint();
        notify_zoom();
    }
}

void RenderPhotoCanvas::set_fullscreen_mode(bool fs) {
    if (m_fullscreen_mode == fs) return;
    m_fullscreen_mode = fs;
    m_edge_bottom_active = false;
    if (m_fit_mode) {
        m_pan = {0.0f, 0.0f};
        m_scale = compute_fit_scale();
    } else {
        clamp_pan();
    }
    mark_needs_paint();
    notify_zoom();
}

float RenderPhotoCanvas::compute_fit_scale() const noexcept {
    if (!m_image || !m_image->ok()) return 1.0f;
    const ktui::Vec2 sz = size();
    const float margin = m_fullscreen_mode ? 0.0f : kFitMargin;
    const float vw = std::max(1.0f, sz.x - margin * 2.0f);
    const float vh = std::max(1.0f, sz.y - margin * 2.0f);
    const float iw = static_cast<float>(m_image->original_width);
    const float ih = static_cast<float>(m_image->original_height);
    if (iw <= 0.0f || ih <= 0.0f) return 1.0f;
    const float s = std::min(vw / iw, vh / ih);
    // In fullscreen or when upscale-small-images is enabled, allow fitting small images up to viewport
    if (m_fullscreen_mode || m_upscale_small_images || m_image->is_svg) {
        return std::clamp(s, kMinZoom, kMaxZoom);
    }
    return std::clamp(std::min(1.0f, s), kMinZoom, kMaxZoom);
}

float RenderPhotoCanvas::effective_scale() const noexcept {
    return m_fit_mode ? compute_fit_scale() : m_scale;
}

float RenderPhotoCanvas::current_zoom_percent() const noexcept {
    return effective_scale() * 100.0f;
}

void RenderPhotoCanvas::notify_zoom() {
    if (m_on_zoom_changed) {
        m_on_zoom_changed(current_zoom_percent());
    }
}

void RenderPhotoCanvas::clamp_pan() noexcept {
    if (!m_image || !m_image->ok()) {
        m_pan = {0.0f, 0.0f};
        return;
    }
    const ktui::Vec2 sz = size();
    const float sc = effective_scale();
    const float dw = static_cast<float>(m_image->original_width) * sc;
    const float dh = static_cast<float>(m_image->original_height) * sc;

    const float max_x = std::max(0.0f, (dw - sz.x) * 0.5f + 48.0f);
    const float max_y = std::max(0.0f, (dh - sz.y) * 0.5f + 48.0f);
    if (dw <= sz.x) m_pan.x = 0.0f;
    else m_pan.x = std::clamp(m_pan.x, -max_x, max_x);

    if (dh <= sz.y) m_pan.y = 0.0f;
    else m_pan.y = std::clamp(m_pan.y, -max_y, max_y);
}

void RenderPhotoCanvas::zoom_at_point(float target_scale, ktui::PointF local_anchor) {
    if (!m_image || !m_image->ok()) return;
    const float old_scale = effective_scale();
    const float new_scale = std::clamp(target_scale, kMinZoom, kMaxZoom);
    if (std::abs(new_scale - old_scale) < 1e-4f) return;

    const ktui::Vec2 sz = size();
    const float cx = sz.x * 0.5f;
    const float cy = sz.y * 0.5f;
    const float ratio = new_scale / std::max(1e-4f, old_scale);

    // Keep pixel under local_anchor stationary during zoom
    m_pan.x = (local_anchor.x - cx) * (1.0f - ratio) + m_pan.x * ratio;
    m_pan.y = (local_anchor.y - cy) * (1.0f - ratio) + m_pan.y * ratio;
    m_fit_mode = false;
    m_scale = new_scale;
    clamp_pan();
    mark_needs_paint();
    notify_zoom();
}

void RenderPhotoCanvas::zoom_in() {
    const ktui::Vec2 sz = size();
    zoom_at_point(effective_scale() * kZoomStep, {sz.x * 0.5f, sz.y * 0.5f});
}

void RenderPhotoCanvas::zoom_out() {
    const ktui::Vec2 sz = size();
    zoom_at_point(effective_scale() / kZoomStep, {sz.x * 0.5f, sz.y * 0.5f});
}

void RenderPhotoCanvas::zoom_fit() {
    if (!m_image || !m_image->ok()) return;
    m_fit_mode = true;
    m_pan = {0.0f, 0.0f};
    m_scale = compute_fit_scale();
    mark_needs_paint();
    notify_zoom();
}

void RenderPhotoCanvas::zoom_actual_size() {
    zoom_set_percent(100.0f);
}

void RenderPhotoCanvas::zoom_set_percent(float pct) {
    if (!m_image || !m_image->ok()) return;
    const ktui::Vec2 sz = size();
    zoom_at_point(pct / 100.0f, {sz.x * 0.5f, sz.y * 0.5f});
}

void RenderPhotoCanvas::rotate_90(bool clockwise) {
    if (!m_image || !m_image->ok() || m_image->is_svg || !m_image->buffer) return;
    auto rotated = rotate_image_90(*m_image->buffer, clockwise);
    if (!rotated) return;
    m_image->buffer = std::move(rotated);
    if (m_image->is_multipage() && m_image->current_page < m_image->pages.size()) {
        m_image->pages[m_image->current_page] = m_image->buffer;
    }
    m_image->original_width = m_image->buffer->width;
    m_image->original_height = m_image->buffer->height;
    m_last_anim_frame = 0;
    m_anim_revision = 0;
    if (m_fit_mode) {
        m_pan = {0.0f, 0.0f};
        m_scale = compute_fit_scale();
    } else {
        clamp_pan();
    }
    mark_needs_paint();
    notify_zoom();
}

void RenderPhotoCanvas::flip(bool horizontal) {
    if (!m_image || !m_image->ok() || m_image->is_svg || !m_image->buffer) return;
    auto flipped = flip_image(*m_image->buffer, horizontal);
    if (!flipped) return;
    m_image->buffer = std::move(flipped);
    if (m_image->is_multipage() && m_image->current_page < m_image->pages.size()) {
        m_image->pages[m_image->current_page] = m_image->buffer;
    }
    m_last_anim_frame = 0;
    m_anim_revision = 0;
    mark_needs_paint();
}

bool RenderPhotoCanvas::set_page(size_t page_index) {
    if (!m_image || !m_image->is_multipage()) return false;
    if (page_index >= m_image->pages.size() || page_index == m_image->current_page) return false;
    auto& page_buf = m_image->pages[page_index];
    if (!page_buf || !page_buf->valid()) return false;

    m_image->current_page = page_index;
    m_image->buffer = page_buf;
    m_image->original_width = page_buf->width;
    m_image->original_height = page_buf->height;
    m_last_anim_frame = 0;
    m_anim_revision = 0;
    if (m_fit_mode) {
        m_pan = {0.0f, 0.0f};
        m_scale = compute_fit_scale();
    } else {
        clamp_pan();
    }
    mark_needs_paint();
    notify_zoom();
    return true;
}

bool RenderPhotoCanvas::step_page(int delta) {
    if (!m_image || !m_image->is_multipage()) return false;
    const int n = static_cast<int>(m_image->pages.size());
    const int next = ((static_cast<int>(m_image->current_page) + delta) % n + n) % n;
    return set_page(static_cast<size_t>(next));
}

bool RenderPhotoCanvas::needs_animation_tick() const noexcept {
    return m_image && m_image->is_animated();
}

bool RenderPhotoCanvas::tick_animation() {
    if (!m_image || !m_image->ok() || !m_image->buffer || !m_image->buffer->is_animated()) {
        return false;
    }
    const size_t fi = m_image->buffer->sample_frame_index(std::chrono::steady_clock::now());
    if (fi != m_last_anim_frame) {
        m_last_anim_frame = fi;
        ++m_anim_revision;
        mark_needs_paint();
        return true;
    }
    return false;
}

void RenderPhotoCanvas::perform_layout() {
    const auto c = constraints();
    const float w = std::isfinite(c.max_width) ? c.max_width : 640.0f;
    const float h = std::isfinite(c.max_height) ? c.max_height : 480.0f;
    set_size({std::max(1.0f, w), std::max(1.0f, h)});
    if (m_fit_mode) {
        m_scale = compute_fit_scale();
        m_pan = {0.0f, 0.0f};
    } else {
        clamp_pan();
    }
}

void RenderPhotoCanvas::paint(ktui::PaintContext& ctx) {
    const auto& theme = ktui::ThemeContext::current();
    const ktui::Vec2 sz = size();
    const ktui::Rect bounds = ktui::Rect::from_xywh(0.0f, 0.0f, sz.x, sz.y);

    // Borderless full-bleed canvas (pure cinema black in fullscreen, transparent over Mica in windowed mode)
    ctx.push_clip(bounds, 0.0f);
    if (m_fullscreen_mode) {
        ctx.draw_rect(bounds, ktui::Color{0.0f, 0.0f, 0.0f, 1.0f}, 0.0f, 0.0f);
    }

    if (!m_image) {
        if (m_loading) {
            const std::string title = "正在加载...";
            const ktui::Vec2 ts = ktui::TextMeasure::measure(title, 18.0f, ktui::FontWeight::SemiBold);
            const float cy = sz.y * 0.5f;
            ctx.draw_text(title, ktui::PointF{(sz.x - ts.x) * 0.5f, cy - 18.0f}, 18.0f, theme.colors.text_primary, ktui::FontWeight::SemiBold);
            if (!m_loading_name.empty()) {
                const ktui::Vec2 ns = ktui::TextMeasure::measure(m_loading_name, 13.0f);
                ctx.draw_text(m_loading_name, ktui::PointF{(sz.x - ns.x) * 0.5f, cy + 12.0f}, 13.0f, theme.colors.text_secondary);
            }
            ctx.pop_clip();
            return;
        }
        const std::string title = "KPhoto";
        const std::string sub = "点击左上角「打开」按钮，或直接拖入任意图片开始浏览";
        const std::string fmts = "支持 JPEG / PNG / APNG / WebP / HEIC / AVIF / GIF / BMP / TIFF / PSD / HDR / TGA / DDS / PNM / QOI / ICO / SVG / RAW";
        const ktui::Vec2 ts = ktui::TextMeasure::measure(title, 26.0f, ktui::FontWeight::SemiBold);
        const ktui::Vec2 ss = ktui::TextMeasure::measure(sub, 13.5f);
        const ktui::Vec2 fs = ktui::TextMeasure::measure(fmts, 11.5f);
        const float cy = sz.y * 0.5f;
        ctx.draw_text(title, ktui::PointF{(sz.x - ts.x) * 0.5f, cy - 36.0f}, 26.0f, theme.colors.text_primary, ktui::FontWeight::SemiBold);
        ctx.draw_text(sub, ktui::PointF{(sz.x - ss.x) * 0.5f, cy + 4.0f}, 13.5f, theme.colors.text_secondary);
        ctx.draw_text(fmts, ktui::PointF{(sz.x - fs.x) * 0.5f, cy + 28.0f}, 11.5f, theme.colors.text_disabled);
        ctx.pop_clip();
        return;
    }

    if (!m_image->ok()) {
        const std::string title = "无法打开图像";
        const std::string err = m_image->error_message.empty() ? "未知解码错误" : m_image->error_message;
        const ktui::Vec2 ts = ktui::TextMeasure::measure(title, 18.0f, ktui::FontWeight::SemiBold);
        const ktui::Vec2 es = ktui::TextMeasure::measure(err, 13.0f);
        const float cy = sz.y * 0.5f;
        ctx.draw_text(title, ktui::PointF{(sz.x - ts.x) * 0.5f, cy - 20.0f}, 18.0f, theme.colors.text_primary, ktui::FontWeight::SemiBold);
        ctx.draw_text(err, ktui::PointF{(sz.x - es.x) * 0.5f, cy + 10.0f}, 13.0f, theme.colors.text_secondary);
        ctx.pop_clip();
        return;
    }

    const float sc = effective_scale();
    const float dw = static_cast<float>(m_image->original_width) * sc;
    const float dh = static_cast<float>(m_image->original_height) * sc;
    const float x0 = std::round((sz.x - dw) * 0.5f + m_pan.x);
    const float y0 = std::round((sz.y - dh) * 0.5f + m_pan.y);
    const ktui::Rect dst = ktui::Rect::from_xywh(x0, y0, dw, dh);

    // Alpha backdrop behind image (clipped to visible portion of dst)
    const ktui::Rect vis_dst{
        std::max(dst.min_x, 0.0f),
        std::max(dst.min_y, 0.0f),
        std::min(dst.max_x, sz.x),
        std::min(dst.max_y, sz.y),
    };
    if (vis_dst.width() > 0.0f && vis_dst.height() > 0.0f &&
        m_transparent_bg != TransparentBgStyle::Transparent) {
        if (m_transparent_bg == TransparentBgStyle::SolidDark) {
            ctx.draw_rect(vis_dst, ktui::Color{0.10f, 0.105f, 0.12f, 1.0f}, 0.0f, 0.0f);
        } else if (m_transparent_bg == TransparentBgStyle::SolidLight) {
            ctx.draw_rect(vis_dst, ktui::Color{0.94f, 0.95f, 0.96f, 1.0f}, 0.0f, 0.0f);
        } else {
            const ktui::Color c1 = theme.is_dark
                ? ktui::Color{0.16f, 0.165f, 0.18f, 1.0f}
                : ktui::Color{0.88f, 0.89f, 0.91f, 1.0f};
            const ktui::Color c2 = theme.is_dark
                ? ktui::Color{0.12f, 0.125f, 0.14f, 1.0f}
                : ktui::Color{0.95f, 0.96f, 0.97f, 1.0f};
            ctx.draw_rect(vis_dst, c1, 0.0f, 0.0f);
            // Only draw individual checkerboard tiles when tile count is reasonable
            constexpr float kTile = 12.0f;
            if (vis_dst.width() * vis_dst.height() <= 2600.0f * 1600.0f) {
                ctx.push_clip(vis_dst, 0.0f);
                const int ix0 = static_cast<int>(std::floor((vis_dst.min_x - dst.min_x) / kTile));
                const int iy0 = static_cast<int>(std::floor((vis_dst.min_y - dst.min_y) / kTile));
                const int ix1 = static_cast<int>(std::ceil((vis_dst.max_x - dst.min_x) / kTile));
                const int iy1 = static_cast<int>(std::ceil((vis_dst.max_y - dst.min_y) / kTile));
                for (int iy = iy0; iy < iy1; ++iy) {
                    for (int ix = ix0; ix < ix1; ++ix) {
                        if (((ix + iy) & 1) == 0) continue;
                        ctx.draw_rect(
                            ktui::Rect::from_xywh(dst.min_x + ix * kTile, dst.min_y + iy * kTile, kTile, kTile),
                            c2, 0.0f, 0.0f);
                    }
                }
                ctx.pop_clip();
            }
        }
    }

    if (m_image->is_svg) {
        ktui::SvgEngine::draw_svg_xml_color(ctx, m_image->svg_xml, dst, 1.0f);
    } else if (m_image->buffer && m_image->buffer->valid()) {
        const auto& buf = *m_image->buffer;
        const uint8_t* px = nullptr;
        uint32_t rev = 0;
        if (buf.is_animated()) {
            const size_t fi = buf.sample_frame_index(std::chrono::steady_clock::now());
            if (fi != m_last_anim_frame) {
                m_last_anim_frame = fi;
                ++m_anim_revision;
            }
            px = buf.frames[fi].pixels.data();
            rev = m_anim_revision;
        } else {
            px = buf.frames.empty() ? buf.pixels.data() : buf.frames.front().pixels.data();
        }
        ctx.draw_direct_image(buf.cache_key, dst, buf.width, buf.height, px, 0.0f,
                              ktui::Color{1.0f, 1.0f, 1.0f, 1.0f},
                              ktui::Rect{0.0f, 0.0f, 1.0f, 1.0f}, rev);
    }

    ctx.pop_clip();
}

ktui::InputMessageResult RenderPhotoCanvas::handle_input_message(const ktui::InputMessage& msg) {
    if (msg.kind != ktui::InputMessageKind::Pointer || !msg.pointer) {
        return ktui::InputMessageResult::Ignored;
    }

    const auto& ev = *msg.pointer;

    if (m_fullscreen_mode && m_on_edge_hover &&
        (ev.kind_tag == ktui::PointerEventKind::Hover || ev.kind_tag == ktui::PointerEventKind::Move)) {
        const float h = size().y;
        const bool near_bot = (h > 80.0f && ev.local_position.y >= h - 56.0f);
        if (near_bot != m_edge_bottom_active) {
            m_edge_bottom_active = near_bot;
            m_on_edge_hover(near_bot);
        }
    }

    if (ev.kind_tag == ktui::PointerEventKind::Scroll) {
        if (!m_image || !m_image->ok()) return ktui::InputMessageResult::Ignored;
        const float dy = ev.delta.y;
        if (std::abs(dy) > 1e-4f) {
            const bool ctrl = ev.modifiers.ctrl;
            const bool do_navigate = (m_wheel_behavior == WheelBehavior::Navigate) ? !ctrl : ctrl;
            // KerneTile scroll convention: wheel up -> dy < 0, wheel down -> dy > 0
            if (do_navigate && m_on_navigate_step) {
                m_on_navigate_step(dy < 0.0f ? -1 : 1);
                return ktui::InputMessageResult::Handled;
            }
            const float factor = (dy < 0.0f) ? kZoomStep : (1.0f / kZoomStep);
            zoom_at_point(effective_scale() * factor, ev.local_position);
            return ktui::InputMessageResult::Handled;
        }
        return ktui::InputMessageResult::Ignored;
    }

    if (ev.kind_tag == ktui::PointerEventKind::PanZoomUpdate) {
        if (!m_image || !m_image->ok()) return ktui::InputMessageResult::Ignored;
        if (ev.scale > 0.01f && std::abs(ev.scale - 1.0f) > 1e-3f) {
            zoom_at_point(effective_scale() * ev.scale, ev.local_position);
            return ktui::InputMessageResult::Handled;
        }
        return ktui::InputMessageResult::Ignored;
    }

    if (ev.kind_tag == ktui::PointerEventKind::Up && ev.button == ktui::PointerButton::Secondary) {
        if (m_on_context_menu) {
            m_on_context_menu(ev.local_position);
            return ktui::InputMessageResult::Handled;
        }
    }

    if (ev.kind_tag == ktui::PointerEventKind::Down && ev.button == ktui::PointerButton::Primary) {
        // Double-click toggles Fit <-> 100% (or opens file picker when empty)
        const uint64_t now_ms = ev.timestamp_ms;
        const float dx = ev.local_position.x - m_last_click_pos.x;
        const float dy = ev.local_position.y - m_last_click_pos.y;
        const bool is_dbl = (m_last_click_ms > 0 && now_ms >= m_last_click_ms &&
                             (now_ms - m_last_click_ms) <= 360 &&
                             (dx * dx + dy * dy) <= 36.0f);
        m_last_click_ms = now_ms;
        m_last_click_pos = ev.local_position;

        if (is_dbl) {
            m_last_click_ms = 0;
            if (!m_image) {
                if (m_on_open_requested) m_on_open_requested();
            } else if (m_image->ok()) {
                if (m_fit_mode) {
                    zoom_at_point(1.0f, ev.local_position);
                } else {
                    zoom_fit();
                }
            }
            return ktui::InputMessageResult::Handled;
        }

        if (m_image && m_image->ok()) {
            m_dragging = true;
            m_drag_last = ev.local_position;
            cursor_shape = ktui::CursorShape::PointingHand;
            return ktui::InputMessageResult::Handled;
        }
    }

    if (ev.kind_tag == ktui::PointerEventKind::Move && m_dragging) {
        const float dx = ev.local_position.x - m_drag_last.x;
        const float dy = ev.local_position.y - m_drag_last.y;
        m_drag_last = ev.local_position;
        if (std::abs(dx) > 0.0f || std::abs(dy) > 0.0f) {
            m_pan.x += dx;
            m_pan.y += dy;
            clamp_pan();
            mark_needs_paint();
        }
        return ktui::InputMessageResult::Handled;
    }

    if ((ev.kind_tag == ktui::PointerEventKind::Up || ev.kind_tag == ktui::PointerEventKind::Cancel) && m_dragging) {
        m_dragging = false;
        cursor_shape = ktui::CursorShape::Arrow;
        return ktui::InputMessageResult::Handled;
    }

    return ktui::InputMessageResult::Ignored;
}

} // namespace kphoto
