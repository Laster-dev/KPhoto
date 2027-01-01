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

struct ApngFrameDesc {
    uint32_t width{0};
    uint32_t height{0};
    uint32_t x_offset{0};
    uint32_t y_offset{0};
    uint16_t delay_num{0};
    uint16_t delay_den{100};
    uint8_t dispose_op{0}; // 0=NONE, 1=BACKGROUND, 2=PREVIOUS
    uint8_t blend_op{0};   // 0=SOURCE, 1=OVER
    std::vector<std::span<const uint8_t>> idat_slices;
};

constexpr uint8_t kDisposeNone = 0;
constexpr uint8_t kDisposeBackground = 1;
constexpr uint8_t kDisposePrevious = 2;
constexpr uint8_t kBlendSource = 0;
constexpr uint8_t kBlendOver = 1;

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
        // APNG_BLEND_OP_OVER (Porter-Duff Source Over on unpremultiplied RGBA8)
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

class ApngCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-APNG"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Apng;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions&, DecodedImage& out) const override {
        if (bytes.size() < 33 || std::memcmp(bytes.data(), kPngSig, 8) != 0) {
            out.error_message = "无效的 APNG 文件头";
            return false;
        }

        std::array<uint8_t, 13> ihdr{};
        bool has_ihdr = false;
        bool has_actl = false;
        uint32_t canvas_w = 0;
        uint32_t canvas_h = 0;

        struct RawChunk {
            char type[4];
            std::span<const uint8_t> data;
        };
        std::vector<RawChunk> shared_chunks; // PLTE, tRNS
        std::vector<ApngFrameDesc> frame_descs;

        bool seen_idat = false;
        bool fctl_before_idat = false;

        size_t pos = 8;
        while (pos + 12 <= bytes.size()) {
            const uint32_t len = rd32be(bytes.data() + pos);
            const char* type = reinterpret_cast<const char*>(bytes.data() + pos + 4);
            const size_t data_off = pos + 8;
            if (static_cast<uint64_t>(data_off) + len + 4 > bytes.size()) break;
            std::span<const uint8_t> payload(bytes.data() + data_off, len);

            if (std::memcmp(type, "IHDR", 4) == 0 && len == 13) {
                std::memcpy(ihdr.data(), payload.data(), 13);
                canvas_w = rd32be(ihdr.data());
                canvas_h = rd32be(ihdr.data() + 4);
                has_ihdr = true;
            } else if (std::memcmp(type, "PLTE", 4) == 0 || std::memcmp(type, "tRNS", 4) == 0) {
                RawChunk rc{};
                std::memcpy(rc.type, type, 4);
                rc.data = payload;
                shared_chunks.push_back(rc);
            } else if (std::memcmp(type, "acTL", 4) == 0 && len == 8) {
                has_actl = true;
            } else if (std::memcmp(type, "fcTL", 4) == 0 && len == 26) {
                ApngFrameDesc fd{};
                fd.width = rd32be(payload.data() + 4);
                fd.height = rd32be(payload.data() + 8);
                fd.x_offset = rd32be(payload.data() + 12);
                fd.y_offset = rd32be(payload.data() + 16);
                fd.delay_num = rd16be(payload.data() + 20);
                fd.delay_den = rd16be(payload.data() + 22);
                if (fd.delay_den == 0) fd.delay_den = 100;
                fd.dispose_op = payload[24];
                fd.blend_op = payload[25];
                if (!seen_idat) fctl_before_idat = true;
                frame_descs.push_back(std::move(fd));
            } else if (std::memcmp(type, "IDAT", 4) == 0) {
                seen_idat = true;
                if (fctl_before_idat && !frame_descs.empty()) {
                    frame_descs.back().idat_slices.push_back(payload);
                }
            } else if (std::memcmp(type, "fdAT", 4) == 0 && len > 4) {
                if (!frame_descs.empty()) {
                    frame_descs.back().idat_slices.push_back(payload.subspan(4));
                }
            } else if (std::memcmp(type, "IEND", 4) == 0) {
                break;
            }

            pos = data_off + len + 4;
        }

        if (!has_ihdr || !has_actl || canvas_w == 0 || canvas_h == 0 ||
            static_cast<uint64_t>(canvas_w) * canvas_h > 64ULL * 1024ULL * 1024ULL) {
            out.error_message = "APNG 画布尺寸或头部无效";
            return false;
        }

        const size_t frame_bytes = static_cast<size_t>(canvas_w) * canvas_h * 4u;
        // Cap total animated memory at 96 MB (same safety limit as animated WebP)
        const size_t max_frames = std::max<size_t>(1, (96ULL * 1024ULL * 1024ULL) / std::max<size_t>(1, frame_bytes));

        std::vector<uint8_t> canvas(frame_bytes, 0);
        std::vector<uint8_t> prev_canvas;
        std::vector<ktui::ImageFrame> frames;
        frames.reserve(std::min(frame_descs.size(), max_frames));

        std::vector<uint8_t> synth_png;

        for (size_t i = 0; i < frame_descs.size() && frames.size() < max_frames; ++i) {
            const auto& fd = frame_descs[i];
            if (fd.idat_slices.empty() || fd.width == 0 || fd.height == 0 ||
                fd.x_offset + fd.width > canvas_w || fd.y_offset + fd.height > canvas_h) {
                continue;
            }

            // Synthesize a standalone PNG for this sub-frame
            synth_png.clear();
            synth_png.insert(synth_png.end(), std::begin(kPngSig), std::end(kPngSig));

            std::array<uint8_t, 13> frame_ihdr = ihdr;
            wr32be(frame_ihdr.data(), fd.width);
            wr32be(frame_ihdr.data() + 4, fd.height);
            append_png_chunk(synth_png, "IHDR", frame_ihdr.data(), frame_ihdr.size());

            for (const auto& sc : shared_chunks) {
                append_png_chunk(synth_png, sc.type, sc.data.data(), sc.data.size());
            }
            for (const auto& sl : fd.idat_slices) {
                append_png_chunk(synth_png, "IDAT", sl.data(), sl.size());
            }
            append_png_chunk(synth_png, "IEND", nullptr, 0);

            auto sub = ktui::ImageBuffer::load_memory(synth_png.data(), synth_png.size(), 0);
            if (!sub || !sub->valid() || sub->width != fd.width || sub->height != fd.height) {
                continue;
            }

            // Per APNG spec: if frame 0 specifies DISPOSE_OP_PREVIOUS, treat it as DISPOSE_OP_BACKGROUND
            uint8_t eff_dispose = fd.dispose_op;
            if (frames.empty() && eff_dispose == kDisposePrevious) {
                eff_dispose = kDisposeBackground;
            }
            if (eff_dispose == kDisposePrevious) {
                prev_canvas = canvas;
            }

            composite_frame(canvas.data(), canvas_w, canvas_h, sub->pixels.data(), fd);

            ktui::ImageFrame out_fr{};
            out_fr.pixels = canvas;
            const double ms = (fd.delay_num == 0)
                ? 16.0
                : (static_cast<double>(fd.delay_num) * 1000.0 / static_cast<double>(fd.delay_den));
            out_fr.delay_ms = static_cast<uint32_t>(std::max(16.0, std::round(ms)));
            frames.push_back(std::move(out_fr));

            // Apply post-frame disposal for the next frame
            if (eff_dispose == kDisposeBackground) {
                clear_canvas_rect(canvas.data(), canvas_w, canvas_h, fd.x_offset, fd.y_offset, fd.width, fd.height);
            } else if (eff_dispose == kDisposePrevious && prev_canvas.size() == canvas.size()) {
                canvas = prev_canvas;
            }
        }

        if (frames.empty()) {
            out.error_message = "APNG 未包含有效动画帧";
            return false;
        }

        out.original_width = canvas_w;
        out.original_height = canvas_h;
        if (frames.size() == 1) {
            out.buffer = ktui::ImageBuffer::from_rgba8(canvas_w, canvas_h, std::move(frames[0].pixels));
        } else {
            out.buffer = ktui::ImageBuffer::from_frames(canvas_w, canvas_h, std::move(frames));
        }
        return out.buffer && out.buffer->valid();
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
