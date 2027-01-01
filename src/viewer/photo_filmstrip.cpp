#include "viewer/photo_filmstrip.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace kphoto {

namespace {

constexpr float kThumbImageSz = 56.0f;
constexpr float kThumbGap = 6.0f;
constexpr uint32_t kThumbPx = 64u;   // Compact 64x64 RGBA (~16 KB/thumb, 3x less RAM than 112x112)
constexpr size_t kMaxStripItems = 64;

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

PhotoFilmstrip::PhotoFilmstrip(const CodecRegistry* codecs)
    : m_codecs(codecs) {
    // Worker thread is lazily spawned on first set_decoding_enabled(true) for zero idle overhead
}

PhotoFilmstrip::~PhotoFilmstrip() {
    shutdown();
}

void PhotoFilmstrip::shutdown() {
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_stop) return;
        m_stop = true;
        m_pending_jobs.clear();
    }
    m_cv.notify_all();
    if (m_worker.joinable()) {
        m_worker.join();
    }
}

std::shared_ptr<ktui::ImageBuffer> PhotoFilmstrip::build_square_thumbnail(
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

bool PhotoFilmstrip::set_items(const std::vector<std::string>& files, int current_index) {
    const size_t n = std::min(files.size(), kMaxStripItems);
    std::vector<std::string> trimmed(files.begin(), files.begin() + static_cast<ptrdiff_t>(n));
    const bool same = (m_files == trimmed);
    m_selected_idx.set(current_index);
    if (same) {
        return false;
    }

    m_files = std::move(trimmed);
    // Keep old State objects alive until the old widget tree is detached in build_viewer_widget()
    for (auto& st : m_thumb_states) {
        m_retired_thumb_states.push_back(std::move(st));
    }
    m_thumb_states.clear();
    m_thumb_states.reserve(m_files.size());
    for (size_t i = 0; i < m_files.size(); ++i) {
        m_thumb_states.push_back(
            std::make_shared<ktui::State<std::shared_ptr<ktui::ImageBuffer>>>(std::shared_ptr<ktui::ImageBuffer>{}));
    }

    {
        std::lock_guard<std::mutex> lk(m_mtx);
        ++m_generation;
        m_pending_jobs.clear();
    }
    if (m_decoding_enabled) {
        enqueue_thumbnails_around(current_index);
    }
    return true;
}

void PhotoFilmstrip::set_decoding_enabled(bool enabled) {
    if (m_decoding_enabled == enabled) return;
    m_decoding_enabled = enabled;
    if (enabled) {
        if (!m_worker.joinable()) {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_stop = false;
            m_worker = std::thread([this]() { worker_loop(); });
        }
        enqueue_thumbnails_around(m_selected_idx.get());
    } else {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_pending_jobs.clear();
    }
}

void PhotoFilmstrip::set_current_index(int current_index) {
    m_selected_idx.set(current_index);
}

void PhotoFilmstrip::seed_thumbnail(const std::string& path, const ktui::ImageBuffer& src) {
    if (!m_decoding_enabled || path.empty() || !src.valid()) return;
    for (size_t i = 0; i < m_files.size() && i < m_thumb_states.size(); ++i) {
        if (m_files[i] == path) {
            if (!m_thumb_states[i]->get()) {
                if (auto thumb = build_square_thumbnail(src, kThumbPx)) {
                    m_thumb_states[i]->set(std::move(thumb));
                }
            }
            return;
        }
    }
}

void PhotoFilmstrip::enqueue_thumbnails_around(int center_index) {
    if (m_files.empty()) return;
    const int n = static_cast<int>(m_files.size());
    const int center = std::clamp(center_index, 0, n - 1);

    std::vector<int> order;
    order.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) order.push_back(i);
    std::sort(order.begin(), order.end(), [center](int a, int b) {
        return std::abs(a - center) < std::abs(b - center);
    });

    {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_pending_jobs.clear();
        for (int idx : order) {
            const size_t u = static_cast<size_t>(idx);
            if (u < m_thumb_states.size() && !m_thumb_states[u]->get()) {
                m_pending_jobs.emplace_back(u, m_files[u]);
            }
        }
    }
    m_cv.notify_one();
}

void PhotoFilmstrip::worker_loop() {
    for (;;) {
        std::pair<size_t, std::string> job;
        uint64_t gen = 0;
        {
            std::unique_lock<std::mutex> lk(m_mtx);
            m_cv.wait(lk, [this]() { return m_stop || !m_pending_jobs.empty(); });
            if (m_stop) break;
            job = std::move(m_pending_jobs.front());
            m_pending_jobs.erase(m_pending_jobs.begin());
            gen = m_generation;
        }

        if (!m_codecs || job.second.empty()) continue;

        DecodeOptions thumb_opt{};
        thumb_opt.max_dimension = 256;
        thumb_opt.apply_icc_profile = false;
        thumb_opt.first_frame_only = true;
        DecodedImage dec = m_codecs->decode_file(job.second, thumb_opt);
        std::shared_ptr<ktui::ImageBuffer> thumb;
        if (dec.ok() && !dec.is_svg && dec.buffer && dec.buffer->valid()) {
            thumb = build_square_thumbnail(*dec.buffer, kThumbPx);
        }
        if (!thumb) continue;

        const size_t idx = job.first;
        ktui::Application::post_task_if_alive([this, gen, idx, thumb = std::move(thumb)]() {
            uint64_t cur_gen = 0;
            {
                std::lock_guard<std::mutex> lk(m_mtx);
                cur_gen = m_generation;
            }
            if (cur_gen != gen || idx >= m_thumb_states.size()) return;
            m_thumb_states[idx]->set(thumb);
        });
    }
}

ktui::WidgetPtr PhotoFilmstrip::build_viewer_widget(
    ktui::WidgetPtr canvas_widget,
    bool available,
    FilmstripMode mode,
    FilmstripPosition pos,
    ktui::State<bool>& revealed_state,
    ktui::State<bool>& handle_visible_state) {
    // Old viewer subtree has already been detached before calling build_viewer_widget(), safe to free retired states
    m_retired_thumb_states.clear();
    if (!available || mode == FilmstripMode::Hidden || m_files.size() <= 1) {
        return canvas_widget;
    }

    const bool vertical = (pos == FilmstripPosition::Left || pos == FilmstripPosition::Right);
    const bool floating = (mode == FilmstripMode::AutoHide);
    const int cur_sel = m_selected_idx.get();

    // Build native KTUI thumbnail tiles (clean borderless ktui::Image inside click wrapper)
    std::vector<ktui::WidgetPtr> tiles;
    tiles.reserve(m_files.size());
    for (size_t i = 0; i < m_files.size(); ++i) {
        const int idx = static_cast<int>(i);
        const bool is_sel = (idx == cur_sel);
        auto thumb_st = m_thumb_states[i];
        const auto& theme = ktui::ThemeContext::current();

        ktui::WidgetPtr img_w = ktui::Image(thumb_st->get())
            .size(kThumbImageSz, kThumbImageSz)
            .stretch(ktui::ImageStretch::UniformToFill)
            .corner_radius(6.0f)
            .opacity(is_sel ? 1.0f : 0.72f)
            .border(is_sel ? theme.colors.primary : ktui::Color{0, 0, 0, 0}, is_sel ? 2.0f : 0.0f)
            .bind(*thumb_st, [](ktui::RenderImage& img, const std::shared_ptr<ktui::ImageBuffer>& buf) {
                img.set_source(buf);
            })
            .bind(m_selected_idx, [idx](ktui::RenderImage& img, int cur) {
                const auto& t = ktui::ThemeContext::current();
                img.set_opacity(cur == idx ? 1.0f : 0.72f);
                img.set_border(cur == idx ? t.colors.primary : ktui::Color{0, 0, 0, 0}, cur == idx ? 2.0f : 0.0f);
            });

        ktui::WidgetPtr tile_w = ktui::Box { std::move(img_w) }
            .size(kThumbImageSz, kThumbImageSz)
            .corner_radius(6.0f)
            .tactile_press(true)
            .on_click([this, idx]() {
                if (m_on_select_index) m_on_select_index(idx);
            });

        tiles.push_back(std::move(tile_w));
    }

    ktui::WidgetPtr list_w = vertical
        ? ktui::WidgetPtr(ktui::VStack(std::move(tiles)).spacing(kThumbGap).align_items(ktui::AlignItems::Center))
        : ktui::WidgetPtr(ktui::HStack(std::move(tiles)).spacing(kThumbGap).align_items(ktui::AlignItems::Center));

    ktui::WidgetPtr scroll_w = ktui::ScrollView { std::move(list_w) }
        .horizontal_scroll(!vertical)
        .scrollbar_layout_mode(ktui::ScrollBarLayoutMode::Hidden)
        .rubber_band(true)
        .feather(true, 14.0f);

    const auto& theme = ktui::ThemeContext::current();
    const ktui::Color docked_bg = theme.is_dark
        ? ktui::Color{0.07f, 0.075f, 0.09f, 0.30f}
        : ktui::Color{1.0f, 1.0f, 1.0f, 0.42f};
    const ktui::Color float_bg = theme.is_dark
        ? ktui::Color{0.09f, 0.095f, 0.115f, 0.80f}
        : ktui::Color{0.97f, 0.975f, 0.99f, 0.86f};

    if (!floating) {
        // Docked mode: clean borderless surface
        ktui::WidgetPtr docked_bar = vertical
            ? ktui::WidgetPtr(
                ktui::Box { std::move(scroll_w) }
                    .width(kThumbImageSz + 14.0f)
                    .padding(8.0f, 7.0f)
                    .background(docked_bg)
                    .corner_radius(0.0f))
            : ktui::WidgetPtr(
                ktui::Box { std::move(scroll_w) }
                    .height(kThumbImageSz + 14.0f)
                    .padding(7.0f, 8.0f)
                    .background(docked_bg)
                    .corner_radius(0.0f));

        switch (pos) {
            case FilmstripPosition::Left:
                return ktui::HStack {
                    std::move(docked_bar),
                    ktui::Expanded { std::move(canvas_widget) }
                }.align_items(ktui::AlignItems::Stretch).spacing(0.0f);
            case FilmstripPosition::Right:
                return ktui::HStack {
                    ktui::Expanded { std::move(canvas_widget) },
                    std::move(docked_bar)
                }.align_items(ktui::AlignItems::Stretch).spacing(0.0f);
            case FilmstripPosition::Top:
                return ktui::VStack {
                    std::move(docked_bar),
                    ktui::Expanded { std::move(canvas_widget) }
                }.align_items(ktui::AlignItems::Stretch).spacing(0.0f);
            case FilmstripPosition::Bottom:
            default:
                return ktui::VStack {
                    ktui::Expanded { std::move(canvas_widget) },
                    std::move(docked_bar)
                }.align_items(ktui::AlignItems::Stretch).spacing(0.0f);
        }
    }

    // AutoHide (Floating) mode: clean borderless frosted pill with native KTUI Spring Slide+Fade
    ktui::Alignment edge_align = ktui::Alignment::bottom_center();
    ktui::Vec2 slide_vec{0.0f, 18.0f};
    switch (pos) {
        case FilmstripPosition::Top:
            edge_align = ktui::Alignment::top_center();
            slide_vec = {0.0f, -18.0f};
            break;
        case FilmstripPosition::Left:
            edge_align = ktui::Alignment::center_left();
            slide_vec = {-18.0f, 0.0f};
            break;
        case FilmstripPosition::Right:
            edge_align = ktui::Alignment::center_right();
            slide_vec = {18.0f, 0.0f};
            break;
        case FilmstripPosition::Bottom:
        default:
            edge_align = ktui::Alignment::bottom_center();
            slide_vec = {0.0f, 18.0f};
            break;
    }

    ktui::WidgetPtr floating_card = vertical
        ? ktui::WidgetPtr(
            ktui::Box {
                ktui::Box { std::move(scroll_w) }
                    .width(kThumbImageSz + 14.0f)
                    .max_height(520.0f)
                    .padding(8.0f, 7.0f)
                    .background(float_bg)
                    .corner_radius(10.0f)
            }.padding(10.0f))
        : ktui::WidgetPtr(
            ktui::Box {
                ktui::Box { std::move(scroll_w) }
                    .height(kThumbImageSz + 14.0f)
                    .max_width(820.0f)
                    .padding(7.0f, 8.0f)
                    .background(float_bg)
                    .corner_radius(10.0f)
            }.padding(10.0f));

    ktui::WidgetPtr edge_handle = ktui::Box {
        ktui::Box()
            .size(vertical ? 4.0f : 40.0f, vertical ? 40.0f : 4.0f)
            .corner_radius(2.0f)
            .background(theme.is_dark ? ktui::Color{1, 1, 1, 0.30f} : ktui::Color{0, 0, 0, 0.24f})
    }.padding(5.0f);

    ktui::WidgetPtr floating_overlay = ktui::Align {
        ktui::Visibility { std::move(floating_card) }
            .visible(revealed_state.get())
            .animate_slide(slide_vec)
            .bind(&ktui::RenderVisibility::set_visible, revealed_state)
    }.alignment(edge_align);

    ktui::WidgetPtr handle_overlay = ktui::Align {
        ktui::Visibility { std::move(edge_handle) }
            .visible(handle_visible_state.get())
            .animate_slide(ktui::Vec2{0.0f, 0.0f})
            .bind(&ktui::RenderVisibility::set_visible, handle_visible_state)
    }.alignment(edge_align);

    return ktui::ZStack {
        std::move(canvas_widget),
        std::move(handle_overlay),
        std::move(floating_overlay)
    }.fit(ktui::StackFit::Expand);
}

} // namespace kphoto
