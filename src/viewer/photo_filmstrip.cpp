#include "viewer/photo_filmstrip.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace kphoto {

namespace {

constexpr float kThumbSize = 56.0f;
constexpr float kThumbGap = 6.0f;
constexpr float kMainPad = 10.0f;
constexpr float kCrossPad = 8.0f;
constexpr float kFloatMargin = 10.0f;
constexpr float kFloatEdgePad = 16.0f;
constexpr float kTriggerZone = 76.0f;
constexpr float kKeepZone = RenderPhotoFilmstrip::kStripThickness + kFloatMargin + 32.0f;
constexpr int kHideGraceDelayMs = 280;
constexpr float kSpringStiffness = 480.0f; // Crisp, responsive launch
constexpr float kSpringDamping = 36.0f;    // ζ ≈ 0.82: silky settle with seamless mid-flight reversal
constexpr float kSlideDistancePx = 16.0f;
constexpr uint32_t kThumbPx = 112u; // 2x DPR crispness
constexpr size_t kMaxCachedThumbs = 96;

std::atomic<uint64_t> g_thumb_cache_key_seq{0x4B50544800000001ULL};

const uint8_t* active_pixels_of(const ktui::ImageBuffer& img) noexcept {
    if (!img.frames.empty() && !img.frames.front().pixels.empty()) {
        return img.frames.front().pixels.data();
    }
    return img.pixels.empty() ? nullptr : img.pixels.data();
}

size_t active_pixel_bytes_of(const ktui::ImageBuffer& img) noexcept {
    if (!img.frames.empty() && !img.frames.front().pixels.empty()) {
        return img.frames.front().pixels.size();
    }
    return img.pixels.size();
}

} // namespace

RenderPhotoFilmstrip::RenderPhotoFilmstrip(const CodecRegistry* codecs)
    : m_codecs(codecs) {
    cursor_shape = ktui::CursorShape::Arrow;
    on_pointer_hover = [this](ktui::PointerEvent& e) {
        const int h = hit_test_item(e.local_position);
        if (h != m_hovered_index) {
            m_hovered_index = h;
            cursor_shape = (h >= 0) ? ktui::CursorShape::PointingHand : ktui::CursorShape::Arrow;
            mark_needs_paint();
            if (ktui::Window* w = ktui::Window::for_node(this)) {
                w->request_redraw();
            }
        }
    };
    on_pointer_exit = [this](ktui::PointerEvent&) {
        if (m_hovered_index != -1) {
            m_hovered_index = -1;
            cursor_shape = ktui::CursorShape::Arrow;
            mark_needs_paint();
            if (ktui::Window* w = ktui::Window::for_node(this)) {
                w->request_redraw();
            }
        }
    };
    m_worker = std::thread([this]() { worker_loop(); });
}

RenderPhotoFilmstrip::~RenderPhotoFilmstrip() {
    shutdown();
}

void RenderPhotoFilmstrip::shutdown() {
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_stop) return;
        m_stop = true;
        m_pending_paths.clear();
    }
    m_cv.notify_all();
    if (m_worker.joinable()) {
        m_worker.join();
    }
}

void RenderPhotoFilmstrip::set_orientation(FilmstripOrientation orient) {
    if (m_orientation == orient) return;
    m_orientation = orient;
    m_scroll = 0.0f;
    m_target_scroll = 0.0f;
    m_hovered_index = -1;
    m_pressed_index = -1;
    m_dragging = false;
    m_drag_moved = false;
    mark_needs_layout();
    mark_needs_paint();
}

std::shared_ptr<ktui::ImageBuffer> RenderPhotoFilmstrip::build_square_thumbnail(
    const ktui::ImageBuffer& src, uint32_t target_dim) {
    const uint8_t* px = active_pixels_of(src);
    if (!px || src.width == 0 || src.height == 0 || target_dim == 0) return nullptr;
    const uint64_t src_count = static_cast<uint64_t>(src.width) * static_cast<uint64_t>(src.height);
    if (src_count * 4ULL > active_pixel_bytes_of(src)) return nullptr;

    const uint32_t side = std::min(src.width, src.height);
    const uint32_t crop_x = (src.width - side) / 2u;
    const uint32_t crop_y = (src.height - side) / 2u;
    const uint32_t out_dim = std::min(target_dim, std::max(1u, side));

    std::vector<uint8_t> out(static_cast<size_t>(out_dim) * static_cast<size_t>(out_dim) * 4u);
    const float scale = static_cast<float>(side) / static_cast<float>(out_dim);

    for (uint32_t dy = 0; dy < out_dim; ++dy) {
        const float fy = static_cast<float>(crop_y) + (static_cast<float>(dy) + 0.5f) * scale - 0.5f;
        const float cy = std::clamp(fy, 0.0f, static_cast<float>(src.height - 1u));
        const uint32_t y0 = static_cast<uint32_t>(cy);
        const uint32_t y1 = std::min(y0 + 1u, src.height - 1u);
        const float wy = cy - static_cast<float>(y0);

        const uint8_t* row0 = px + static_cast<size_t>(y0) * static_cast<size_t>(src.width) * 4u;
        const uint8_t* row1 = px + static_cast<size_t>(y1) * static_cast<size_t>(src.width) * 4u;
        uint8_t* drow = out.data() + static_cast<size_t>(dy) * static_cast<size_t>(out_dim) * 4u;

        for (uint32_t dx = 0; dx < out_dim; ++dx) {
            const float fx = static_cast<float>(crop_x) + (static_cast<float>(dx) + 0.5f) * scale - 0.5f;
            const float cx = std::clamp(fx, 0.0f, static_cast<float>(src.width - 1u));
            const uint32_t x0 = static_cast<uint32_t>(cx);
            const uint32_t x1 = std::min(x0 + 1u, src.width - 1u);
            const float wx = cx - static_cast<float>(x0);

            const uint8_t* p00 = row0 + static_cast<size_t>(x0) * 4u;
            const uint8_t* p10 = row0 + static_cast<size_t>(x1) * 4u;
            const uint8_t* p01 = row1 + static_cast<size_t>(x0) * 4u;
            const uint8_t* p11 = row1 + static_cast<size_t>(x1) * 4u;

            const float w00 = (1.0f - wx) * (1.0f - wy);
            const float w10 = wx * (1.0f - wy);
            const float w01 = (1.0f - wx) * wy;
            const float w11 = wx * wy;

            for (int c = 0; c < 4; ++c) {
                const float v = p00[c] * w00 + p10[c] * w10 + p01[c] * w01 + p11[c] * w11;
                drow[static_cast<size_t>(dx) * 4u + static_cast<size_t>(c)] =
                    static_cast<uint8_t>(std::clamp(std::lround(v), 0L, 255L));
            }
        }
    }

    return ktui::ImageBuffer::from_rgba8(out_dim, out_dim, std::move(out));
}

void RenderPhotoFilmstrip::set_items(const std::vector<std::string>& files, int current_index) {
    const bool same_list = (m_files == files);
    m_files = files;
    m_current_index = current_index;
    m_hovered_index = -1;
    m_pressed_index = -1;
    if (!same_list) {
        m_scroll = 0.0f;
        m_target_scroll = 0.0f;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            ++m_generation;
            m_pending_paths.clear();
        }
    }
    ensure_index_visible(m_current_index, false);
    request_visible_thumbnails();
    mark_needs_paint();
}

void RenderPhotoFilmstrip::set_current_index(int current_index) {
    if (m_current_index == current_index) return;
    m_current_index = current_index;
    ensure_index_visible(m_current_index, ktui::MotionSettings::animations_enabled());
    request_visible_thumbnails();
    mark_needs_paint();
}

void RenderPhotoFilmstrip::seed_thumbnail(const std::string& path, const ktui::ImageBuffer& src) {
    if (path.empty() || !src.valid()) return;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (const auto& e : m_cache) {
            if (e.path == path && e.buffer) return;
        }
    }
    auto thumb = build_square_thumbnail(src, kThumbPx);
    if (!thumb) return;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (auto& e : m_cache) {
            if (e.path == path) {
                e.buffer = std::move(thumb);
                e.cache_key = g_thumb_cache_key_seq.fetch_add(1, std::memory_order_relaxed);
                e.last_used = ++m_lru_tick;
                e.failed = false;
                return;
            }
        }
        if (m_cache.size() >= kMaxCachedThumbs) {
            auto oldest = std::min_element(m_cache.begin(), m_cache.end(),
                [](const ThumbEntry& a, const ThumbEntry& b) { return a.last_used < b.last_used; });
            if (oldest != m_cache.end()) m_cache.erase(oldest);
        }
        m_cache.push_back(ThumbEntry{
            path,
            std::move(thumb),
            g_thumb_cache_key_seq.fetch_add(1, std::memory_order_relaxed),
            ++m_lru_tick,
            false
        });
    }
    mark_needs_paint();
}

bool RenderPhotoFilmstrip::needs_scroll_tick() const noexcept {
    return std::abs(m_target_scroll - m_scroll) > 0.5f;
}

bool RenderPhotoFilmstrip::tick_scroll(float dt_sec) {
    const float diff = m_target_scroll - m_scroll;
    if (std::abs(diff) <= 0.5f) {
        if (m_scroll != m_target_scroll) {
            m_scroll = m_target_scroll;
            mark_needs_paint();
            return true;
        }
        return false;
    }
    const float factor = 1.0f - std::exp(-16.0f * std::clamp(dt_sec, 0.001f, 0.05f));
    m_scroll += diff * factor;
    clamp_scroll();
    request_visible_thumbnails();
    mark_needs_paint();
    return true;
}

float RenderPhotoFilmstrip::viewport_extent() const noexcept {
    return is_vertical() ? size().y : size().x;
}

float RenderPhotoFilmstrip::content_extent() const noexcept {
    if (m_files.empty()) return 0.0f;
    const float n = static_cast<float>(m_files.size());
    return kMainPad * 2.0f + n * kThumbSize + std::max(0.0f, n - 1.0f) * kThumbGap;
}

float RenderPhotoFilmstrip::max_scroll() const noexcept {
    return std::max(0.0f, content_extent() - viewport_extent());
}

float RenderPhotoFilmstrip::item_origin(int index) const noexcept {
    const float ce = content_extent();
    const float ve = viewport_extent();
    const float base = (ce < ve) ? std::round((ve - ce) * 0.5f) : -m_scroll;
    return base + kMainPad + static_cast<float>(index) * (kThumbSize + kThumbGap);
}

void RenderPhotoFilmstrip::clamp_scroll() noexcept {
    const float mx = max_scroll();
    m_scroll = std::clamp(m_scroll, 0.0f, mx);
    m_target_scroll = std::clamp(m_target_scroll, 0.0f, mx);
}

void RenderPhotoFilmstrip::ensure_index_visible(int index, bool animate) noexcept {
    if (index < 0 || index >= static_cast<int>(m_files.size())) return;
    const float ve = viewport_extent();
    if (ve <= 1.0f) return;
    if (content_extent() <= ve) {
        m_scroll = 0.0f;
        m_target_scroll = 0.0f;
        return;
    }
    const float item_center = kMainPad + static_cast<float>(index) * (kThumbSize + kThumbGap) + kThumbSize * 0.5f;
    const float target = std::clamp(item_center - ve * 0.5f, 0.0f, max_scroll());
    m_target_scroll = target;
    if (!animate || std::abs(m_target_scroll - m_scroll) <= 1.0f) {
        m_scroll = target;
    } else if (m_on_request_tick) {
        m_on_request_tick();
    }
}

int RenderPhotoFilmstrip::hit_test_item(ktui::PointF p) const noexcept {
    if (m_files.empty()) return -1;
    const float cross = is_vertical() ? p.x : p.y;
    const float main = is_vertical() ? p.y : p.x;
    if (cross < kCrossPad || cross > kCrossPad + kThumbSize) return -1;

    const float ve = viewport_extent();
    const int n = static_cast<int>(m_files.size());
    for (int i = 0; i < n; ++i) {
        const float pos = item_origin(i);
        if (pos + kThumbSize < 0.0f) continue;
        if (pos > ve) break;
        if (main >= pos && main <= pos + kThumbSize) return i;
    }
    return -1;
}

void RenderPhotoFilmstrip::request_visible_thumbnails() {
    if (m_files.empty()) return;
    const float ve = std::max(viewport_extent(), 600.0f);
    const int n = static_cast<int>(m_files.size());

    std::vector<int> candidates;
    for (int i = 0; i < n; ++i) {
        const float pos = item_origin(i);
        if (pos + kThumbSize >= -4.0f * (kThumbSize + kThumbGap) &&
            pos <= ve + 4.0f * (kThumbSize + kThumbGap)) {
            candidates.push_back(i);
        }
    }
    const int center_idx = std::clamp(m_current_index, 0, n - 1);
    std::sort(candidates.begin(), candidates.end(), [center_idx](int a, int b) {
        return std::abs(a - center_idx) < std::abs(b - center_idx);
    });

    bool queued_any = false;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_pending_paths.clear();
        for (int idx : candidates) {
            const std::string& path = m_files[static_cast<size_t>(idx)];
            bool already = false;
            for (const auto& e : m_cache) {
                if (e.path == path) {
                    already = true;
                    break;
                }
            }
            if (!already) {
                m_pending_paths.push_back(path);
                queued_any = true;
            }
        }
    }
    if (queued_any) {
        m_cv.notify_one();
    }
}

void RenderPhotoFilmstrip::worker_loop() {
    for (;;) {
        std::string next_path;
        uint64_t gen = 0;
        {
            std::unique_lock<std::mutex> lk(m_mtx);
            m_cv.wait(lk, [this]() { return m_stop || !m_pending_paths.empty(); });
            if (m_stop) break;
            next_path = std::move(m_pending_paths.front());
            m_pending_paths.erase(m_pending_paths.begin());
            gen = m_generation;
        }

        if (!m_codecs || next_path.empty()) continue;

        DecodedImage dec = m_codecs->decode_file(next_path);
        std::shared_ptr<ktui::ImageBuffer> thumb;
        if (dec.ok() && !dec.is_svg && dec.buffer && dec.buffer->valid()) {
            thumb = build_square_thumbnail(*dec.buffer, kThumbPx);
        }

        bool updated = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_stop) break;
            if (gen == m_generation) {
                if (m_cache.size() >= kMaxCachedThumbs) {
                    auto oldest = std::min_element(m_cache.begin(), m_cache.end(),
                        [](const ThumbEntry& a, const ThumbEntry& b) { return a.last_used < b.last_used; });
                    if (oldest != m_cache.end()) m_cache.erase(oldest);
                }
                m_cache.push_back(ThumbEntry{
                    next_path,
                    std::move(thumb),
                    g_thumb_cache_key_seq.fetch_add(1, std::memory_order_relaxed),
                    ++m_lru_tick,
                    !dec.ok() || dec.is_svg
                });
                updated = true;
            }
        }

        if (updated) {
            ktui::Application::post_task_if_alive([this]() {
                mark_needs_paint();
                if (ktui::Window* w = ktui::Window::for_node(this)) {
                    w->request_redraw();
                }
            });
        }
    }
}

void RenderPhotoFilmstrip::perform_layout() {
    const auto c = constraints();
    if (is_vertical()) {
        const float h = std::isfinite(c.max_height) ? c.max_height : 480.0f;
        const float w = std::clamp(kStripThickness, c.min_width, std::isfinite(c.max_width) ? c.max_width : kStripThickness);
        set_size({std::max(0.0f, w), std::max(0.0f, h)});
    } else {
        const float w = std::isfinite(c.max_width) ? c.max_width : 800.0f;
        const float h = std::clamp(kStripThickness, c.min_height, std::isfinite(c.max_height) ? c.max_height : kStripThickness);
        set_size({std::max(0.0f, w), std::max(0.0f, h)});
    }
    clamp_scroll();
    ensure_index_visible(m_current_index, false);
    request_visible_thumbnails();
}

void RenderPhotoFilmstrip::paint(ktui::PaintContext& ctx) {
    const ktui::Vec2 sz = size();
    const float alpha = std::clamp(m_opacity, 0.0f, 1.0f);
    if (sz.x <= 1.0f || sz.y <= 1.0f || alpha <= 0.01f) return;

    const auto& theme = ktui::ThemeContext::current();
    const ktui::Rect panel = ktui::Rect::from_xywh(0.0f, 0.0f, sz.x, sz.y);

    if (m_floating) {
        const ktui::Color panel_bg = theme.is_dark
            ? ktui::Color{0.10f, 0.105f, 0.125f, 0.88f * alpha}
            : ktui::Color{0.97f, 0.975f, 0.99f, 0.90f * alpha};
        const ktui::Color panel_border = theme.is_dark
            ? ktui::Color{1.0f, 1.0f, 1.0f, 0.15f * alpha}
            : ktui::Color{0.0f, 0.0f, 0.0f, 0.13f * alpha};
        ctx.draw_rect(panel, panel_bg, 12.0f, 0.0f);
        ctx.draw_rect(panel, panel_border, 12.0f, 1.0f);
    } else {
        const ktui::Color bar_bg = theme.is_dark
            ? ktui::Color{0.07f, 0.075f, 0.09f, 0.34f * alpha}
            : ktui::Color{1.0f, 1.0f, 1.0f, 0.45f * alpha};
        const ktui::Color sep_line = theme.is_dark
            ? ktui::Color{1.0f, 1.0f, 1.0f, 0.07f * alpha}
            : ktui::Color{0.0f, 0.0f, 0.0f, 0.07f * alpha};
        ctx.draw_rect(panel, bar_bg, 0.0f, 0.0f);
        switch (m_dock_position) {
            case FilmstripPosition::Bottom:
                ctx.draw_rect(ktui::Rect::from_xywh(0.0f, 0.0f, sz.x, 1.0f), sep_line, 0.0f, 0.0f);
                break;
            case FilmstripPosition::Top:
                ctx.draw_rect(ktui::Rect::from_xywh(0.0f, sz.y - 1.0f, sz.x, 1.0f), sep_line, 0.0f, 0.0f);
                break;
            case FilmstripPosition::Left:
                ctx.draw_rect(ktui::Rect::from_xywh(sz.x - 1.0f, 0.0f, 1.0f, sz.y), sep_line, 0.0f, 0.0f);
                break;
            case FilmstripPosition::Right:
                ctx.draw_rect(ktui::Rect::from_xywh(0.0f, 0.0f, 1.0f, sz.y), sep_line, 0.0f, 0.0f);
                break;
        }
    }

    if (m_files.empty()) return;

    const ktui::Color slot_bg = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.08f * alpha}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.06f * alpha};
    const ktui::Color hover_border = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.48f * alpha}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.36f * alpha};
    const ktui::Color accent{
        theme.colors.primary.r, theme.colors.primary.g, theme.colors.primary.b,
        theme.colors.primary.a * alpha
    };

    const float clip_pad = m_floating ? 4.0f : 0.0f;
    ctx.push_clip(
        ktui::Rect::from_xywh(clip_pad, clip_pad,
                              std::max(0.0f, sz.x - clip_pad * 2.0f),
                              std::max(0.0f, sz.y - clip_pad * 2.0f)),
        m_floating ? 8.0f : 0.0f);

    const float ve = viewport_extent();
    const int n = static_cast<int>(m_files.size());
    std::lock_guard<std::mutex> lk(m_mtx);
    for (int i = 0; i < n; ++i) {
        const float pos = std::round(item_origin(i));
        if (pos + kThumbSize < 0.0f) continue;
        if (pos > ve) break;

        const ktui::Rect r = is_vertical()
            ? ktui::Rect::from_xywh(kCrossPad, pos, kThumbSize, kThumbSize)
            : ktui::Rect::from_xywh(pos, kCrossPad, kThumbSize, kThumbSize);
        const bool selected = (i == m_current_index);
        const bool hovered = (i == m_hovered_index);

        ctx.draw_rect(r, slot_bg, 6.0f, 0.0f);

        const std::string& path = m_files[static_cast<size_t>(i)];
        ThumbEntry* found = nullptr;
        for (auto& e : m_cache) {
            if (e.path == path) {
                found = &e;
                e.last_used = ++m_lru_tick;
                break;
            }
        }

        if (found && found->buffer && found->buffer->valid()) {
            const float inset = selected ? 2.0f : 0.0f;
            const ktui::Rect ir = ktui::Rect::from_xywh(
                r.min_x + inset, r.min_y + inset,
                r.width() - inset * 2.0f, r.height() - inset * 2.0f);
            const float item_alpha = selected ? 1.0f : (hovered ? 0.96f : 0.78f);
            const ktui::Color tint{1.0f, 1.0f, 1.0f, item_alpha * alpha};
            ctx.draw_image(found->cache_key, ir,
                           found->buffer->width, found->buffer->height,
                           found->buffer->pixels.data(),
                           selected ? 4.5f : 6.0f, tint);
        }

        if (selected) {
            ctx.draw_rect(r, accent, 6.0f, 2.0f);
        } else if (hovered) {
            ctx.draw_rect(r, hover_border, 6.0f, 1.25f);
        }
    }

    ctx.pop_clip();
}

ktui::InputMessageResult RenderPhotoFilmstrip::handle_input_message(const ktui::InputMessage& msg) {
    if (msg.kind != ktui::InputMessageKind::Pointer || !msg.pointer) {
        return ktui::InputMessageResult::Ignored;
    }
    const auto& ev = *msg.pointer;

    if (ev.kind_tag == ktui::PointerEventKind::Scroll) {
        const float delta = is_vertical()
            ? ev.delta.y
            : ((std::abs(ev.delta.x) > 1e-4f) ? ev.delta.x : ev.delta.y);
        if (std::abs(delta) > 1e-4f && max_scroll() > 0.0f) {
            m_scroll += delta * 2.0f;
            m_target_scroll = m_scroll;
            clamp_scroll();
            request_visible_thumbnails();
            mark_needs_paint();
        }
        return ktui::InputMessageResult::Handled;
    }

    if (ev.kind_tag == ktui::PointerEventKind::Down && ev.button == ktui::PointerButton::Primary) {
        m_dragging = true;
        m_drag_moved = false;
        m_drag_start = ev.local_position;
        m_drag_start_scroll = m_scroll;
        m_pressed_index = hit_test_item(ev.local_position);
        return ktui::InputMessageResult::Handled;
    }

    if (ev.kind_tag == ktui::PointerEventKind::Move && m_dragging) {
        const float d = is_vertical()
            ? (ev.local_position.y - m_drag_start.y)
            : (ev.local_position.x - m_drag_start.x);
        if (std::abs(d) > 4.0f) {
            m_drag_moved = true;
        }
        if (m_drag_moved && max_scroll() > 0.0f) {
            m_scroll = m_drag_start_scroll - d;
            m_target_scroll = m_scroll;
            clamp_scroll();
            request_visible_thumbnails();
            mark_needs_paint();
        }
        return ktui::InputMessageResult::Handled;
    }

    if (ev.kind_tag == ktui::PointerEventKind::Up || ev.kind_tag == ktui::PointerEventKind::Cancel) {
        const bool was_dragging = m_dragging;
        const bool moved = m_drag_moved;
        const int pressed = m_pressed_index;
        m_dragging = false;
        m_drag_moved = false;
        m_pressed_index = -1;
        if (was_dragging && !moved && ev.kind_tag == ktui::PointerEventKind::Up) {
            const int hit = hit_test_item(ev.local_position);
            if (hit >= 0 && hit == pressed && m_on_select_index) {
                m_on_select_index(hit);
            }
        }
        return was_dragging ? ktui::InputMessageResult::Handled : ktui::InputMessageResult::Ignored;
    }

    return ktui::InputMessageResult::Ignored;
}

// ==================== RenderViewerSplit ====================

RenderViewerSplit::RenderViewerSplit(std::shared_ptr<ktui::RenderBox> canvas,
                                     std::shared_ptr<RenderPhotoFilmstrip> filmstrip)
    : m_canvas(std::move(canvas)), m_filmstrip(std::move(filmstrip)) {
    if (m_canvas) append_child(m_canvas.get());
    if (m_filmstrip) append_child(m_filmstrip.get());

    on_pointer_hover = [this](ktui::PointerEvent& e) {
        if (!m_available || m_mode != FilmstripMode::AutoHide) return;
        if (m_filmstrip && m_filmstrip->is_dragging()) {
            cancel_timer();
            set_target_revealed(true);
            return;
        }

        const bool in_trigger = pointer_in_edge_zone(e.local_position, kTriggerZone);
        const bool in_keep = pointer_in_edge_zone(e.local_position, kKeepZone);

        if (m_handle_hot != in_trigger) {
            m_handle_hot = in_trigger;
            if (m_reveal_progress < 0.99f) {
                mark_needs_paint();
                if (ktui::Window* w = ktui::Window::for_node(this)) w->request_redraw();
            }
        }

        if (m_target_revealed) {
            if (in_keep) {
                if (m_pending_timer == PendingTimer::Hide) cancel_timer();
            } else if (m_pending_timer != PendingTimer::Hide) {
                schedule_timer(PendingTimer::Hide, kHideGraceDelayMs);
            }
        } else {
            if (in_trigger) {
                cancel_timer();
                set_target_revealed(true);
            }
        }
    };

    on_pointer_exit = [this](ktui::PointerEvent&) {
        if (m_handle_hot) {
            m_handle_hot = false;
            mark_needs_paint();
            if (ktui::Window* w = ktui::Window::for_node(this)) w->request_redraw();
        }
        if (!m_available || m_mode != FilmstripMode::AutoHide) return;
        if (m_pending_timer == PendingTimer::Reveal) {
            cancel_timer();
        }
        if (m_target_revealed && (!m_filmstrip || !m_filmstrip->is_dragging())) {
            schedule_timer(PendingTimer::Hide, kHideGraceDelayMs);
        }
    };
}

RenderViewerSplit::~RenderViewerSplit() {
    if (m_canvas && m_canvas->parent() == this) remove_child(m_canvas.get());
    if (m_filmstrip && m_filmstrip->parent() == this) remove_child(m_filmstrip.get());
}

void RenderViewerSplit::set_on_request_tick(std::function<void()> cb) {
    m_on_request_tick = std::move(cb);
    if (m_filmstrip) {
        m_filmstrip->set_on_request_tick(m_on_request_tick);
    }
}

void RenderViewerSplit::notify_tick_needed() {
    m_last_tick_time = std::chrono::steady_clock::now();
    if (m_on_request_tick) {
        m_on_request_tick();
    }
}

void RenderViewerSplit::schedule_timer(PendingTimer timer, int delay_ms) {
    m_pending_timer = timer;
    m_timer_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(delay_ms);
    notify_tick_needed();
}

void RenderViewerSplit::set_target_revealed(bool revealed) {
    if (!m_available || m_mode != FilmstripMode::AutoHide) revealed = false;
    if (m_target_revealed == revealed) return;
    m_target_revealed = revealed;
    if (revealed) {
        // Layout once at final floating geometry so animation frames do zero relayout / zero mutex work
        layout_floating_filmstrip(true);
    }
    if (!ktui::MotionSettings::animations_enabled()) {
        m_reveal_progress = revealed ? 1.0f : 0.0f;
        m_reveal_velocity = 0.0f;
        layout_floating_filmstrip(revealed);
        if (m_filmstrip) m_filmstrip->set_opacity(m_reveal_progress);
        mark_needs_paint();
        if (ktui::Window* w = ktui::Window::for_node(this)) w->request_redraw();
        return;
    }
    // Kick off native VSync animation loop immediately (zero thread sleep latency)
    m_last_tick_time = std::chrono::steady_clock::now();
    mark_needs_paint();
    if (ktui::Window* w = ktui::Window::for_node(this)) {
        w->request_redraw();
    }
}

void RenderViewerSplit::set_filmstrip_config(bool available, FilmstripMode mode, FilmstripPosition pos) {
    const bool changed = (m_available != available || m_mode != mode || m_position != pos);
    m_available = available;
    m_mode = mode;
    m_position = pos;

    cancel_timer();
    m_handle_hot = false;

    if (!m_available || m_mode == FilmstripMode::Hidden) {
        m_target_revealed = false;
        m_reveal_progress = 0.0f;
        m_reveal_velocity = 0.0f;
    } else if (m_mode == FilmstripMode::Docked) {
        m_target_revealed = true;
        m_reveal_progress = 1.0f;
        m_reveal_velocity = 0.0f;
    } else {
        // AutoHide: start collapsed until pointer approaches the docked edge
        if (changed) {
            m_target_revealed = false;
            m_reveal_progress = 0.0f;
            m_reveal_velocity = 0.0f;
        }
    }

    if (m_filmstrip) {
        m_filmstrip->set_orientation(orientation_for_position(pos));
        m_filmstrip->set_dock_position(pos);
        m_filmstrip->set_floating(m_mode == FilmstripMode::AutoHide);
        m_filmstrip->set_opacity(m_reveal_progress);
    }

    if (changed) {
        layout_children();
        mark_needs_paint();
        if (ktui::Window* w = ktui::Window::for_node(this)) {
            w->request_redraw();
        }
    }
}

bool RenderViewerSplit::needs_anim_frame() const noexcept {
    const float target = (m_available && m_mode == FilmstripMode::AutoHide && m_target_revealed)
        ? 1.0f
        : ((m_available && m_mode == FilmstripMode::Docked) ? 1.0f : 0.0f);
    if (m_available && m_mode == FilmstripMode::AutoHide &&
        (std::abs(m_reveal_progress - target) > 0.002f || std::abs(m_reveal_velocity) > 0.01f)) {
        return true;
    }
    if (m_filmstrip && m_filmstrip->needs_scroll_tick()) return true;
    return false;
}

bool RenderViewerSplit::needs_tick() const noexcept {
    return m_pending_timer != PendingTimer::None;
}

bool RenderViewerSplit::tick() {
    const auto now = std::chrono::steady_clock::now();
    float dt = 0.016f;
    if (m_last_tick_time.time_since_epoch().count() > 0) {
        dt = std::chrono::duration<float>(now - m_last_tick_time).count();
        dt = std::clamp(dt, 0.001f, 0.05f);
    }
    m_last_tick_time = now;

    bool changed = false;

    if (m_pending_timer != PendingTimer::None && now >= m_timer_deadline) {
        const PendingTimer fired = m_pending_timer;
        m_pending_timer = PendingTimer::None;
        if (fired == PendingTimer::Reveal) {
            set_target_revealed(true);
            changed = true;
        } else if (fired == PendingTimer::Hide) {
            if (!m_filmstrip || !m_filmstrip->is_dragging()) {
                set_target_revealed(false);
                changed = true;
            }
        }
    }

    if (m_available && m_mode == FilmstripMode::AutoHide) {
        const float target = m_target_revealed ? 1.0f : 0.0f;
        if (std::abs(m_reveal_progress - target) > 0.002f || std::abs(m_reveal_velocity) > 0.01f) {
            if (!ktui::MotionSettings::animations_enabled()) {
                m_reveal_progress = target;
                m_reveal_velocity = 0.0f;
            } else {
                // Sub-stepped semi-implicit Euler spring integration (unconditionally stable)
                float rem = dt;
                while (rem > 0.0f) {
                    const float h = std::min(rem, 0.004f);
                    const float force = kSpringStiffness * (target - m_reveal_progress)
                                      - kSpringDamping * m_reveal_velocity;
                    m_reveal_velocity += force * h;
                    m_reveal_progress += m_reveal_velocity * h;
                    rem -= h;
                }
                if (std::abs(target - m_reveal_progress) <= 0.002f && std::abs(m_reveal_velocity) <= 0.01f) {
                    m_reveal_progress = target;
                    m_reveal_velocity = 0.0f;
                }
            }
            const float alpha = std::clamp(m_reveal_progress, 0.0f, 1.0f);
            if (m_filmstrip) m_filmstrip->set_opacity(alpha);
            if (!m_target_revealed && alpha <= 0.002f && std::abs(m_reveal_velocity) <= 0.01f) {
                layout_floating_filmstrip(false);
            }
            mark_needs_paint();
            changed = true;
        }
    }

    if (m_filmstrip && m_filmstrip->tick_scroll(dt)) {
        changed = true;
    }

    return changed;
}

bool RenderViewerSplit::pointer_in_edge_zone(ktui::PointF p, float zone) const noexcept {
    const ktui::Vec2 sz = size();
    if (sz.x <= 1.0f || sz.y <= 1.0f) return false;
    switch (m_position) {
        case FilmstripPosition::Bottom: return p.y >= sz.y - zone;
        case FilmstripPosition::Top:    return p.y <= zone;
        case FilmstripPosition::Left:   return p.x <= zone;
        case FilmstripPosition::Right:  return p.x >= sz.x - zone;
        default:                        return false;
    }
}

ktui::Vec2 RenderViewerSplit::floating_slide_offset(float spring_pos) const noexcept {
    // Allow subtle spring settle past 1.0 while clamping negative slide
    const float slide = std::round((1.0f - std::clamp(spring_pos, 0.0f, 1.06f)) * kSlideDistancePx);
    switch (m_position) {
        case FilmstripPosition::Left:   return {-slide, 0.0f};
        case FilmstripPosition::Right:  return {slide, 0.0f};
        case FilmstripPosition::Top:    return {0.0f, -slide};
        case FilmstripPosition::Bottom:
        default:                        return {0.0f, slide};
    }
}

void RenderViewerSplit::layout_floating_filmstrip(bool visible) {
    if (!m_filmstrip) return;
    const ktui::Vec2 sz = size();
    if (!m_available || m_mode != FilmstripMode::AutoHide || !visible ||
        sz.x <= 1.0f || sz.y <= 1.0f) {
        m_filmstrip->set_opacity(0.0f);
        m_filmstrip->layout(ktui::BoxConstraints{0.0f, 0.0f, 0.0f, 0.0f});
        m_filmstrip->set_offset({0.0f, 0.0f});
        return;
    }

    m_filmstrip->set_floating(true);
    const float thick = RenderPhotoFilmstrip::kStripThickness;
    const bool vert = (m_position == FilmstripPosition::Left || m_position == FilmstripPosition::Right);
    const float pref = std::max(kThumbSize + kMainPad * 2.0f, m_filmstrip->preferred_extent());

    if (vert) {
        const float max_h = std::max(kThumbSize + kMainPad * 2.0f, sz.y - kFloatEdgePad * 2.0f);
        const float fh = std::min(pref, max_h);
        const float fw = std::min(thick, std::max(0.0f, sz.x - kFloatMargin * 2.0f));
        const float fx = (m_position == FilmstripPosition::Left)
            ? kFloatMargin
            : std::max(kFloatMargin, sz.x - fw - kFloatMargin);
        const float fy = std::round(std::max(kFloatEdgePad, (sz.y - fh) * 0.5f));
        m_filmstrip->layout(ktui::BoxConstraints{fw, fw, fh, fh});
        m_filmstrip->set_offset({std::round(fx), fy});
    } else {
        const float max_w = std::max(kThumbSize + kMainPad * 2.0f, sz.x - kFloatEdgePad * 2.0f);
        const float fw = std::min(pref, max_w);
        const float fh = std::min(thick, std::max(0.0f, sz.y - kFloatMargin * 2.0f));
        const float fx = std::round(std::max(kFloatEdgePad, (sz.x - fw) * 0.5f));
        const float fy = (m_position == FilmstripPosition::Top)
            ? kFloatMargin
            : std::max(kFloatMargin, sz.y - fh - kFloatMargin);
        m_filmstrip->layout(ktui::BoxConstraints{fw, fw, fh, fh});
        m_filmstrip->set_offset({fx, std::round(fy)});
    }
}

void RenderViewerSplit::layout_children() {
    const ktui::Vec2 sz = size();
    const float w = std::max(1.0f, sz.x);
    const float h = std::max(1.0f, sz.y);

    if (!m_available || m_mode == FilmstripMode::Hidden || !m_filmstrip) {
        if (m_filmstrip) {
            m_filmstrip->set_opacity(0.0f);
            m_filmstrip->layout(ktui::BoxConstraints{0.0f, 0.0f, 0.0f, 0.0f});
            m_filmstrip->set_offset({0.0f, 0.0f});
        }
        if (m_canvas) {
            m_canvas->layout(ktui::BoxConstraints{w, w, h, h});
            m_canvas->set_offset({0.0f, 0.0f});
        }
        return;
    }

    if (m_mode == FilmstripMode::AutoHide) {
        if (m_canvas) {
            m_canvas->layout(ktui::BoxConstraints{w, w, h, h});
            m_canvas->set_offset({0.0f, 0.0f});
        }
        const bool vis = m_target_revealed || m_reveal_progress > 0.002f;
        layout_floating_filmstrip(vis);
        if (m_filmstrip) m_filmstrip->set_opacity(std::clamp(m_reveal_progress, 0.0f, 1.0f));
        return;
    }

    // Docked mode: canvas yields space cleanly to the chosen edge
    m_filmstrip->set_floating(false);
    m_filmstrip->set_opacity(1.0f);
    const float thick = RenderPhotoFilmstrip::kStripThickness;
    switch (m_position) {
        case FilmstripPosition::Left: {
            const float sw = std::min(thick, std::max(0.0f, w - 120.0f));
            const float cw = std::max(1.0f, w - sw);
            m_filmstrip->layout(ktui::BoxConstraints{sw, sw, h, h});
            m_filmstrip->set_offset({0.0f, 0.0f});
            if (m_canvas) {
                m_canvas->layout(ktui::BoxConstraints{cw, cw, h, h});
                m_canvas->set_offset({sw, 0.0f});
            }
            break;
        }
        case FilmstripPosition::Right: {
            const float sw = std::min(thick, std::max(0.0f, w - 120.0f));
            const float cw = std::max(1.0f, w - sw);
            if (m_canvas) {
                m_canvas->layout(ktui::BoxConstraints{cw, cw, h, h});
                m_canvas->set_offset({0.0f, 0.0f});
            }
            m_filmstrip->layout(ktui::BoxConstraints{sw, sw, h, h});
            m_filmstrip->set_offset({cw, 0.0f});
            break;
        }
        case FilmstripPosition::Top: {
            const float sh = std::min(thick, std::max(0.0f, h - 120.0f));
            const float ch = std::max(1.0f, h - sh);
            m_filmstrip->layout(ktui::BoxConstraints{w, w, sh, sh});
            m_filmstrip->set_offset({0.0f, 0.0f});
            if (m_canvas) {
                m_canvas->layout(ktui::BoxConstraints{w, w, ch, ch});
                m_canvas->set_offset({0.0f, sh});
            }
            break;
        }
        case FilmstripPosition::Bottom:
        default: {
            const float sh = std::min(thick, std::max(0.0f, h - 120.0f));
            const float ch = std::max(1.0f, h - sh);
            if (m_canvas) {
                m_canvas->layout(ktui::BoxConstraints{w, w, ch, ch});
                m_canvas->set_offset({0.0f, 0.0f});
            }
            m_filmstrip->layout(ktui::BoxConstraints{w, w, sh, sh});
            m_filmstrip->set_offset({0.0f, ch});
            break;
        }
    }
}

void RenderViewerSplit::perform_layout() {
    const auto c = constraints();
    const float w = std::max(1.0f, std::isfinite(c.max_width) ? c.max_width : 800.0f);
    const float h = std::max(1.0f, std::isfinite(c.max_height) ? c.max_height : 600.0f);
    set_size({w, h});
    layout_children();
}

void RenderViewerSplit::paint_edge_handle(ktui::PaintContext& ctx, float alpha) {
    if (alpha <= 0.01f) return;
    const ktui::Vec2 sz = size();
    if (sz.x < 80.0f || sz.y < 80.0f) return;

    const auto& theme = ktui::ThemeContext::current();
    const float base_a = m_handle_hot ? 0.56f : (theme.is_dark ? 0.28f : 0.22f);
    const ktui::Color col = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, base_a * alpha}
        : ktui::Color{0.0f, 0.0f, 0.0f, base_a * alpha};

    constexpr float kLen = 40.0f;
    constexpr float kThick = 4.0f;
    constexpr float kInset = 5.0f;
    ktui::Rect hr{};
    switch (m_position) {
        case FilmstripPosition::Bottom:
            hr = ktui::Rect::from_xywh(std::round((sz.x - kLen) * 0.5f), sz.y - kInset - kThick, kLen, kThick);
            break;
        case FilmstripPosition::Top:
            hr = ktui::Rect::from_xywh(std::round((sz.x - kLen) * 0.5f), kInset, kLen, kThick);
            break;
        case FilmstripPosition::Left:
            hr = ktui::Rect::from_xywh(kInset, std::round((sz.y - kLen) * 0.5f), kThick, kLen);
            break;
        case FilmstripPosition::Right:
            hr = ktui::Rect::from_xywh(sz.x - kInset - kThick, std::round((sz.y - kLen) * 0.5f), kThick, kLen);
            break;
    }
    ctx.draw_rect(hr, col, 2.0f, 0.0f);
}

void RenderViewerSplit::paint(ktui::PaintContext& ctx) {
    // Advance physics spring and smooth scroll right on KerneTile's native VSync frame loop (60-240 FPS)
    if (needs_anim_frame()) {
        (void)tick();
    }

    if (m_canvas) {
        ktui::PaintContext::OffsetScope scope(ctx, m_canvas->offset());
        m_canvas->paint(ctx);
    }
    if (!m_available || m_mode == FilmstripMode::Hidden) return;

    if (m_mode == FilmstripMode::Docked) {
        if (m_filmstrip) {
            ktui::PaintContext::OffsetScope scope(ctx, m_filmstrip->offset());
            m_filmstrip->paint(ctx);
        }
        if (needs_anim_frame()) {
            mark_needs_paint();
            if (ktui::Window* w = ktui::Window::for_node(this)) w->request_redraw();
        }
        return;
    }

    // AutoHide mode: subtle edge handle when collapsed, frosted floating pill driven by physics spring
    const float alpha = std::clamp(m_reveal_progress, 0.0f, 1.0f);
    if (alpha < 0.99f) {
        paint_edge_handle(ctx, 1.0f - alpha);
    }
    if (alpha > 0.01f && m_filmstrip) {
        const ktui::Vec2 slide = floating_slide_offset(m_reveal_progress);
        const ktui::Vec2 off = m_filmstrip->offset();
        ktui::PaintContext::OffsetScope scope(ctx, ktui::Vec2{off.x + slide.x, off.y + slide.y});
        m_filmstrip->paint(ctx);
    }

    if (needs_anim_frame()) {
        mark_needs_paint();
        if (ktui::Window* w = ktui::Window::for_node(this)) w->request_redraw();
    }
}

ktui::InputMessageResult RenderViewerSplit::handle_input_message(const ktui::InputMessage&) {
    return ktui::InputMessageResult::Ignored;
}

} // namespace kphoto
