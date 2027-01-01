#include "gif_codec.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace kphoto {

namespace {

inline uint16_t rd16le(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

inline uint32_t pack_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept {
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(a) << 24);
}

void build_palette_u32(const uint8_t* rgb, size_t count, std::array<uint32_t, 256>& out) noexcept {
    const size_t n = std::min<size_t>(count, 256u);
    for (size_t i = 0; i < n; ++i) {
        out[i] = pack_rgba(rgb[i * 3u + 0u], rgb[i * 3u + 1u], rgb[i * 3u + 2u], 255u);
    }
    for (size_t i = n; i < 256u; ++i) {
        out[i] = 0xFF000000u;
    }
}

void skip_sub_blocks(std::span<const uint8_t> bytes, size_t& pos) noexcept {
    while (pos < bytes.size()) {
        const uint8_t sz = bytes[pos++];
        if (sz == 0) break;
        if (pos + sz > bytes.size()) {
            pos = bytes.size();
            break;
        }
        pos += sz;
    }
}

struct GifSubBlockBitReader {
    const uint8_t* data{nullptr};
    size_t size{0};
    size_t pos{0};
    const uint8_t* blk_ptr{nullptr};
    size_t blk_rem{0};
    uint32_t bit_buf{0};
    int bit_cnt{0};
    bool eof{false};

    inline bool refill_byte() noexcept {
        if (blk_rem == 0) {
            if (pos >= size) {
                eof = true;
                return false;
            }
            const uint8_t sz = data[pos++];
            if (sz == 0) {
                eof = true;
                return false;
            }
            if (pos + sz > size) {
                blk_ptr = data + pos;
                blk_rem = size - pos;
                pos = size;
            } else {
                blk_ptr = data + pos;
                blk_rem = sz;
                pos += sz;
            }
        }
        bit_buf |= static_cast<uint32_t>(*blk_ptr++) << bit_cnt;
        bit_cnt += 8;
        --blk_rem;
        return true;
    }

    inline int read_code(int code_size) noexcept {
        while (bit_cnt < code_size) {
            if (!refill_byte()) return -1;
        }
        const int code = static_cast<int>(bit_buf & ((1u << code_size) - 1u));
        bit_buf >>= code_size;
        bit_cnt -= code_size;
        return code;
    }

    void finish_sub_blocks() noexcept {
        if (eof) return;
        // Current block bytes were already accounted for in `pos`
        while (pos < size) {
            const uint8_t sz = data[pos++];
            if (sz == 0) break;
            if (pos + sz > size) {
                pos = size;
                break;
            }
            pos += sz;
        }
        eof = true;
    }
};

// Decode LZW stream directly into indexed pixel buffer (fw * fh bytes)
bool decode_gif_lzw(std::span<const uint8_t> bytes,
                    size_t& pos,
                    uint8_t min_code_size,
                    uint8_t* dst_indices,
                    size_t dst_count) noexcept {
    if (min_code_size < 2 || min_code_size > 11) return false;

    const int clear_code = 1 << min_code_size;
    const int eoi_code = clear_code + 1;

    uint16_t prefix[4096];
    uint8_t suffix[4096];
    uint8_t stack[4096];

    for (int i = 0; i < clear_code; ++i) {
        prefix[i] = 0;
        suffix[i] = static_cast<uint8_t>(i);
    }

    int code_size = min_code_size + 1;
    int next_code = eoi_code + 1;
    int code_limit = 1 << code_size;
    int prev_code = -1;
    uint8_t first_char = 0;

    GifSubBlockBitReader br{bytes.data(), bytes.size(), pos};
    size_t out_pos = 0;

    while (out_pos < dst_count) {
        const int code = br.read_code(code_size);
        if (code < 0 || code == eoi_code) break;

        if (code == clear_code) {
            code_size = min_code_size + 1;
            next_code = eoi_code + 1;
            code_limit = 1 << code_size;
            prev_code = -1;
            continue;
        }

        int cur = code;
        int sp = 0;

        if (cur >= next_code) {
            if (cur > next_code || prev_code < 0) break;
            stack[sp++] = first_char;
            cur = prev_code;
        }

        while (cur >= clear_code && sp < 4095) {
            stack[sp++] = suffix[cur];
            cur = prefix[cur];
        }
        first_char = static_cast<uint8_t>(cur);
        stack[sp++] = first_char;

        if (prev_code >= 0 && next_code < 4096) {
            prefix[next_code] = static_cast<uint16_t>(prev_code);
            suffix[next_code] = first_char;
            ++next_code;
            if (next_code == code_limit && code_size < 12) {
                ++code_size;
                code_limit = 1 << code_size;
            }
        }
        prev_code = code;

        const size_t avail = dst_count - out_pos;
        const int to_write = (static_cast<size_t>(sp) < avail) ? sp : static_cast<int>(avail);
        for (int i = 0; i < to_write; ++i) {
            dst_indices[out_pos++] = stack[--sp];
        }
    }

    br.finish_sub_blocks();
    pos = br.pos;
    return out_pos > 0;
}

class GifCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-GIF"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Gif;
    }

    bool decode(std::span<const uint8_t> bytes,
                ImageFormat,
                const DecodeOptions& opt,
                DecodedImage& out) const override {
        if (bytes.size() < 14 ||
            (std::memcmp(bytes.data(), "GIF87a", 6) != 0 &&
             std::memcmp(bytes.data(), "GIF89a", 6) != 0)) {
            out.error_message = "无效的 GIF 文件头";
            return false;
        }

        const uint32_t canvas_w = rd16le(bytes.data() + 6);
        const uint32_t canvas_h = rd16le(bytes.data() + 8);
        if (canvas_w == 0 || canvas_h == 0 ||
            static_cast<uint64_t>(canvas_w) * canvas_h > 32ULL * 1024ULL * 1024ULL) {
            out.error_message = "GIF 尺寸无效";
            return false;
        }

        const uint8_t gct_flags = bytes[10];
        const bool has_gct = (gct_flags & 0x80u) != 0;
        const size_t gct_count = has_gct ? (1u << ((gct_flags & 0x07u) + 1u)) : 0u;
        size_t pos = 13u;

        std::array<uint32_t, 256> gct{};
        gct.fill(0xFF000000u);
        if (has_gct) {
            if (pos + gct_count * 3u > bytes.size()) {
                out.error_message = "GIF 全局调色板数据截断";
                return false;
            }
            build_palette_u32(bytes.data() + pos, gct_count, gct);
            pos += gct_count * 3u;
        }

        const size_t canvas_px = static_cast<size_t>(canvas_w) * canvas_h;
        const size_t frame_bytes = canvas_px * 4u;
        // Safety cap at 128 MB for animated GIFs
        const size_t max_frames = opt.first_frame_only
            ? 1u
            : std::max<size_t>(1u, (128ULL * 1024ULL * 1024ULL) / std::max<size_t>(1u, frame_bytes));

        std::vector<uint32_t> canvas(canvas_px, 0u);
        std::vector<uint32_t> prev_canvas;
        std::vector<uint8_t> idx_buf;
        std::vector<ktui::ImageFrame> frames;

        // Graphic Control Extension state for the upcoming frame
        uint8_t gce_disposal = 0;
        bool gce_has_trans = false;
        uint8_t gce_trans_idx = 0;
        uint32_t gce_delay_ms = 100u;

        // Previous frame's disposal info (applied before rendering next frame)
        uint8_t prev_disposal = 0;
        uint32_t prev_x = 0, prev_y = 0, prev_w = 0, prev_h = 0;

        auto cancelled = [&opt]() noexcept -> bool {
            return opt.cancel_token &&
                   opt.cancel_token->load(std::memory_order_relaxed) != opt.cancel_expected;
        };

        while (pos < bytes.size() && frames.size() < max_frames) {
            if (cancelled()) return false;

            const uint8_t intro = bytes[pos++];
            if (intro == 0x3Bu) {
                break; // GIF trailer
            }
            if (intro == 0x21u) {
                if (pos >= bytes.size()) break;
                const uint8_t label = bytes[pos++];
                if (label == 0xF9u && pos + 5u <= bytes.size() && bytes[pos] == 4u) {
                    const uint8_t packed = bytes[pos + 1u];
                    gce_disposal = (packed >> 2u) & 0x07u;
                    gce_has_trans = (packed & 0x01u) != 0;
                    const uint16_t delay_cs = rd16le(bytes.data() + pos + 2u);
                    gce_delay_ms = (delay_cs <= 1u) ? 100u : static_cast<uint32_t>(delay_cs) * 10u;
                    gce_trans_idx = bytes[pos + 4u];
                    pos += 5u;
                    skip_sub_blocks(bytes, pos);
                } else {
                    skip_sub_blocks(bytes, pos);
                }
                continue;
            }
            if (intro != 0x2Cu) {
                continue;
            }
            if (pos + 10u > bytes.size()) break;

            const uint32_t fx = rd16le(bytes.data() + pos + 0u);
            const uint32_t fy = rd16le(bytes.data() + pos + 2u);
            const uint32_t fw = rd16le(bytes.data() + pos + 4u);
            const uint32_t fh = rd16le(bytes.data() + pos + 6u);
            const uint8_t lct_flags = bytes[pos + 8u];
            pos += 9u;

            const bool has_lct = (lct_flags & 0x80u) != 0;
            const bool interlaced = (lct_flags & 0x40u) != 0;
            const size_t lct_count = has_lct ? (1u << ((lct_flags & 0x07u) + 1u)) : 0u;

            std::array<uint32_t, 256> lct{};
            const std::array<uint32_t, 256>* pal = &gct;
            if (has_lct) {
                if (pos + lct_count * 3u > bytes.size()) break;
                build_palette_u32(bytes.data() + pos, lct_count, lct);
                pos += lct_count * 3u;
                pal = &lct;
            }

            if (pos >= bytes.size()) break;
            const uint8_t min_code_size = bytes[pos++];

            if (fw == 0 || fh == 0 || static_cast<uint64_t>(fw) * fh > 32ULL * 1024ULL * 1024ULL) {
                skip_sub_blocks(bytes, pos);
                continue;
            }

            // Apply previous frame's disposal before drawing current frame
            if (!frames.empty()) {
                if (prev_disposal == 2u) {
                    const uint32_t y_end = std::min(canvas_h, prev_y + prev_h);
                    const uint32_t x_end = std::min(canvas_w, prev_x + prev_w);
                    if (x_end > prev_x) {
                        const size_t row_bytes = static_cast<size_t>(x_end - prev_x) * sizeof(uint32_t);
                        for (uint32_t y = prev_y; y < y_end; ++y) {
                            std::memset(canvas.data() + static_cast<size_t>(y) * canvas_w + prev_x, 0, row_bytes);
                        }
                    }
                } else if (prev_disposal == 3u && prev_canvas.size() == canvas.size()) {
                    std::memcpy(canvas.data(), prev_canvas.data(), frame_bytes);
                }
            }

            if (gce_disposal == 3u) {
                prev_canvas = canvas;
            }

            const size_t sub_px = static_cast<size_t>(fw) * fh;
            idx_buf.resize(sub_px);
            if (!decode_gif_lzw(bytes, pos, min_code_size, idx_buf.data(), sub_px)) {
                break;
            }

            // Blit decoded indexed sub-rect onto RGBA32 canvas using direct palette lookup
            const uint32_t* pal_ptr = pal->data();
            const uint32_t copy_w = (fx < canvas_w) ? std::min(fw, canvas_w - fx) : 0u;

            auto blit_row = [&](uint32_t src_row, uint32_t dst_y) noexcept {
                if (dst_y >= canvas_h || copy_w == 0u) return;
                const uint8_t* s = idx_buf.data() + static_cast<size_t>(src_row) * fw;
                uint32_t* d = canvas.data() + static_cast<size_t>(dst_y) * canvas_w + fx;
                if (gce_has_trans) {
                    const uint8_t tidx = gce_trans_idx;
                    for (uint32_t x = 0; x < copy_w; ++x) {
                        const uint8_t idx = s[x];
                        if (idx != tidx) d[x] = pal_ptr[idx];
                    }
                } else {
                    for (uint32_t x = 0; x < copy_w; ++x) {
                        d[x] = pal_ptr[s[x]];
                    }
                }
            };

            if (!interlaced) {
                const uint32_t copy_h = (fy < canvas_h) ? std::min(fh, canvas_h - fy) : 0u;
                for (uint32_t y = 0; y < copy_h; ++y) {
                    blit_row(y, fy + y);
                }
            } else {
                static constexpr uint32_t kStart[4] = {0u, 4u, 2u, 1u};
                static constexpr uint32_t kStep[4] = {8u, 8u, 4u, 2u};
                uint32_t src_row = 0;
                for (int pass = 0; pass < 4 && src_row < fh; ++pass) {
                    for (uint32_t y = kStart[pass]; y < fh && src_row < fh; y += kStep[pass], ++src_row) {
                        blit_row(src_row, fy + y);
                    }
                }
            }

            ktui::ImageFrame fr{};
            fr.delay_ms = gce_delay_ms;
            fr.pixels.resize(frame_bytes);
            std::memcpy(fr.pixels.data(), canvas.data(), frame_bytes);
            frames.push_back(std::move(fr));

            prev_disposal = gce_disposal;
            prev_x = fx;
            prev_y = fy;
            prev_w = fw;
            prev_h = fh;

            // Reset GCE for next frame
            gce_disposal = 0;
            gce_has_trans = false;
            gce_trans_idx = 0;
            gce_delay_ms = 100u;
        }

        if (frames.empty()) {
            out.error_message = "GIF 不含有效图像帧";
            return false;
        }

        out.original_width = canvas_w;
        out.original_height = canvas_h;
        if (frames.size() == 1u) {
            out.buffer = ktui::ImageBuffer::from_rgba8(canvas_w, canvas_h, std::move(frames[0].pixels));
        } else {
            out.buffer = ktui::ImageBuffer::from_frames(canvas_w, canvas_h, std::move(frames));
        }
        return out.buffer && out.buffer->valid();
    }
};

} // namespace

std::unique_ptr<IImageCodec> create_gif_codec() {
    return std::make_unique<GifCodec>();
}

} // namespace kphoto
