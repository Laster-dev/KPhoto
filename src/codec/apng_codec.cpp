#include "apng_codec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace kphoto {

namespace {

static constexpr uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};

uint16_t rd16be(const uint8_t* p) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t rd32be(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

void wr32be(uint8_t* p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[3] = static_cast<uint8_t>(v & 0xFFu);
}

uint32_t png_crc32(const uint8_t* data, size_t len, uint32_t crc = 0xFFFFFFFFu) noexcept {
    static const auto table = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[n] = c;
        }
        return t;
    }();
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc;
}

void append_png_chunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* payload, size_t len) {
    const size_t base = out.size();
    out.resize(base + 8u + len + 4u);
    wr32be(out.data() + base, static_cast<uint32_t>(len));
    std::memcpy(out.data() + base + 4u, type, 4u);
    if (len > 0 && payload) {
        std::memcpy(out.data() + base + 8u, payload, len);
    }
    const uint32_t crc = png_crc32(out.data() + base + 4u, 4u + len) ^ 0xFFFFFFFFu;
    wr32be(out.data() + base + 8u + len, crc);
}

struct SliceRef {
    size_t offset{0};
    size_t size{0};
};

struct RawChunkRef {
    char type[4];
    size_t offset{0};
    size_t size{0};
};

struct ApngFrameDesc {
    uint32_t width{0};
    uint32_t height{0};
    uint32_t x_offset{0};
    uint32_t y_offset{0};
    uint32_t delay_ms{100};
    uint8_t dispose_op{0}; // 0=NONE, 1=BACKGROUND, 2=PREVIOUS
    uint8_t blend_op{0};   // 0=SOURCE, 1=OVER
    std::vector<SliceRef> idat_slices;
};

constexpr uint8_t kDisposeBackground = 1;
constexpr uint8_t kDisposePrevious = 2;
constexpr uint8_t kBlendSource = 0;

void composite_frame(uint8_t* canvas, uint32_t cw, uint32_t ch,
                     const uint8_t* src, const ApngFrameDesc& fd) noexcept {
    const uint32_t fw = fd.width;
    const uint32_t fh = fd.height;
    const uint32_t ox = fd.x_offset;
    const uint32_t oy = fd.y_offset;
    if (ox + fw > cw || oy + fh > ch) return;

    for (uint32_t y = 0; y < fh; ++y) {
        uint8_t* drow = canvas + (static_cast<size_t>(oy + y) * cw + ox) * 4u;
        const uint8_t* srow = src + static_cast<size_t>(y) * fw * 4u;
        if (fd.blend_op == kBlendSource) {
            std::memcpy(drow, srow, static_cast<size_t>(fw) * 4u);
            continue;
        }
        for (uint32_t x = 0; x < fw; ++x) {
            const uint8_t sr = srow[x * 4u + 0];
            const uint8_t sg = srow[x * 4u + 1];
            const uint8_t sb = srow[x * 4u + 2];
            const uint8_t sa = srow[x * 4u + 3];
            if (sa == 0) continue;
            if (sa == 255) {
                drow[x * 4u + 0] = sr;
                drow[x * 4u + 1] = sg;
                drow[x * 4u + 2] = sb;
                drow[x * 4u + 3] = 255;
                continue;
            }
            const uint8_t dr = drow[x * 4u + 0];
            const uint8_t dg = drow[x * 4u + 1];
            const uint8_t db = drow[x * 4u + 2];
            const uint8_t da = drow[x * 4u + 3];

            const float sfa = sa / 255.0f;
            const float dfa = da / 255.0f;
            const float out_a = sfa + dfa * (1.0f - sfa);
            if (out_a <= 1e-6f) {
                drow[x * 4u + 0] = 0;
                drow[x * 4u + 1] = 0;
                drow[x * 4u + 2] = 0;
                drow[x * 4u + 3] = 0;
            } else {
                const float inv_a = 1.0f / out_a;
                const float d_weight = dfa * (1.0f - sfa);
                drow[x * 4u + 0] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround((sr * sfa + dr * d_weight) * inv_a)), 0, 255));
                drow[x * 4u + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround((sg * sfa + dg * d_weight) * inv_a)), 0, 255));
                drow[x * 4u + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround((sb * sfa + db * d_weight) * inv_a)), 0, 255));
                drow[x * 4u + 3] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(out_a * 255.0f)), 0, 255));
            }
        }
    }
}

void clear_canvas_rect(uint8_t* canvas, uint32_t cw, uint32_t ch,
                       uint32_t ox, uint32_t oy, uint32_t w, uint32_t h) noexcept {
    if (ox + w > cw || oy + h > ch) return;
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t* drow = canvas + (static_cast<size_t>(oy + y) * cw + ox) * 4u;
        std::memset(drow, 0, static_cast<size_t>(w) * 4u);
    }
}

// Single-canvas streaming APNG decoder: keeps only compressed APNG bytes + 1 active RGBA canvas!
class ApngStreamDecoder final : public IAnimatedStream {
public:
    bool init(std::span<const uint8_t> bytes, bool first_frame_only, std::string& err) {
        if (bytes.size() < 33 || std::memcmp(bytes.data(), kPngSig, 8) != 0) {
            err = "无效的 APNG 文件头";
            return false;
        }

        bool has_ihdr = false;
        bool has_actl = false;
        bool seen_idat = false;
        bool fctl_before_idat = false;

        size_t pos = 8;
        while (pos + 12 <= bytes.size()) {
            const uint32_t len = rd32be(bytes.data() + pos);
            const char* type = reinterpret_cast<const char*>(bytes.data() + pos + 4);
            const size_t data_off = pos + 8;
            if (static_cast<uint64_t>(data_off) + len + 4 > bytes.size()) break;

            if (std::memcmp(type, "IHDR", 4) == 0 && len == 13) {
                std::memcpy(m_ihdr.data(), bytes.data() + data_off, 13);
                m_width = rd32be(m_ihdr.data());
                m_height = rd32be(m_ihdr.data() + 4);
                has_ihdr = true;
            } else if (std::memcmp(type, "PLTE", 4) == 0 || std::memcmp(type, "tRNS", 4) == 0) {
                RawChunkRef rc{};
                std::memcpy(rc.type, type, 4);
                rc.offset = data_off;
                rc.size = len;
                m_shared_chunks.push_back(rc);
            } else if (std::memcmp(type, "acTL", 4) == 0 && len == 8) {
                has_actl = true;
            } else if (std::memcmp(type, "fcTL", 4) == 0 && len == 26) {
                const uint8_t* p = bytes.data() + data_off;
                ApngFrameDesc fd{};
                fd.width = rd32be(p + 4);
                fd.height = rd32be(p + 8);
                fd.x_offset = rd32be(p + 12);
                fd.y_offset = rd32be(p + 16);
                const uint16_t dnum = rd16be(p + 20);
                uint16_t dden = rd16be(p + 22);
                if (dden == 0) dden = 100;
                const double ms = (dnum == 0) ? 16.0 : (static_cast<double>(dnum) * 1000.0 / static_cast<double>(dden));
                fd.delay_ms = static_cast<uint32_t>(std::max(16.0, std::round(ms)));
                fd.dispose_op = p[24];
                fd.blend_op = p[25];
                if (!seen_idat) fctl_before_idat = true;
                m_frames.push_back(std::move(fd));
            } else if (std::memcmp(type, "IDAT", 4) == 0) {
                seen_idat = true;
                if (fctl_before_idat && !m_frames.empty()) {
                    m_frames.back().idat_slices.push_back(SliceRef{data_off, len});
                }
            } else if (std::memcmp(type, "fdAT", 4) == 0 && len > 4) {
                if (!m_frames.empty()) {
                    m_frames.back().idat_slices.push_back(SliceRef{data_off + 4, len - 4});
                }
            } else if (std::memcmp(type, "IEND", 4) == 0) {
                break;
            }

            pos = data_off + len + 4;
        }

        if (!has_ihdr || !has_actl || m_width == 0 || m_height == 0 ||
            static_cast<uint64_t>(m_width) * m_height > 64ULL * 1024ULL * 1024ULL) {
            err = "APNG 画布尺寸或头部无效";
            return false;
        }

        // Filter out invalid/empty frame descriptors
        m_frames.erase(std::remove_if(m_frames.begin(), m_frames.end(), [this](const ApngFrameDesc& fd) {
            return fd.idat_slices.empty() || fd.width == 0 || fd.height == 0 ||
                   fd.x_offset + fd.width > m_width || fd.y_offset + fd.height > m_height;
        }), m_frames.end());

        if (m_frames.empty()) {
            err = "APNG 未包含有效动画帧";
            return false;
        }

        if (first_frame_only) {
            m_frames.resize(1);
            m_view = bytes;
        } else if (m_frames.size() > 1u) {
            m_bytes.assign(bytes.begin(), bytes.end());
            m_view = m_bytes;
        } else {
            m_view = bytes;
        }
        return true;
    }

    [[nodiscard]] uint32_t width() const noexcept { return m_width; }
    [[nodiscard]] uint32_t height() const noexcept { return m_height; }
    [[nodiscard]] size_t frame_count() const noexcept override { return m_frames.size(); }
    [[nodiscard]] size_t current_frame() const noexcept override { return m_cur_frame; }
    [[nodiscard]] uint32_t current_delay_ms() const noexcept override {
        return m_frames.empty() ? 100u : m_frames[m_cur_frame % m_frames.size()].delay_ms;
    }

    bool seek_frame(size_t target_frame, std::vector<uint8_t>& dst_pixels) override {
        if (m_frames.empty() || m_view.empty()) return false;
        target_frame %= m_frames.size();
        const size_t expected_bytes = static_cast<size_t>(m_width) * m_height * 4u;
        if (dst_pixels.size() != expected_bytes) {
            dst_pixels.assign(expected_bytes, 0u);
            m_has_decoded = false;
        }

        if (!m_has_decoded || target_frame == 0u || target_frame < m_cur_frame) {
            std::memset(dst_pixels.data(), 0, expected_bytes);
            m_prev_dispose = 0;
            m_prev_x = m_prev_y = m_prev_w = m_prev_h = 0;
            for (size_t i = 0; i <= target_frame; ++i) {
                if (!render_frame_onto(i, dst_pixels)) return false;
            }
            m_cur_frame = target_frame;
            m_has_decoded = true;
            return true;
        }

        if (target_frame == m_cur_frame) return true;

        for (size_t i = m_cur_frame + 1u; i <= target_frame; ++i) {
            if (!render_frame_onto(i, dst_pixels)) return false;
        }
        m_cur_frame = target_frame;
        m_has_decoded = true;
        return true;
    }

private:
    bool render_frame_onto(size_t idx, std::vector<uint8_t>& dst_pixels) {
        const auto& fd = m_frames[idx];
        const size_t frame_bytes = static_cast<size_t>(m_width) * m_height * 4u;

        // Apply previous frame's post-disposal before drawing this frame
        if (idx > 0u) {
            if (m_prev_dispose == kDisposeBackground) {
                clear_canvas_rect(dst_pixels.data(), m_width, m_height, m_prev_x, m_prev_y, m_prev_w, m_prev_h);
            } else if (m_prev_dispose == kDisposePrevious && m_prev_canvas.size() == frame_bytes) {
                std::memcpy(dst_pixels.data(), m_prev_canvas.data(), frame_bytes);
            }
        }

        uint8_t eff_dispose = fd.dispose_op;
        if (idx == 0u && eff_dispose == kDisposePrevious) {
            eff_dispose = kDisposeBackground;
        }
        if (eff_dispose == kDisposePrevious) {
            m_prev_canvas.assign(dst_pixels.begin(), dst_pixels.end());
        }

        m_synth_png.clear();
        m_synth_png.insert(m_synth_png.end(), std::begin(kPngSig), std::end(kPngSig));

        std::array<uint8_t, 13> frame_ihdr = m_ihdr;
        wr32be(frame_ihdr.data(), fd.width);
        wr32be(frame_ihdr.data() + 4, fd.height);
        append_png_chunk(m_synth_png, "IHDR", frame_ihdr.data(), frame_ihdr.size());

        for (const auto& sc : m_shared_chunks) {
            append_png_chunk(m_synth_png, sc.type, m_view.data() + sc.offset, sc.size);
        }
        for (const auto& sl : fd.idat_slices) {
            append_png_chunk(m_synth_png, "IDAT", m_view.data() + sl.offset, sl.size);
        }
        append_png_chunk(m_synth_png, "IEND", nullptr, 0);

        auto sub = ktui::ImageBuffer::load_memory(m_synth_png.data(), m_synth_png.size(), 0);
        if (!sub || !sub->valid() || sub->width != fd.width || sub->height != fd.height) {
            return false;
        }

        composite_frame(dst_pixels.data(), m_width, m_height, sub->pixels.data(), fd);
        m_prev_dispose = eff_dispose;
        m_prev_x = fd.x_offset;
        m_prev_y = fd.y_offset;
        m_prev_w = fd.width;
        m_prev_h = fd.height;
        return true;
    }

    std::array<uint8_t, 13> m_ihdr{};
    uint32_t m_width{0};
    uint32_t m_height{0};
    std::vector<uint8_t> m_bytes;
    std::span<const uint8_t> m_view;
    std::vector<RawChunkRef> m_shared_chunks;
    std::vector<ApngFrameDesc> m_frames;
    std::vector<uint8_t> m_synth_png;
    std::vector<uint8_t> m_prev_canvas;

    size_t m_cur_frame{0};
    bool m_has_decoded{false};
    uint8_t m_prev_dispose{0};
    uint32_t m_prev_x{0}, m_prev_y{0}, m_prev_w{0}, m_prev_h{0};
};

class ApngCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-APNG"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Apng;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions& opt, DecodedImage& out) const override {
        auto stream = std::make_shared<ApngStreamDecoder>();
        if (!stream->init(bytes, opt.first_frame_only, out.error_message)) {
            return false;
        }

        std::vector<uint8_t> canvas;
        if (!stream->seek_frame(0u, canvas)) {
            out.error_message = "APNG 首帧解码失败";
            return false;
        }

        out.original_width = stream->width();
        out.original_height = stream->height();
        out.buffer = ktui::ImageBuffer::from_rgba8(out.original_width, out.original_height, std::move(canvas));
        if (!out.buffer || !out.buffer->valid()) {
            out.error_message = "APNG 图像缓冲区创建失败";
            return false;
        }

        if (!opt.first_frame_only && stream->frame_count() > 1u) {
            out.anim_stream = std::move(stream);
        }
        return true;
    }
};

} // namespace

bool is_apng_stream(std::span<const uint8_t> bytes) noexcept {
    if (bytes.size() < 33 || std::memcmp(bytes.data(), kPngSig, 8) != 0) return false;
    size_t pos = 8;
    while (pos + 12 <= bytes.size()) {
        const uint32_t len = rd32be(bytes.data() + pos);
        const uint8_t* type = bytes.data() + pos + 4;
        const size_t data_off = pos + 8;
        if (static_cast<uint64_t>(data_off) + len + 4 > bytes.size()) break;
        if (std::memcmp(type, "IDAT", 4) == 0 || std::memcmp(type, "IEND", 4) == 0) {
            return false;
        }
        if (std::memcmp(type, "acTL", 4) == 0 && len == 8) {
            const uint32_t num_frames = rd32be(bytes.data() + data_off);
            return num_frames > 1;
        }
        pos = data_off + len + 4;
    }
    return false;
}

std::unique_ptr<IImageCodec> create_apng_codec() {
    return std::make_unique<ApngCodec>();
}

} // namespace kphoto
