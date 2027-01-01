#include "viewer/photo_filmstrip.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace kphoto {

namespace {

constexpr float kStripHeight = 72.0f;
constexpr float kThumbSize = 56.0f;
constexpr float kThumbGap = 6.0f;
constexpr float kPadX = 12.0f;
constexpr float kPadY = 8.0f;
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

std::shared_ptr<ktui::ImageBuffer> RenderPhotoFilmstrip::build_square_thumbnail(
    const ktui::ImageBuffer& src, uint32_t target_dim) {
    const uint8_t* px = active_pixels_of(src);
    if (!px || src.width == 0 || src.height == 0 || target_dim == 0) return nullptr;
    const uint64_t src_count = static_cast<uint64_t>(src.width) * static_cast<uint64_t>(src.height);
    if (src_count * 4ULL > active_pixel_bytes_of(src)) return nullptr;

    // Center-crop square region from source image (cover fit)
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
        m_scroll_x = 0.0f;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            ++m_generation;
            m_pending_paths.clear();
        }
    }
    ensure_index_visible(m_current_index);
    request_visible_thumbnails();
    mark_needs_paint();
}

void RenderPhotoFilmstrip::set_current_index(int current_index) {
    if (m_current_index == current_index) return;
    m_current_index = current_index;
    ensure_index_visible(m_current_index);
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

float RenderPhotoFilmstrip::content_width() const noexcept {
    if (m_files.empty()) return 0.0f;
    const float n = static_cast<float>(m_files.size());
    return kPadX * 2.0f + n * kThumbSize + std::max(0.0f, n - 1.0f) * kThumbGap;
}

float RenderPhotoFilmstrip::max_scroll_x() const noexcept {
    return std::max(0.0f, content_width() - size().x);
}

float RenderPhotoFilmstrip::item_origin_x(int index) const noexcept {
    const float cw = content_width();
    const float vw = size().x;
    const float base_x = (cw < vw) ? std::round((vw - cw) * 0.5f) : -m_scroll_x;
    return base_x + kPadX + static_cast<float>(index) * (kThumbSize + kThumbGap);
}

void RenderPhotoFilmstrip::clamp_scroll() noexcept {
    m_scroll_x = std::clamp(m_scroll_x, 0.0f, max_scroll_x());
}

void RenderPhotoFilmstrip::ensure_index_visible(int index) noexcept {
    if (index < 0 || index >= static_cast<int>(m_files.size())) return;
    const float vw = size().x;
    if (vw <= 1.0f) return;
    const float cw = content_width();
    if (cw <= vw) {
        m_scroll_x = 0.0f;
        return;
    }
    const float item_center = kPadX + static_cast<float>(index) * (kThumbSize + kThumbGap) + kThumbSize * 0.5f;
    const float target_scroll = item_center - vw * 0.5f;
    m_scroll_x = std::clamp(target_scroll, 0.0f, max_scroll_x());
}

int RenderPhotoFilmstrip::hit_test_item(ktui::PointF p) const noexcept {
    if (p.y < kPadY || p.y > kPadY + kThumbSize || m_files.empty()) return -1;
    const int n = static_cast<int>(m_files.size());
    for (int i = 0; i < n; ++i) {
        const float x = item_origin_x(i);
        if (x + kThumbSize < 0.0f) continue;
        if (x > size().x) break;
        if (p.x >= x && p.x <= x + kThumbSize) return i;
    }
    return -1;
}

void RenderPhotoFilmstrip::request_visible_thumbnails() {
    if (m_files.empty()) return;
    const float vw = std::max(size().x, 800.0f);
    const int n = static_cast<int>(m_files.size());

    // Collect visible + 4-item buffer on each side, prioritized around current_index
    std::vector<int> candidates;
    for (int i = 0; i < n; ++i) {
        const float x = item_origin_x(i);
        if (x + kThumbSize >= -4.0f * (kThumbSize + kThumbGap) &&
            x <= vw + 4.0f * (kThumbSize + kThumbGap)) {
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
    const float w = std::isfinite(c.max_width) ? c.max_width : 800.0f;
    set_size({std::max(1.0f, w), kStripHeight});
    clamp_scroll();
    ensure_index_visible(m_current_index);
    request_visible_thumbnails();
}

void RenderPhotoFilmstrip::paint(ktui::PaintContext& ctx) {
    const auto& theme = ktui::ThemeContext::current();
    const ktui::Vec2 sz = size();

    // Subtle frosted strip background + top hairline
    const ktui::Color strip_bg = theme.is_dark
        ? ktui::Color{0.07f, 0.075f, 0.09f, 0.30f}
        : ktui::Color{1.0f, 1.0f, 1.0f, 0.40f};
    const ktui::Color top_line = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.06f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.06f};
    ctx.draw_rect(ktui::Rect::from_xywh(0.0f, 0.0f, sz.x, sz.y), strip_bg, 0.0f, 0.0f);
    ctx.draw_rect(ktui::Rect::from_xywh(0.0f, 0.0f, sz.x, 1.0f), top_line, 0.0f, 0.0f);

    if (m_files.empty()) return;

    const ktui::Color slot_bg = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.07f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.06f};
    const ktui::Color hover_border = theme.is_dark
        ? ktui::Color{1.0f, 1.0f, 1.0f, 0.42f}
        : ktui::Color{0.0f, 0.0f, 0.0f, 0.35f};
    const ktui::Color accent = theme.colors.primary;

    ctx.push_clip(ktui::Rect::from_xywh(0.0f, 0.0f, sz.x, sz.y), 0.0f);

    const int n = static_cast<int>(m_files.size());
    std::lock_guard<std::mutex> lk(m_mtx);
    for (int i = 0; i < n; ++i) {
        const float x = std::round(item_origin_x(i));
        if (x + kThumbSize < 0.0f) continue;
        if (x > sz.x) break;

        const ktui::Rect r = ktui::Rect::from_xywh(x, kPadY, kThumbSize, kThumbSize);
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
            const ktui::Color tint = (selected || hovered)
                ? ktui::Color{1.0f, 1.0f, 1.0f, 1.0f}
                : ktui::Color{1.0f, 1.0f, 1.0f, 0.82f};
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

    if (ev.kind_tag == ktui::PointerEventKind::Exit) {
        if (m_hovered_index != -1) {
            m_hovered_index = -1;
            cursor_shape = ktui::CursorShape::Arrow;
            mark_needs_paint();
        }
        return ktui::InputMessageResult::Ignored;
    }

    if (ev.kind_tag == ktui::PointerEventKind::Scroll) {
        const float delta = (std::abs(ev.delta.x) > 1e-4f) ? ev.delta.x : ev.delta.y;
        if (std::abs(delta) > 1e-4f && max_scroll_x() > 0.0f) {
            m_scroll_x -= delta * 72.0f;
            clamp_scroll();
            request_visible_thumbnails();
            mark_needs_paint();
            return ktui::InputMessageResult::Handled;
        }
        return ktui::InputMessageResult::Ignored;
    }

    if (ev.kind_tag == ktui::PointerEventKind::Down && ev.button == ktui::PointerButton::Primary) {
        m_dragging = true;
        m_drag_moved = false;
        m_drag_start = ev.local_position;
        m_drag_start_scroll = m_scroll_x;
        m_pressed_index = hit_test_item(ev.local_position);
        return ktui::InputMessageResult::Handled;
    }

    if (ev.kind_tag == ktui::PointerEventKind::Move) {
        if (m_dragging) {
            const float dx = ev.local_position.x - m_drag_start.x;
            if (std::abs(dx) > 4.0f) {
                m_drag_moved = true;
            }
            if (m_drag_moved && max_scroll_x() > 0.0f) {
                m_scroll_x = m_drag_start_scroll - dx;
                clamp_scroll();
                request_visible_thumbnails();
                mark_needs_paint();
            }
            return ktui::InputMessageResult::Handled;
        }
        const int h = hit_test_item(ev.local_position);
        if (h != m_hovered_index) {
            m_hovered_index = h;
            cursor_shape = (h >= 0) ? ktui::CursorShape::PointingHand : ktui::CursorShape::Arrow;
            mark_needs_paint();
        }
        return ktui::InputMessageResult::Ignored;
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

} // namespace kphoto
