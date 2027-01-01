#include "photo_canvas.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace kphoto {

namespace {

constexpr float kMinZoom = 0.05f;
constexpr float kMaxZoom = 32.0f;
constexpr float kZoomStep = 1.20f;
constexpr float kFitMargin = 24.0f;

} // namespace

RenderPhotoCanvas::RenderPhotoCanvas() {
    cursor_shape = ktui::CursorShape::Arrow;
    on_pointer_hover = [this](ktui::PointerEvent& ev) {
        if (m_fullscreen_mode && m_on_edge_hover) {
            const float h = size().y;
            const bool near_bot = (h > 80.0f && ev.local_position.y >= h - 56.0f);
            if (near_bot != m_edge_bottom_active) {
                m_edge_bottom_active = near_bot;
                m_on_edge_hover(near_bot);
            }
        }
        if (m_eyedropper_active && m_on_eyedropper_hover) {
            uint32_t px = 0, py = 0;
            uint8_t r = 0, g = 0, b = 0, a = 0;
            const bool ok = sample_pixel_at(ev.local_position, px, py, r, g, b, a);
            m_on_eyedropper_hover(ok, px, py, r, g, b, a);
        }
        if (m_crop_active && !m_crop_dragging) {
            cursor_shape = cursor_for_crop_mode(hit_test_crop_handle(ev.local_position));
        }
    };
    on_pointer_exit = [this](ktui::PointerEvent&) {
        if (m_eyedropper_active && m_on_eyedropper_hover) {
            m_on_eyedropper_hover(false, 0, 0, 0, 0, 0, 0);
        }
    };
}

void RenderPhotoCanvas::set_image(std::shared_ptr<DecodedImage> img) {
    m_image = std::move(img);
    m_loading = false;
    m_fit_mode = true;
    m_pan = {0.0f, 0.0f};
    m_anim_frame_idx = 0;
    m_anim_revision = 0;
    m_anim_paused = false;
    m_anim_speed = 1.0f;
    m_anim_accum_ms = 0.0;
    m_anim_last_tick = std::chrono::steady_clock::now();
    m_crop_active = false;
    m_crop_dragging = false;
    m_crop_has_rect = false;
    cursor_shape = m_eyedropper_active ? ktui::CursorShape::Crosshair : ktui::CursorShape::Arrow;
    m_scale = compute_fit_scale();
    mark_needs_paint();
    notify_zoom();
}

void RenderPhotoCanvas::upgrade_image_buffer(std::shared_ptr<DecodedImage> img) {
    if (!img || !img->ok()) return;
    m_image = std::move(img);
    m_loading = false;
    m_anim_frame_idx = 0;
    m_anim_revision = 0;
    m_anim_accum_ms = 0.0;
    m_anim_last_tick = std::chrono::steady_clock::now();
    mark_needs_paint();
}

void RenderPhotoCanvas::set_loading(bool loading) {
    if (m_loading == loading) return;
    m_loading = loading;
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

    // Keep at least a visible portion of the image inside the viewport without snapping to center
    const float keep_x = std::min(dw * 0.25f, 64.0f);
    const float keep_y = std::min(dh * 0.25f, 64.0f);
    const float max_x = std::max(0.0f, (sz.x + dw) * 0.5f - keep_x);
    const float max_y = std::max(0.0f, (sz.y + dh) * 0.5f - keep_y);
    m_pan.x = std::clamp(m_pan.x, -max_x, max_x);
    m_pan.y = std::clamp(m_pan.y, -max_y, max_y);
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

    // Keep pixel under local_anchor strictly stationary during zoom
    m_pan.x = (local_anchor.x - cx) * (1.0f - ratio) + m_pan.x * ratio;
    m_pan.y = (local_anchor.y - cy) * (1.0f - ratio) + m_pan.y * ratio;
    m_fit_mode = false;
    m_scale = new_scale;

    // When zooming out smaller than viewport, gently pull back toward center
    if (new_scale < old_scale) {
        const float dw = static_cast<float>(m_image->original_width) * new_scale;
        const float dh = static_cast<float>(m_image->original_height) * new_scale;
        if (dw <= sz.x && dh <= sz.y) {
            m_pan.x *= 0.65f;
            m_pan.y *= 0.65f;
            if (std::abs(m_pan.x) < 2.0f) m_pan.x = 0.0f;
            if (std::abs(m_pan.y) < 2.0f) m_pan.y = 0.0f;
        }
    }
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
    m_image->anim_stream.reset();
    if (m_image->is_multipage() && m_image->current_page < m_image->pages.size()) {
        m_image->pages[m_image->current_page] = m_image->buffer;
    }
    m_image->original_width = m_image->buffer->width;
    m_image->original_height = m_image->buffer->height;
    m_anim_frame_idx = 0;
    m_anim_revision = 0;
    m_anim_accum_ms = 0.0;
    m_crop_active = false;
    m_crop_dragging = false;
    m_crop_has_rect = false;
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
    m_image->anim_stream.reset();
    if (m_image->is_multipage() && m_image->current_page < m_image->pages.size()) {
        m_image->pages[m_image->current_page] = m_image->buffer;
    }
    m_anim_frame_idx = 0;
    m_anim_revision = 0;
    m_anim_accum_ms = 0.0;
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
    m_anim_frame_idx = 0;
    m_anim_revision = 0;
    m_anim_accum_ms = 0.0;
    m_crop_active = false;
    m_crop_dragging = false;
    m_crop_has_rect = false;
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

size_t RenderPhotoCanvas::total_anim_frames() const noexcept {
    if (!m_image || !m_image->is_animated()) return 0;
    return m_image->frame_count();
}

void RenderPhotoCanvas::toggle_anim_paused() {
    if (!m_image || !m_image->is_animated()) return;
    m_anim_paused = !m_anim_paused;
    m_anim_last_tick = std::chrono::steady_clock::now();
    m_anim_accum_ms = 0.0;
    if (m_on_anim_state_changed) m_on_anim_state_changed();
}

void RenderPhotoCanvas::step_anim_frame(int delta) {
    if (!m_image || !m_image->is_animated() || !m_image->buffer) return;
    const int n = static_cast<int>(m_image->frame_count());
    if (n <= 1) return;
    m_anim_paused = true;
    m_anim_accum_ms = 0.0;
    const int next = ((static_cast<int>(m_anim_frame_idx) + delta) % n + n) % n;
    if (m_image->anim_stream) {
        if (!m_image->anim_stream->seek_frame(static_cast<size_t>(next), m_image->buffer->pixels)) {
            return;
        }
    }
    m_anim_frame_idx = static_cast<size_t>(next);
    ++m_anim_revision;
    mark_needs_paint();
    if (m_on_anim_state_changed) m_on_anim_state_changed();
}

void RenderPhotoCanvas::cycle_anim_speed() {
    if (!m_image || !m_image->is_animated()) return;
    if (m_anim_speed < 0.75f) m_anim_speed = 1.0f;
    else if (m_anim_speed < 1.5f) m_anim_speed = 2.0f;
    else m_anim_speed = 0.5f;
    if (m_on_anim_state_changed) m_on_anim_state_changed();
}

void RenderPhotoCanvas::set_eyedropper_active(bool active) {
    if (active && (!m_image || !m_image->ok() || m_image->is_svg || !m_image->buffer || !m_image->buffer->valid())) {
        active = false;
    }
    if (m_eyedropper_active == active) return;
    m_eyedropper_active = active;
    if (active) {
        m_crop_active = false;
        m_crop_dragging = false;
        m_crop_has_rect = false;
    } else if (m_on_eyedropper_hover) {
        m_on_eyedropper_hover(false, 0, 0, 0, 0, 0, 0);
    }
    cursor_shape = (m_eyedropper_active || m_crop_active) ? ktui::CursorShape::Crosshair : ktui::CursorShape::Arrow;
    mark_needs_paint();
}

void RenderPhotoCanvas::set_crop_mode(bool active) {
    if (active && (!m_image || !m_image->ok() || m_image->is_svg || !m_image->buffer || !m_image->buffer->valid())) {
        active = false;
    }
    if (m_crop_active == active) return;
    m_crop_active = active;
    m_crop_dragging = false;
    if (active) {
        if (m_eyedropper_active) set_eyedropper_active(false);
        const float iw = static_cast<float>(m_image->original_width);
        const float ih = static_cast<float>(m_image->original_height);
        float cw = iw * 0.75f;
        float ch = ih * 0.75f;
        if (m_crop_aspect > 0.0f) {
            if (cw / ch > m_crop_aspect) cw = ch * m_crop_aspect;
            else ch = cw / m_crop_aspect;
        }
        const float x0 = std::floor((iw - cw) * 0.5f);
        const float y0 = std::floor((ih - ch) * 0.5f);
        m_crop_rect_px = ktui::Rect::from_xywh(x0, y0, std::max(2.0f, std::round(cw)), std::max(2.0f, std::round(ch)));
        m_crop_has_rect = (iw >= 2.0f && ih >= 2.0f);
    } else {
        m_crop_has_rect = false;
    }
    cursor_shape = (m_crop_active || m_eyedropper_active) ? ktui::CursorShape::Crosshair : ktui::CursorShape::Arrow;
    mark_needs_paint();
}

void RenderPhotoCanvas::set_crop_aspect(float aspect) {
    m_crop_aspect = (aspect > 0.01f) ? aspect : 0.0f;
    if (m_crop_active && m_crop_has_rect && m_crop_aspect > 0.0f && m_image && m_image->ok()) {
        const float iw = static_cast<float>(m_image->original_width);
        const float ih = static_cast<float>(m_image->original_height);
        const float cx = (m_crop_rect_px.min_x + m_crop_rect_px.max_x) * 0.5f;
        const float cy = (m_crop_rect_px.min_y + m_crop_rect_px.max_y) * 0.5f;
        float cw = m_crop_rect_px.width();
        float ch = m_crop_rect_px.height();
        if (cw / std::max(1.0f, ch) > m_crop_aspect) cw = ch * m_crop_aspect;
        else ch = cw / m_crop_aspect;
        cw = std::clamp(cw, 2.0f, iw);
        ch = std::clamp(ch, 2.0f, ih);
        const float x0 = std::clamp(cx - cw * 0.5f, 0.0f, std::max(0.0f, iw - cw));
        const float y0 = std::clamp(cy - ch * 0.5f, 0.0f, std::max(0.0f, ih - ch));
        m_crop_rect_px = ktui::Rect::from_xywh(std::round(x0), std::round(y0), std::round(cw), std::round(ch));
        mark_needs_paint();
    }
}

bool RenderPhotoCanvas::apply_crop() {
    if (!m_crop_active || !m_crop_has_rect || !m_image || !m_image->ok() || m_image->is_svg || !m_image->buffer) {
        return false;
    }
    const uint32_t x = static_cast<uint32_t>(std::max(0.0f, std::floor(m_crop_rect_px.min_x)));
    const uint32_t y = static_cast<uint32_t>(std::max(0.0f, std::floor(m_crop_rect_px.min_y)));
    const uint32_t w = static_cast<uint32_t>(std::max(1.0f, std::round(m_crop_rect_px.width())));
    const uint32_t h = static_cast<uint32_t>(std::max(1.0f, std::round(m_crop_rect_px.height())));
    auto cropped = crop_image(*m_image->buffer, x, y, w, h);
    if (!cropped || !cropped->valid()) return false;

    m_image->buffer = std::move(cropped);
    m_image->anim_stream.reset();
    if (m_image->is_multipage() && m_image->current_page < m_image->pages.size()) {
        m_image->pages[m_image->current_page] = m_image->buffer;
    }
    m_image->original_width = m_image->buffer->width;
    m_image->original_height = m_image->buffer->height;
    m_anim_frame_idx = 0;
    m_anim_revision = 0;
    m_anim_accum_ms = 0.0;
    m_crop_active = false;
    m_crop_dragging = false;
    m_crop_has_rect = false;
    cursor_shape = ktui::CursorShape::Arrow;
    m_fit_mode = true;
    m_pan = {0.0f, 0.0f};
    m_scale = compute_fit_scale();
    mark_needs_paint();
    notify_zoom();
    return true;
}

ktui::Rect RenderPhotoCanvas::image_display_rect() const noexcept {
    if (!m_image || !m_image->ok()) return {};
    const ktui::Vec2 sz = size();
    const float sc = effective_scale();
    const float dw = static_cast<float>(m_image->original_width) * sc;
    const float dh = static_cast<float>(m_image->original_height) * sc;
    const float x0 = std::round((sz.x - dw) * 0.5f + m_pan.x);
    const float y0 = std::round((sz.y - dh) * 0.5f + m_pan.y);
    return ktui::Rect::from_xywh(x0, y0, dw, dh);
}

bool RenderPhotoCanvas::sample_pixel_at(ktui::PointF local_pos,
                                        uint32_t& out_x, uint32_t& out_y,
                                        uint8_t& r, uint8_t& g, uint8_t& b, uint8_t& a) const noexcept {
    if (!m_image || !m_image->ok() || m_image->is_svg || !m_image->buffer || !m_image->buffer->valid()) {
        return false;
    }
    const auto& buf = *m_image->buffer;
    const ktui::Rect dst = image_display_rect();
    const float sc = effective_scale();
    if (sc <= 1e-4f || dst.width() <= 0.0f || dst.height() <= 0.0f) return false;

    const float fx = (local_pos.x - dst.min_x) / sc;
    const float fy = (local_pos.y - dst.min_y) / sc;
    if (fx < 0.0f || fy < 0.0f || fx >= static_cast<float>(buf.width) || fy >= static_cast<float>(buf.height)) {
        return false;
    }
    const uint32_t ix = static_cast<uint32_t>(fx);
    const uint32_t iy = static_cast<uint32_t>(fy);
    const uint8_t* px = nullptr;
    if (buf.is_animated()) {
        const size_t fi = m_anim_frame_idx % buf.frames.size();
        px = buf.frames[fi].pixels.data();
    } else {
        px = buf.frames.empty() ? buf.pixels.data() : buf.frames.front().pixels.data();
    }
    if (!px) return false;
    const size_t off = (static_cast<size_t>(iy) * buf.width + ix) * 4u;
    out_x = ix;
    out_y = iy;
    r = px[off + 0];
    g = px[off + 1];
    b = px[off + 2];
    a = px[off + 3];
    return true;
}

ktui::PointF RenderPhotoCanvas::canvas_to_image_px(ktui::PointF local_pos) const noexcept {
    if (!m_image || !m_image->ok()) return {0.0f, 0.0f};
    const ktui::Rect dst = image_display_rect();
    const float sc = std::max(1e-4f, effective_scale());
    const float ix = std::clamp((local_pos.x - dst.min_x) / sc, 0.0f, static_cast<float>(m_image->original_width));
    const float iy = std::clamp((local_pos.y - dst.min_y) / sc, 0.0f, static_cast<float>(m_image->original_height));
    return {ix, iy};
}

RenderPhotoCanvas::CropDragMode RenderPhotoCanvas::hit_test_crop_handle(ktui::PointF local_pos) const noexcept {
    if (!m_crop_active || !m_crop_has_rect || !m_image || !m_image->ok()) return CropDragMode::Create;
    const ktui::Rect dst = image_display_rect();
    const float sc = effective_scale();
    const ktui::Rect cr = ktui::Rect::from_xywh(
        dst.min_x + m_crop_rect_px.min_x * sc,
        dst.min_y + m_crop_rect_px.min_y * sc,
        m_crop_rect_px.width() * sc,
        m_crop_rect_px.height() * sc);

    constexpr float kCorner = 10.0f;
    constexpr float kEdge = 7.0f;
    auto near_pt = [&](float x, float y) {
        return std::abs(local_pos.x - x) <= kCorner && std::abs(local_pos.y - y) <= kCorner;
    };
    if (near_pt(cr.min_x, cr.min_y)) return CropDragMode::ResizeTL;
    if (near_pt(cr.max_x, cr.min_y)) return CropDragMode::ResizeTR;
    if (near_pt(cr.min_x, cr.max_y)) return CropDragMode::ResizeBL;
    if (near_pt(cr.max_x, cr.max_y)) return CropDragMode::ResizeBR;

    if (local_pos.y >= cr.min_y && local_pos.y <= cr.max_y) {
        if (std::abs(local_pos.x - cr.min_x) <= kEdge) return CropDragMode::ResizeL;
        if (std::abs(local_pos.x - cr.max_x) <= kEdge) return CropDragMode::ResizeR;
    }
    if (local_pos.x >= cr.min_x && local_pos.x <= cr.max_x) {
        if (std::abs(local_pos.y - cr.min_y) <= kEdge) return CropDragMode::ResizeT;
        if (std::abs(local_pos.y - cr.max_y) <= kEdge) return CropDragMode::ResizeB;
    }
    if (cr.contains(local_pos)) return CropDragMode::Move;
    return CropDragMode::Create;
}

ktui::CursorShape RenderPhotoCanvas::cursor_for_crop_mode(CropDragMode mode) const noexcept {
    switch (mode) {
        case CropDragMode::ResizeTL:
        case CropDragMode::ResizeBR: return ktui::CursorShape::ResizeNWSE;
        case CropDragMode::ResizeTR:
        case CropDragMode::ResizeBL: return ktui::CursorShape::ResizeNESW;
        case CropDragMode::ResizeL:
        case CropDragMode::ResizeR:  return ktui::CursorShape::ResizeEW;
        case CropDragMode::ResizeT:
        case CropDragMode::ResizeB:  return ktui::CursorShape::ResizeNS;
        case CropDragMode::Move:     return ktui::CursorShape::PointingHand;
        default:                     return ktui::CursorShape::Crosshair;
    }
}

void RenderPhotoCanvas::update_crop_rect_from_drag(ktui::PointF cur_px) noexcept {
    if (!m_image || !m_image->ok()) return;
    const float iw = static_cast<float>(m_image->original_width);
    const float ih = static_cast<float>(m_image->original_height);
    constexpr float kMinSide = 4.0f;

    if (m_crop_drag_mode == CropDragMode::Move) {
        const float dx = cur_px.x - m_crop_anchor_px.x;
        const float dy = cur_px.y - m_crop_anchor_px.y;
        const float w = m_crop_orig_rect_px.width();
        const float h = m_crop_orig_rect_px.height();
        const float nx = std::clamp(m_crop_orig_rect_px.min_x + dx, 0.0f, std::max(0.0f, iw - w));
        const float ny = std::clamp(m_crop_orig_rect_px.min_y + dy, 0.0f, std::max(0.0f, ih - h));
        m_crop_rect_px = ktui::Rect::from_xywh(std::round(nx), std::round(ny), std::round(w), std::round(h));
        m_crop_has_rect = (w >= 2.0f && h >= 2.0f);
        return;
    }

    if (m_crop_drag_mode == CropDragMode::ResizeL || m_crop_drag_mode == CropDragMode::ResizeR ||
        m_crop_drag_mode == CropDragMode::ResizeT || m_crop_drag_mode == CropDragMode::ResizeB ||
        m_crop_drag_mode == CropDragMode::ResizeTL || m_crop_drag_mode == CropDragMode::ResizeTR ||
        m_crop_drag_mode == CropDragMode::ResizeBL || m_crop_drag_mode == CropDragMode::ResizeBR) {
        float x0 = m_crop_orig_rect_px.min_x;
        float y0 = m_crop_orig_rect_px.min_y;
        float x1 = m_crop_orig_rect_px.max_x;
        float y1 = m_crop_orig_rect_px.max_y;

        if (m_crop_drag_mode == CropDragMode::ResizeL || m_crop_drag_mode == CropDragMode::ResizeTL || m_crop_drag_mode == CropDragMode::ResizeBL) {
            x0 = std::clamp(cur_px.x, 0.0f, x1 - kMinSide);
        }
        if (m_crop_drag_mode == CropDragMode::ResizeR || m_crop_drag_mode == CropDragMode::ResizeTR || m_crop_drag_mode == CropDragMode::ResizeBR) {
            x1 = std::clamp(cur_px.x, x0 + kMinSide, iw);
        }
        if (m_crop_drag_mode == CropDragMode::ResizeT || m_crop_drag_mode == CropDragMode::ResizeTL || m_crop_drag_mode == CropDragMode::ResizeTR) {
            y0 = std::clamp(cur_px.y, 0.0f, y1 - kMinSide);
        }
        if (m_crop_drag_mode == CropDragMode::ResizeB || m_crop_drag_mode == CropDragMode::ResizeBL || m_crop_drag_mode == CropDragMode::ResizeBR) {
            y1 = std::clamp(cur_px.y, y0 + kMinSide, ih);
        }

        if (m_crop_aspect > 0.0f) {
            float w = x1 - x0;
            float h = y1 - y0;
            if (m_crop_drag_mode == CropDragMode::ResizeL || m_crop_drag_mode == CropDragMode::ResizeR) {
                h = w / m_crop_aspect;
                const float cy = (y0 + y1) * 0.5f;
                y0 = std::clamp(cy - h * 0.5f, 0.0f, std::max(0.0f, ih - h));
                y1 = std::min(ih, y0 + h);
            } else if (m_crop_drag_mode == CropDragMode::ResizeT || m_crop_drag_mode == CropDragMode::ResizeB) {
                w = h * m_crop_aspect;
                const float cx = (x0 + x1) * 0.5f;
                x0 = std::clamp(cx - w * 0.5f, 0.0f, std::max(0.0f, iw - w));
                x1 = std::min(iw, x0 + w);
            } else {
                if (w / std::max(1.0f, h) > m_crop_aspect) h = w / m_crop_aspect;
                else w = h * m_crop_aspect;
                if (m_crop_drag_mode == CropDragMode::ResizeTL) { x0 = std::max(0.0f, x1 - w); y0 = std::max(0.0f, y1 - h); }
                else if (m_crop_drag_mode == CropDragMode::ResizeTR) { x1 = std::min(iw, x0 + w); y0 = std::max(0.0f, y1 - h); }
                else if (m_crop_drag_mode == CropDragMode::ResizeBL) { x0 = std::max(0.0f, x1 - w); y1 = std::min(ih, y0 + h); }
                else { x1 = std::min(iw, x0 + w); y1 = std::min(ih, y0 + h); }
            }
        }
        m_crop_rect_px = ktui::Rect{std::round(x0), std::round(y0), std::round(x1), std::round(y1)};
        m_crop_has_rect = (m_crop_rect_px.width() >= 2.0f && m_crop_rect_px.height() >= 2.0f);
        return;
    }

    // Create new selection from anchor
    float dx = cur_px.x - m_crop_anchor_px.x;
    float dy = cur_px.y - m_crop_anchor_px.y;
    if (m_crop_aspect > 0.0f) {
        const float sx = (dx >= 0.0f) ? 1.0f : -1.0f;
        const float sy = (dy >= 0.0f) ? 1.0f : -1.0f;
        float aw = std::abs(dx);
        float ah = std::abs(dy);
        if (aw / std::max(1.0f, ah) > m_crop_aspect) ah = aw / m_crop_aspect;
        else aw = ah * m_crop_aspect;
        const float max_w = (sx > 0.0f) ? (iw - m_crop_anchor_px.x) : m_crop_anchor_px.x;
        const float max_h = (sy > 0.0f) ? (ih - m_crop_anchor_px.y) : m_crop_anchor_px.y;
        if (aw > max_w) { aw = max_w; ah = aw / m_crop_aspect; }
        if (ah > max_h) { ah = max_h; aw = ah * m_crop_aspect; }
        dx = sx * aw;
        dy = sy * ah;
    }
    const float x0 = std::clamp(std::min(m_crop_anchor_px.x, m_crop_anchor_px.x + dx), 0.0f, iw);
    const float y0 = std::clamp(std::min(m_crop_anchor_px.y, m_crop_anchor_px.y + dy), 0.0f, ih);
    const float x1 = std::clamp(std::max(m_crop_anchor_px.x, m_crop_anchor_px.x + dx), 0.0f, iw);
    const float y1 = std::clamp(std::max(m_crop_anchor_px.y, m_crop_anchor_px.y + dy), 0.0f, ih);
    m_crop_rect_px = ktui::Rect{std::round(x0), std::round(y0), std::round(x1), std::round(y1)};
    m_crop_has_rect = (m_crop_rect_px.width() >= 2.0f && m_crop_rect_px.height() >= 2.0f);
}

bool RenderPhotoCanvas::needs_animation_tick() const noexcept {
    return m_image && m_image->is_animated() && !m_anim_paused;
}

uint32_t RenderPhotoCanvas::ms_until_next_anim_frame() const noexcept {
    if (!m_image || !m_image->ok() || !m_image->buffer || !m_image->is_animated() || m_anim_paused) {
        return 100u;
    }
    double delay = 100.0;
    if (m_image->anim_stream) {
        delay = static_cast<double>(std::max<uint32_t>(16u, m_image->anim_stream->current_delay_ms()));
    } else if (!m_image->buffer->frames.empty()) {
        const size_t idx = m_anim_frame_idx % m_image->buffer->frames.size();
        delay = static_cast<double>(std::max<uint32_t>(16u, m_image->buffer->frames[idx].delay_ms));
    }
    const double rem_ms = (delay - m_anim_accum_ms) / std::max(0.25, static_cast<double>(m_anim_speed));
    return static_cast<uint32_t>(std::clamp(std::ceil(rem_ms), 16.0, 250.0));
}

bool RenderPhotoCanvas::tick_animation() {
    if (!m_image || !m_image->ok() || !m_image->buffer || !m_image->is_animated() || m_anim_paused) {
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    const double dt_ms = std::min(
        250.0,
        std::chrono::duration<double, std::milli>(now - m_anim_last_tick).count());
    m_anim_last_tick = now;
    if (dt_ms <= 0.0) return false;

    m_anim_accum_ms += dt_ms * static_cast<double>(m_anim_speed);

    if (m_image->anim_stream) {
        const size_t n = m_image->anim_stream->frame_count();
        if (n <= 1) return false;
        const size_t prev_idx = m_anim_frame_idx % n;
        size_t cur_idx = prev_idx;
        int guard = 0;
        while (guard++ < 4) {
            const double delay = static_cast<double>(std::max<uint32_t>(16u, m_image->anim_stream->current_delay_ms()));
            if (m_anim_accum_ms < delay) break;
            m_anim_accum_ms -= delay;
            cur_idx = (cur_idx + 1u) % n;
            if (!m_image->anim_stream->seek_frame(cur_idx, m_image->buffer->pixels)) {
                break;
            }
        }
        if (cur_idx != prev_idx) {
            m_anim_frame_idx = cur_idx;
            ++m_anim_revision;
            mark_needs_paint();
            if (m_on_anim_state_changed) m_on_anim_state_changed();
            return true;
        }
        return false;
    }

    const auto& frames = m_image->buffer->frames;
    const size_t n = frames.size();
    if (n <= 1) return false;
    const size_t prev_idx = m_anim_frame_idx % n;
    size_t cur_idx = prev_idx;
    int guard = 0;
    while (guard++ < 8) {
        const double delay = static_cast<double>(std::max<uint32_t>(16u, frames[cur_idx].delay_ms));
        if (m_anim_accum_ms < delay) break;
        m_anim_accum_ms -= delay;
        cur_idx = (cur_idx + 1) % n;
    }
    if (cur_idx != prev_idx) {
        m_anim_frame_idx = cur_idx;
        ++m_anim_revision;
        mark_needs_paint();
        if (m_on_anim_state_changed) m_on_anim_state_changed();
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
            // Native ktui::ProgressRing overlay renders the loading indicator (no custom text)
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

    // Alpha backdrop behind image (skip completely for opaque images to avoid thousands of CPU rects per frame)
    const ktui::Rect vis_dst{
        std::max(dst.min_x, 0.0f),
        std::max(dst.min_y, 0.0f),
        std::min(dst.max_x, sz.x),
        std::min(dst.max_y, sz.y),
    };
    if (m_image->has_alpha &&
        vis_dst.width() > 0.0f && vis_dst.height() > 0.0f &&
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
            constexpr float kTile = 16.0f;
            if (vis_dst.width() * vis_dst.height() <= 2000.0f * 1400.0f) {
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
        if (m_image->anim_stream) {
            px = buf.pixels.data();
            rev = m_anim_revision;
        } else if (buf.is_animated()) {
            const size_t fi = m_anim_frame_idx % buf.frames.size();
            px = buf.frames[fi].pixels.data();
            rev = m_anim_revision;
        } else {
            px = buf.frames.empty() ? buf.pixels.data() : buf.frames.front().pixels.data();
        }
        ctx.draw_direct_image(buf.cache_key, dst, buf.width, buf.height, px, 0.0f,
                              ktui::Color{1.0f, 1.0f, 1.0f, 1.0f},
                              ktui::Rect{0.0f, 0.0f, 1.0f, 1.0f}, rev);
    }

    // Interactive crop overlay (scrim + rule-of-thirds + live pixel size badge)
    if (m_crop_active && m_crop_has_rect) {
        const ktui::Rect cr = ktui::Rect::from_xywh(
            std::round(dst.min_x + m_crop_rect_px.min_x * sc),
            std::round(dst.min_y + m_crop_rect_px.min_y * sc),
            std::max(1.0f, std::round(m_crop_rect_px.width() * sc)),
            std::max(1.0f, std::round(m_crop_rect_px.height() * sc)));
        const ktui::Color scrim{0.0f, 0.0f, 0.0f, 0.56f};
        // Top, bottom, left, right scrim around selection inside dst
        if (cr.min_y > dst.min_y) {
            ctx.draw_rect(ktui::Rect{dst.min_x, dst.min_y, dst.max_x, cr.min_y}, scrim, 0.0f, 0.0f);
        }
        if (cr.max_y < dst.max_y) {
            ctx.draw_rect(ktui::Rect{dst.min_x, cr.max_y, dst.max_x, dst.max_y}, scrim, 0.0f, 0.0f);
        }
        if (cr.min_x > dst.min_x) {
            ctx.draw_rect(ktui::Rect{dst.min_x, cr.min_y, cr.min_x, cr.max_y}, scrim, 0.0f, 0.0f);
        }
        if (cr.max_x < dst.max_x) {
            ctx.draw_rect(ktui::Rect{cr.max_x, cr.min_y, dst.max_x, cr.max_y}, scrim, 0.0f, 0.0f);
        }

        // Rule-of-thirds guides
        const ktui::Color guide{1.0f, 1.0f, 1.0f, 0.32f};
        const float cw = cr.width();
        const float ch = cr.height();
        if (cw >= 36.0f && ch >= 36.0f) {
            ctx.draw_rect(ktui::Rect::from_xywh(std::round(cr.min_x + cw / 3.0f), cr.min_y, 1.0f, ch), guide, 0.0f, 0.0f);
            ctx.draw_rect(ktui::Rect::from_xywh(std::round(cr.min_x + cw * 2.0f / 3.0f), cr.min_y, 1.0f, ch), guide, 0.0f, 0.0f);
            ctx.draw_rect(ktui::Rect::from_xywh(cr.min_x, std::round(cr.min_y + ch / 3.0f), cw, 1.0f), guide, 0.0f, 0.0f);
            ctx.draw_rect(ktui::Rect::from_xywh(cr.min_x, std::round(cr.min_y + ch * 2.0f / 3.0f), cw, 1.0f), guide, 0.0f, 0.0f);
        }

        // Crisp 1.5px white border + 8px corner handles
        const ktui::Color border{1.0f, 1.0f, 1.0f, 0.94f};
        ctx.draw_rect(ktui::Rect::from_xywh(cr.min_x, cr.min_y, cw, 1.5f), border, 0.0f, 0.0f);
        ctx.draw_rect(ktui::Rect::from_xywh(cr.min_x, cr.max_y - 1.5f, cw, 1.5f), border, 0.0f, 0.0f);
        ctx.draw_rect(ktui::Rect::from_xywh(cr.min_x, cr.min_y, 1.5f, ch), border, 0.0f, 0.0f);
        ctx.draw_rect(ktui::Rect::from_xywh(cr.max_x - 1.5f, cr.min_y, 1.5f, ch), border, 0.0f, 0.0f);

        constexpr float kHandle = 8.0f;
        const float hh = kHandle * 0.5f;
        const ktui::PointF corners[4] = {
            {cr.min_x, cr.min_y}, {cr.max_x, cr.min_y},
            {cr.min_x, cr.max_y}, {cr.max_x, cr.max_y}
        };
        for (const auto& pt : corners) {
            ctx.draw_rect(ktui::Rect::from_xywh(pt.x - hh, pt.y - hh, kHandle, kHandle), border, 2.0f, 0.0f);
        }

        // Live dimensions badge
        char cbuf[64];
        std::snprintf(cbuf, sizeof(cbuf), "%.0f × %.0f  ·  Enter 裁剪 / Esc 取消",
                      m_crop_rect_px.width(), m_crop_rect_px.height());
        const ktui::Vec2 ts = ktui::TextMeasure::measure(cbuf, 11.5f);
        const float bw = ts.x + 14.0f;
        const float bh = 22.0f;
        const float bx = std::clamp(cr.min_x, 8.0f, std::max(8.0f, sz.x - bw - 8.0f));
        const float by = (cr.min_y >= bh + 10.0f) ? (cr.min_y - bh - 6.0f) : (cr.min_y + 6.0f);
        ctx.draw_rect(ktui::Rect::from_xywh(bx, by, bw, bh), ktui::Color{0.08f, 0.09f, 0.11f, 0.86f}, 4.0f, 0.0f);
        ctx.draw_text(cbuf, ktui::PointF{bx + 7.0f, by + std::round((bh - ts.y) * 0.5f)},
                      11.5f, ktui::Color{1.0f, 1.0f, 1.0f, 0.94f});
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
        if (m_eyedropper_active) {
            uint32_t px = 0, py = 0;
            uint8_t r = 0, g = 0, b = 0, a = 0;
            if (sample_pixel_at(ev.local_position, px, py, r, g, b, a)) {
                char hex[16];
                if (a < 255) {
                    std::snprintf(hex, sizeof(hex), "#%02X%02X%02X%02X", r, g, b, a);
                } else {
                    std::snprintf(hex, sizeof(hex), "#%02X%02X%02X", r, g, b);
                }
                if (m_on_eyedropper_pick) m_on_eyedropper_pick(hex);
            }
            return ktui::InputMessageResult::Handled;
        }
        if (m_crop_active && m_image && m_image->ok()) {
            m_crop_drag_mode = hit_test_crop_handle(ev.local_position);
            m_crop_anchor_px = canvas_to_image_px(ev.local_position);
            m_crop_orig_rect_px = m_crop_rect_px;
            m_crop_dragging = true;
            cursor_shape = cursor_for_crop_mode(m_crop_drag_mode);
            if (m_crop_drag_mode == CropDragMode::Create) {
                m_crop_has_rect = false;
                m_crop_rect_px = ktui::Rect{m_crop_anchor_px.x, m_crop_anchor_px.y,
                                            m_crop_anchor_px.x, m_crop_anchor_px.y};
            }
            mark_needs_paint();
            return ktui::InputMessageResult::Handled;
        }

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

    if (ev.kind_tag == ktui::PointerEventKind::Move && m_crop_dragging) {
        update_crop_rect_from_drag(canvas_to_image_px(ev.local_position));
        mark_needs_paint();
        return ktui::InputMessageResult::Handled;
    }

    if ((ev.kind_tag == ktui::PointerEventKind::Up || ev.kind_tag == ktui::PointerEventKind::Cancel) && m_crop_dragging) {
        m_crop_dragging = false;
        mark_needs_paint();
        return ktui::InputMessageResult::Handled;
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
