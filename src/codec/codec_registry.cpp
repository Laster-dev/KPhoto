#include "codec_registry.hpp"
#include "apng_codec.hpp"
#include "classic_codecs.hpp"
#include "exif_parser.hpp"
#include "gif_codec.hpp"
#include "heif_avif_codec.hpp"
#include "icc_profile.hpp"
#include "jpeg_turbo_codec.hpp"
#include "texture_codecs.hpp"
#include "tiff_codec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(KPHOTO_HAS_WEBP)
#include <webp/decode.h>
#include <webp/demux.h>
#endif

#if defined(KPHOTO_HAS_ZLIB)
#include <zlib.h>
#endif

#if defined(_WIN32)
#include <Windows.h>
#endif

namespace kphoto {

namespace {

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        if (c >= 'A' && c <= 'Z') out.push_back(static_cast<char>(c - 'A' + 'a'));
        else out.push_back(c);
    }
    return out;
}

std::string extract_filename(std::string_view path) {
    const size_t pos = path.find_last_of("\\/");
    return (pos == std::string_view::npos) ? std::string(path) : std::string(path.substr(pos + 1));
}

std::string extract_ext_lower(std::string_view path) {
    const size_t slash = path.find_last_of("\\/");
    const size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos) return {};
    if (slash != std::string_view::npos && dot < slash) return {};
    return to_lower_ascii(path.substr(dot + 1));
}

bool is_raw_extension(std::string_view ext) noexcept {
    return ext == "cr2" || ext == "cr3" || ext == "nef" || ext == "arw" ||
           ext == "dng" || ext == "orf" || ext == "rw2" || ext == "pef" ||
           ext == "srw" || ext == "raf";
}

uint16_t rd16le(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t rd32le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint32_t rd32be(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

void transform_rgba_pixels(const uint8_t* src, uint32_t sw, uint32_t sh,
                           std::vector<uint8_t>& dst, uint32_t& dw, uint32_t& dh,
                           uint16_t orientation) {
    const bool swap_wh = (orientation >= 5 && orientation <= 8);
    dw = swap_wh ? sh : sw;
    dh = swap_wh ? sw : sh;
    dst.resize(static_cast<size_t>(dw) * dh * 4u);

    for (uint32_t y = 0; y < sh; ++y) {
        for (uint32_t x = 0; x < sw; ++x) {
            uint32_t dx = x;
            uint32_t dy = y;
            switch (orientation) {
                case 2: dx = sw - 1 - x; dy = y; break;
                case 3: dx = sw - 1 - x; dy = sh - 1 - y; break;
                case 4: dx = x; dy = sh - 1 - y; break;
                case 5: dx = y; dy = x; break;
                case 6: dx = sh - 1 - y; dy = x; break;
                case 7: dx = sh - 1 - y; dy = sw - 1 - x; break;
                case 8: dx = y; dy = sw - 1 - x; break;
                default: break;
            }
            const size_t si = (static_cast<size_t>(y) * sw + x) * 4u;
            const size_t di = (static_cast<size_t>(dy) * dw + dx) * 4u;
            dst[di + 0] = src[si + 0];
            dst[di + 1] = src[si + 1];
            dst[di + 2] = src[si + 2];
            dst[di + 3] = src[si + 3];
        }
    }
}

// ==================== 1. WebP Codec (Static + Single-Canvas Streaming Animated via libwebp) ====================
#if defined(KPHOTO_HAS_WEBP)
class WebpStreamDecoder final : public IAnimatedStream {
public:
    ~WebpStreamDecoder() override {
        if (m_dec) WebPAnimDecoderDelete(m_dec);
    }

    bool init(std::span<const uint8_t> bytes, std::vector<uint8_t>& first_frame_rgba, std::string& err) {
        m_bytes.assign(bytes.begin(), bytes.end());
        m_wp_data.bytes = m_bytes.data();
        m_wp_data.size = m_bytes.size();

        WebPAnimDecoderOptions dec_opts{};
        WebPAnimDecoderOptionsInit(&dec_opts);
        dec_opts.color_mode = MODE_RGBA;
        dec_opts.use_threads = 1;

        m_dec = WebPAnimDecoderNew(&m_wp_data, &dec_opts);
        if (!m_dec) {
            err = "无法创建 WebP 动图解码器";
            return false;
        }
        if (!WebPAnimDecoderGetInfo(m_dec, &m_info) || m_info.canvas_width == 0 || m_info.canvas_height == 0 ||
            m_info.frame_count == 0) {
            err = "无法读取 WebP 动图信息";
            return false;
        }

        const size_t frame_bytes = static_cast<size_t>(m_info.canvas_width) * m_info.canvas_height * 4u;
        uint8_t* rgba = nullptr;
        int ts = 0;
        if (!WebPAnimDecoderGetNext(m_dec, &rgba, &ts) || !rgba) {
            err = "WebP 动图首帧解码失败";
            return false;
        }
        first_frame_rgba.assign(rgba, rgba + frame_bytes);
        m_prev_ts = ts;
        m_cur_delay_ms = static_cast<uint32_t>(ts > 16 ? ts : 100);
        m_cur_frame = 0;
        return true;
    }

    [[nodiscard]] uint32_t width() const noexcept { return m_info.canvas_width; }
    [[nodiscard]] uint32_t height() const noexcept { return m_info.canvas_height; }
    [[nodiscard]] size_t frame_count() const noexcept override { return m_info.frame_count; }
    [[nodiscard]] size_t current_frame() const noexcept override { return m_cur_frame; }
    [[nodiscard]] uint32_t current_delay_ms() const noexcept override { return m_cur_delay_ms; }

    bool seek_frame(size_t target_frame, std::vector<uint8_t>& dst_pixels) override {
        if (!m_dec || m_info.frame_count == 0) return false;
        target_frame %= m_info.frame_count;
        const size_t frame_bytes = static_cast<size_t>(m_info.canvas_width) * m_info.canvas_height * 4u;

        if (target_frame == m_cur_frame) return true;

        if (target_frame < m_cur_frame || !WebPAnimDecoderHasMoreFrames(m_dec)) {
            WebPAnimDecoderReset(m_dec);
            m_prev_ts = 0;
            uint8_t* rgba = nullptr;
            int ts = 0;
            for (size_t i = 0; i <= target_frame; ++i) {
                if (!WebPAnimDecoderGetNext(m_dec, &rgba, &ts) || !rgba) return false;
                const int dt = ts - m_prev_ts;
                m_cur_delay_ms = static_cast<uint32_t>(dt > 16 ? dt : 100);
                m_prev_ts = ts;
            }
            dst_pixels.assign(rgba, rgba + frame_bytes);
            m_cur_frame = target_frame;
            return true;
        }

        uint8_t* rgba = nullptr;
        int ts = 0;
        for (size_t i = m_cur_frame + 1u; i <= target_frame; ++i) {
            if (!WebPAnimDecoderGetNext(m_dec, &rgba, &ts) || !rgba) return false;
            const int dt = ts - m_prev_ts;
            m_cur_delay_ms = static_cast<uint32_t>(dt > 16 ? dt : 100);
            m_prev_ts = ts;
        }
        dst_pixels.assign(rgba, rgba + frame_bytes);
        m_cur_frame = target_frame;
        return true;
    }

private:
    std::vector<uint8_t> m_bytes;
    WebPData m_wp_data{};
    WebPAnimDecoder* m_dec{nullptr};
    WebPAnimInfo m_info{};
    size_t m_cur_frame{0};
    int m_prev_ts{0};
    uint32_t m_cur_delay_ms{100};
};

class WebpCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "libwebp"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::WebP;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions& opt, DecodedImage& out) const override {
        WebPBitstreamFeatures feat{};
        if (WebPGetFeatures(bytes.data(), bytes.size(), &feat) != VP8_STATUS_OK) {
            out.error_message = "无效的 WebP 文件头";
            return false;
        }
        out.original_width = static_cast<uint32_t>(feat.width);
        out.original_height = static_cast<uint32_t>(feat.height);
        out.has_alpha = (feat.has_alpha != 0);

        if (feat.has_animation) {
            auto stream = std::make_shared<WebpStreamDecoder>();
            std::vector<uint8_t> first_rgba;
            if (!stream->init(bytes, first_rgba, out.error_message)) {
                return false;
            }
            out.original_width = stream->width();
            out.original_height = stream->height();
            out.buffer = ktui::ImageBuffer::from_rgba8(out.original_width, out.original_height, std::move(first_rgba));
            if (!out.buffer || !out.buffer->valid()) {
                out.error_message = "WebP 动图缓冲区创建失败";
                return false;
            }
            if (!opt.first_frame_only && stream->frame_count() > 1u) {
                out.anim_stream = std::move(stream);
            }
            return true;
        }

        int w = 0, h = 0;
        uint8_t* rgba = WebPDecodeRGBA(bytes.data(), bytes.size(), &w, &h);
        if (!rgba || w <= 0 || h <= 0) {
            if (rgba) WebPFree(rgba);
            out.error_message = "WebP 静态解码失败";
            return false;
        }
        out.original_width = static_cast<uint32_t>(w);
        out.original_height = static_cast<uint32_t>(h);
        out.buffer = ktui::ImageBuffer::from_rgba8(out.original_width, out.original_height, rgba);
        WebPFree(rgba);
        return out.buffer && out.buffer->valid();
    }
};
#endif

// ==================== 2. QOI Codec (Zero-Dependency Pure C++20) ====================
class QoiCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-QOI"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Qoi;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions& opt, DecodedImage& out) const override {
        if (bytes.size() < 22 || std::memcmp(bytes.data(), "qoif", 4) != 0) {
            out.error_message = "无效的 QOI 文件头";
            return false;
        }
        const uint32_t w = rd32be(bytes.data() + 4);
        const uint32_t h = rd32be(bytes.data() + 8);
        const uint8_t channels = bytes[12];
        if (w == 0 || h == 0 || (channels != 3 && channels != 4) ||
            static_cast<uint64_t>(w) * h > 64ULL * 1024 * 1024) {
            out.error_message = "QOI 尺寸或通道数无效";
            return false;
        }

        const size_t total_px = static_cast<size_t>(w) * h;
        std::vector<uint8_t> pixels(total_px * 4u);
        std::array<uint8_t, 64 * 4> index{};
        uint8_t r = 0, g = 0, b = 0, a = 255;
        int run = 0;
        size_t p = 14;
        const size_t chunks_end = bytes.size() - 8;

        for (size_t i = 0; i < total_px; ++i) {
            if (run > 0) {
                --run;
            } else if (p < chunks_end) {
                const uint8_t b1 = bytes[p++];
                if (b1 == 0xFE) { // QOI_OP_RGB
                    if (p + 3 > bytes.size()) break;
                    r = bytes[p++];
                    g = bytes[p++];
                    b = bytes[p++];
                } else if (b1 == 0xFF) { // QOI_OP_RGBA
                    if (p + 4 > bytes.size()) break;
                    r = bytes[p++];
                    g = bytes[p++];
                    b = bytes[p++];
                    a = bytes[p++];
                } else if ((b1 & 0xC0) == 0x00) { // QOI_OP_INDEX
                    const size_t idx = static_cast<size_t>(b1) * 4u;
                    r = index[idx + 0];
                    g = index[idx + 1];
                    b = index[idx + 2];
                    a = index[idx + 3];
                } else if ((b1 & 0xC0) == 0x40) { // QOI_OP_DIFF
                    r = static_cast<uint8_t>(r + ((b1 >> 4) & 0x03) - 2);
                    g = static_cast<uint8_t>(g + ((b1 >> 2) & 0x03) - 2);
                    b = static_cast<uint8_t>(b + (b1 & 0x03) - 2);
                } else if ((b1 & 0xC0) == 0x80) { // QOI_OP_LUMA
                    if (p >= bytes.size()) break;
                    const uint8_t b2 = bytes[p++];
                    const int vg = (b1 & 0x3F) - 32;
                    r = static_cast<uint8_t>(r + vg - 8 + ((b2 >> 4) & 0x0F));
                    g = static_cast<uint8_t>(g + vg);
                    b = static_cast<uint8_t>(b + vg - 8 + (b2 & 0x0F));
                } else if ((b1 & 0xC0) == 0xC0) { // QOI_OP_RUN
                    run = b1 & 0x3F;
                }
                const size_t hash_idx = static_cast<size_t>((r * 3 + g * 5 + b * 7 + a * 11) & 63) * 4u;
                index[hash_idx + 0] = r;
                index[hash_idx + 1] = g;
                index[hash_idx + 2] = b;
                index[hash_idx + 3] = a;
            }
            const size_t di = i * 4u;
            pixels[di + 0] = r;
            pixels[di + 1] = g;
            pixels[di + 2] = b;
            pixels[di + 3] = a;
        }

        out.original_width = w;
        out.original_height = h;
        out.buffer = ktui::ImageBuffer::from_rgba8(w, h, std::move(pixels));
        return out.buffer && out.buffer->valid();
    }
};

// ==================== 3. ICO / CUR Codec (Picks Highest-Resolution Frame) ====================
class IcoCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-ICO"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Ico || fmt == ImageFormat::Cur;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions& opt, DecodedImage& out) const override {
        if (bytes.size() < 22) {
            out.error_message = "ICO 文件过短";
            return false;
        }
        const uint16_t count = rd16le(bytes.data() + 4);
        if (count == 0 || static_cast<size_t>(6 + count * 16) > bytes.size()) {
            out.error_message = "ICO 目录表无效";
            return false;
        }

        // Pick entry with largest resolution (prefer 32bpp / PNG)
        int best_idx = -1;
        uint64_t best_score = 0;
        for (uint16_t i = 0; i < count; ++i) {
            const uint8_t* ent = bytes.data() + 6 + static_cast<size_t>(i) * 16;
            const uint32_t w = ent[0] == 0 ? 256u : ent[0];
            const uint32_t h = ent[1] == 0 ? 256u : ent[1];
            const uint16_t bpp = rd16le(ent + 6);
            const uint32_t sz = rd32le(ent + 8);
            const uint32_t off = rd32le(ent + 12);
            if (off + sz > bytes.size() || sz < 16) continue;
            const uint64_t score = static_cast<uint64_t>(w) * h * 64ULL + bpp;
            if (score > best_score) {
                best_score = score;
                best_idx = i;
            }
        }
        if (best_idx < 0) {
            out.error_message = "ICO 中未找到有效图像帧";
            return false;
        }

        const uint8_t* ent = bytes.data() + 6 + static_cast<size_t>(best_idx) * 16;
        const uint32_t sz = rd32le(ent + 8);
        const uint32_t off = rd32le(ent + 12);
        const uint8_t* frame = bytes.data() + off;

        // PNG-encoded ICO entry
        static constexpr uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        if (sz >= 8 && std::memcmp(frame, kPngSig, 8) == 0) {
            out.buffer = ktui::ImageBuffer::load_memory(frame, sz, opt.max_dimension);
            if (out.buffer && out.buffer->valid()) {
                out.original_width = out.buffer->width;
                out.original_height = out.buffer->height;
                return true;
            }
            out.error_message = "ICO 内嵌 PNG 解码失败";
            return false;
        }

        // DIB (BITMAPINFOHEADER) ICO entry (32bpp / 24bpp)
        if (sz < 40) {
            out.error_message = "ICO DIB 头无效";
            return false;
        }
        const uint32_t hdr_sz = rd32le(frame);
        const int32_t w = static_cast<int32_t>(rd32le(frame + 4));
        const int32_t h_full = static_cast<int32_t>(rd32le(frame + 8));
        const uint16_t bpp = rd16le(frame + 14);
        const uint32_t compression = rd32le(frame + 16);
        const int32_t h = std::abs(h_full) / 2;
        if (w <= 0 || h <= 0 || compression != 0 || (bpp != 32 && bpp != 24)) {
            out.error_message = "暂不支持该位深的旧式 ICO DIB";
            return false;
        }
        const size_t row_bytes = ((static_cast<size_t>(w) * bpp + 31u) / 32u) * 4u;
        if (hdr_sz + row_bytes * static_cast<size_t>(h) > sz) {
            out.error_message = "ICO DIB 像素数据截断";
            return false;
        }

        std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u);
        const uint8_t* src_base = frame + hdr_sz;
        const bool bottom_up = (h_full > 0);
        for (int32_t y = 0; y < h; ++y) {
            const int32_t sy = bottom_up ? (h - 1 - y) : y;
            const uint8_t* srow = src_base + static_cast<size_t>(sy) * row_bytes;
            for (int32_t x = 0; x < w; ++x) {
                const size_t di = (static_cast<size_t>(y) * w + x) * 4u;
                if (bpp == 32) {
                    rgba[di + 0] = srow[x * 4 + 2];
                    rgba[di + 1] = srow[x * 4 + 1];
                    rgba[di + 2] = srow[x * 4 + 0];
                    rgba[di + 3] = srow[x * 4 + 3];
                } else {
                    rgba[di + 0] = srow[x * 3 + 2];
                    rgba[di + 1] = srow[x * 3 + 1];
                    rgba[di + 2] = srow[x * 3 + 0];
                    rgba[di + 3] = 255;
                }
            }
        }
        out.original_width = static_cast<uint32_t>(w);
        out.original_height = static_cast<uint32_t>(h);
        out.buffer = ktui::ImageBuffer::from_rgba8(out.original_width, out.original_height, std::move(rgba));
        return out.buffer && out.buffer->valid();
    }
};

// ==================== 4. SVG / SVGZ Codec (Infinite Vector Zoom via KerneTile SvgEngine) ====================
bool inflate_gzip_to_string(std::span<const uint8_t> gz, std::string& out) {
#if defined(KPHOTO_HAS_ZLIB)
    z_stream zs{};
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) return false;
    zs.next_in = const_cast<Bytef*>(gz.data());
    zs.avail_in = static_cast<uInt>(gz.size());

    out.clear();
    constexpr size_t kMaxSvgBytes = 16ULL * 1024ULL * 1024ULL;
    uint8_t chunk[16384];
    int ret = Z_OK;
    while (ret == Z_OK) {
        zs.next_out = chunk;
        zs.avail_out = sizeof(chunk);
        ret = ::inflate(&zs, Z_NO_FLUSH);
        const size_t have = sizeof(chunk) - zs.avail_out;
        if (out.size() + have > kMaxSvgBytes) {
            inflateEnd(&zs);
            out.clear();
            return false;
        }
        out.append(reinterpret_cast<const char*>(chunk), have);
    }
    inflateEnd(&zs);
    return (ret == Z_STREAM_END) && !out.empty();
#else
    (void)gz;
    (void)out;
    return false;
#endif
}

class SvgCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KerneTile-SVG"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Svg;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions&, DecodedImage& out) const override {
        std::string xml;
        if (bytes.size() >= 2 && bytes[0] == 0x1Fu && bytes[1] == 0x8Bu) {
            if (!inflate_gzip_to_string(bytes, xml)) {
                out.error_message = "SVGZ (gzip) 解压失败";
                return false;
            }
        } else {
            xml.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }
        if (xml.find("<svg") == std::string::npos && xml.find("<SVG") == std::string::npos) {
            out.error_message = "未找到有效的 SVG 根节点";
            return false;
        }
        float vw = 512.0f, vh = 512.0f;
        // Parse viewBox="minx miny w h" if present
        size_t vb = xml.find("viewBox");
        if (vb != std::string::npos) {
            size_t q1 = xml.find_first_of("\"'", vb);
            if (q1 != std::string::npos) {
                size_t q2 = xml.find(xml[q1], q1 + 1);
                if (q2 != std::string::npos) {
                    std::string sub = xml.substr(q1 + 1, q2 - q1 - 1);
                    float a = 0, b = 0, c = 0, d = 0;
                    if (std::sscanf(sub.c_str(), "%f %f %f %f", &a, &b, &c, &d) == 4 && c > 0.0f && d > 0.0f) {
                        vw = c;
                        vh = d;
                    }
                }
            }
        }
        out.is_svg = true;
        out.svg_xml = std::move(xml);
        out.original_width = static_cast<uint32_t>(std::max(1.0f, std::round(vw)));
        out.original_height = static_cast<uint32_t>(std::max(1.0f, std::round(vh)));
        return true;
    }
};

// ==================== 5. RAW Fast Preview Codec (CR2/NEF/ARW/DNG/ORF/RW2) ====================
class RawPreviewCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-RAW-Preview"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::RawPreview;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions& opt, DecodedImage& out) const override {
        std::vector<uint8_t> jpeg;
        if (!extract_raw_embedded_jpeg(bytes, jpeg)) {
            out.error_message = "该 RAW 文件中未找到内嵌 JPEG 预览流";
            return false;
        }
#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
        std::string turbo_err;
        if (decode_jpeg_turbo_memory(jpeg, opt.max_dimension, out.buffer, out.original_width, out.original_height, turbo_err)) {
            return true;
        }
#endif
        out.buffer = ktui::ImageBuffer::load_memory(jpeg.data(), jpeg.size(), opt.max_dimension);
        if (!out.buffer || !out.buffer->valid()) {
            out.error_message = "RAW 内嵌预览解码失败";
            return false;
        }
        out.original_width = out.buffer->width;
        out.original_height = out.buffer->height;
        return true;
    }
};

// ==================== 6. Core Raster Codec (JPEG/PNG/GIF/BMP/TGA/PSD/HDR/PNM via stb_image) ====================
class StbCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KerneTile-STB"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        switch (fmt) {
            case ImageFormat::Jpeg:
            case ImageFormat::Png:
            case ImageFormat::Gif:
            case ImageFormat::Bmp:
            case ImageFormat::Tga:
            case ImageFormat::Psd:
            case ImageFormat::Hdr:
            case ImageFormat::Pnm:
                return true;
            default:
                return false;
        }
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions& opt, DecodedImage& out) const override {
        out.buffer = ktui::ImageBuffer::load_memory(bytes.data(), bytes.size(), opt.max_dimension);
        if (!out.buffer || !out.buffer->valid()) {
            out.error_message = "通用位图解码失败";
            return false;
        }
        out.original_width = out.buffer->width;
        out.original_height = out.buffer->height;
        return true;
    }
};

} // namespace

// ==================== Format Detection (Magic Bytes First) ====================
ImageFormat detect_image_format(std::span<const uint8_t> bytes, std::string_view file_ext) {
    const std::string ext = to_lower_ascii(file_ext);

    if (bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF) {
        return ImageFormat::Jpeg;
    }
    if (bytes.size() >= 8 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G' &&
        bytes[4] == 0x0D && bytes[5] == 0x0A && bytes[6] == 0x1A && bytes[7] == 0x0A) {
        return is_apng_stream(bytes) ? ImageFormat::Apng : ImageFormat::Png;
    }
    if (bytes.size() >= 12 && std::memcmp(bytes.data(), "RIFF", 4) == 0 &&
        std::memcmp(bytes.data() + 8, "WEBP", 4) == 0) {
        return ImageFormat::WebP;
    }
    if (bytes.size() >= 6 &&
        (std::memcmp(bytes.data(), "GIF87a", 6) == 0 || std::memcmp(bytes.data(), "GIF89a", 6) == 0)) {
        return ImageFormat::Gif;
    }
    if (bytes.size() >= 2 && bytes[0] == 'B' && bytes[1] == 'M') {
        return ImageFormat::Bmp;
    }
    if (bytes.size() >= 4 && std::memcmp(bytes.data(), "qoif", 4) == 0) {
        return ImageFormat::Qoi;
    }
    if (bytes.size() >= 6 && ext != "tga" &&
        bytes[0] == 0x00 && bytes[1] == 0x00 && bytes[2] == 0x01 && bytes[3] == 0x00) {
        const uint16_t cnt = rd16le(bytes.data() + 4);
        if (cnt > 0 && static_cast<size_t>(6u) + static_cast<size_t>(cnt) * 16u <= bytes.size()) {
            return ImageFormat::Ico;
        }
    }
    if (bytes.size() >= 6 && ext != "tga" &&
        bytes[0] == 0x00 && bytes[1] == 0x00 && bytes[2] == 0x02 && bytes[3] == 0x00) {
        const uint16_t cnt = rd16le(bytes.data() + 4);
        if (cnt > 0 && static_cast<size_t>(6u) + static_cast<size_t>(cnt) * 16u <= bytes.size()) {
            return ImageFormat::Cur;
        }
    }
    if (bytes.size() >= 4 && std::memcmp(bytes.data(), "8BPS", 4) == 0) {
        return ImageFormat::Psd;
    }
    if (bytes.size() >= 4 && std::memcmp(bytes.data(), "DDS ", 4) == 0) {
        return ImageFormat::Dds;
    }
    if (bytes.size() >= 12 &&
        bytes[0] == 0xAB && bytes[1] == 0x4B && bytes[2] == 0x54 && bytes[3] == 0x58 &&
        bytes[4] == 0x20 && bytes[5] == 0x32 && bytes[6] == 0x30 && bytes[7] == 0xBB &&
        bytes[8] == 0x0D && bytes[9] == 0x0A && bytes[10] == 0x1A && bytes[11] == 0x0A) {
        return ImageFormat::Ktx2;
    }
    if (bytes.size() >= 2 && bytes[0] == 0x1Fu && bytes[1] == 0x8Bu &&
        (ext == "svgz" || ext == "svg")) {
        return ImageFormat::Svg;
    }
    if (bytes.size() >= 12 && std::memcmp(bytes.data() + 4, "ftyp", 4) == 0) {
        const uint32_t box_sz = rd32be(bytes.data());
        const size_t scan_end = std::min<size_t>(bytes.size(), std::max<size_t>(12u, std::min<size_t>(box_sz, 256u)));
        bool is_avif = false;
        bool is_heif = false;
        auto check_brand = [&](const uint8_t* b) {
            if (std::memcmp(b, "avif", 4) == 0 || std::memcmp(b, "avis", 4) == 0) {
                is_avif = true;
            } else if (std::memcmp(b, "heic", 4) == 0 || std::memcmp(b, "heix", 4) == 0 ||
                       std::memcmp(b, "hevc", 4) == 0 || std::memcmp(b, "hevx", 4) == 0 ||
                       std::memcmp(b, "heim", 4) == 0 || std::memcmp(b, "heis", 4) == 0 ||
                       std::memcmp(b, "mif1", 4) == 0 || std::memcmp(b, "msf1", 4) == 0) {
                is_heif = true;
            }
        };
        check_brand(bytes.data() + 8);
        for (size_t off = 16; off + 4 <= scan_end; off += 4) {
            check_brand(bytes.data() + off);
        }
        if (is_avif) return ImageFormat::Avif;
        if (is_heif) return ImageFormat::Heif;
    }
    if (bytes.size() >= 10 &&
        (std::memcmp(bytes.data(), "#?RADIANCE", 10) == 0 || std::memcmp(bytes.data(), "#?RGBE", 6) == 0)) {
        return ImageFormat::Hdr;
    }
    if (bytes.size() >= 3 && bytes[0] == 'P' && bytes[1] >= '1' && bytes[1] <= '7' &&
        (bytes[2] == '\n' || bytes[2] == '\r' || bytes[2] == ' ' || bytes[2] == '\t')) {
        return ImageFormat::Pnm;
    }
    // Check SVG (skip UTF-8 BOM & leading whitespace)
    if (bytes.size() >= 16) {
        size_t pos = 0;
        if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) pos = 3;
        while (pos < bytes.size() && pos < 64 &&
               (bytes[pos] == ' ' || bytes[pos] == '\t' || bytes[pos] == '\r' || bytes[pos] == '\n')) {
            ++pos;
        }
        const size_t probe_len = std::min<size_t>(512, bytes.size() - pos);
        std::string_view head(reinterpret_cast<const char*>(bytes.data() + pos), probe_len);
        if (head.find("<svg") != std::string_view::npos || head.find("<SVG") != std::string_view::npos) {
            return ImageFormat::Svg;
        }
    }
    // TIFF-based camera RAW vs TIFF (includes BigTIFF 0x002B)
    if (bytes.size() >= 8) {
        const bool tiff_le = (bytes[0] == 'I' && bytes[1] == 'I' &&
                              ((bytes[2] == 0x2A && bytes[3] == 0x00) ||
                               (bytes[2] == 0x2B && bytes[3] == 0x00) ||
                               (bytes[2] == 'R' && bytes[3] == 'O') ||
                               (bytes[2] == 0x55 && bytes[3] == 0x00)));
        const bool tiff_be = (bytes[0] == 'M' && bytes[1] == 'M' &&
                              ((bytes[2] == 0x00 && bytes[3] == 0x2A) ||
                               (bytes[2] == 0x00 && bytes[3] == 0x2B)));
        const bool fuji_raf = (bytes.size() >= 16 && std::memcmp(bytes.data(), "FUJIFILMCCD-RAW", 15) == 0);
        if (fuji_raf || ((tiff_le || tiff_be) && is_raw_extension(ext))) {
            return ImageFormat::RawPreview;
        }
        if (tiff_le || tiff_be) {
            return ImageFormat::Tiff;
        }
    }
    if (bytes.size() >= 128 && bytes[0] == 0x0Au && bytes[1] <= 5u && bytes[2] <= 1u &&
        (bytes[3] == 1u || bytes[3] == 2u || bytes[3] == 4u || bytes[3] == 8u) &&
        (bytes[65] == 1u || bytes[65] == 3u || bytes[65] == 4u) && ext == "pcx") {
        return ImageFormat::Pcx;
    }
    if (ext == "wbmp" && bytes.size() >= 4 && bytes[0] == 0x00u) {
        return ImageFormat::Wbmp;
    }
    if (ext == "tga") return ImageFormat::Tga;
    if (is_raw_extension(ext)) return ImageFormat::RawPreview;
    return ImageFormat::Unknown;
}

// ==================== Cross-Platform UTF-8 File Reader ====================
bool read_file_bytes(const std::string& utf8_path, std::vector<uint8_t>& out, uint64_t max_bytes) {
    out.clear();
    if (utf8_path.empty()) return false;

    FILE* fp = nullptr;
#if defined(_WIN32)
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, nullptr, 0);
    if (wlen <= 0) return false;
    std::wstring wpath(static_cast<size_t>(wlen - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8_path.c_str(), -1, wpath.data(), wlen);
    fp = _wfopen(wpath.c_str(), L"rb");
#else
    fp = std::fopen(utf8_path.c_str(), "rb");
#endif
    if (!fp) return false;

    if (std::fseek(fp, 0, SEEK_END) != 0) {
        std::fclose(fp);
        return false;
    }
#if defined(_WIN32)
    const int64_t sz = _ftelli64(fp);
#else
    const int64_t sz = static_cast<int64_t>(std::ftell(fp));
#endif
    if (sz <= 0 || static_cast<uint64_t>(sz) > max_bytes) {
        std::fclose(fp);
        return false;
    }
    std::rewind(fp);

    out.resize(static_cast<size_t>(sz));
    const size_t nread = std::fread(out.data(), 1, out.size(), fp);
    std::fclose(fp);
    if (nread != out.size()) {
        out.clear();
        return false;
    }
    return true;
}

// ==================== EXIF Orientation & 90-deg Rotation ====================
void apply_exif_orientation(ktui::ImageBuffer& buf, uint16_t orientation) {
    if (orientation <= 1 || orientation > 8 || !buf.valid()) return;

    const uint32_t sw = buf.width;
    const uint32_t sh = buf.height;
    uint32_t dw = sw, dh = sh;

    if (!buf.frames.empty()) {
        for (auto& fr : buf.frames) {
            std::vector<uint8_t> rotated;
            transform_rgba_pixels(fr.pixels.data(), sw, sh, rotated, dw, dh, orientation);
            fr.pixels = std::move(rotated);
        }
    } else {
        std::vector<uint8_t> rotated;
        transform_rgba_pixels(buf.pixels.data(), sw, sh, rotated, dw, dh, orientation);
        buf.pixels = std::move(rotated);
    }
    buf.width = dw;
    buf.height = dh;
    buf.cache_key = ktui::ImageBuffer::next_cache_key();
}

std::shared_ptr<ktui::ImageBuffer> rotate_image_90(const ktui::ImageBuffer& src, bool clockwise) {
    if (!src.valid()) return nullptr;
    const uint16_t ori = clockwise ? 6 : 8;
    const uint32_t sw = src.width;
    const uint32_t sh = src.height;
    uint32_t dw = sh, dh = sw;

    if (!src.frames.empty()) {
        std::vector<ktui::ImageFrame> frames;
        frames.reserve(src.frames.size());
        for (const auto& fr : src.frames) {
            ktui::ImageFrame out_fr{};
            out_fr.delay_ms = fr.delay_ms;
            transform_rgba_pixels(fr.pixels.data(), sw, sh, out_fr.pixels, dw, dh, ori);
            frames.push_back(std::move(out_fr));
        }
        return ktui::ImageBuffer::from_frames(dw, dh, std::move(frames));
    }

    std::vector<uint8_t> rotated;
    transform_rgba_pixels(src.pixels.data(), sw, sh, rotated, dw, dh, ori);
    return ktui::ImageBuffer::from_rgba8(dw, dh, std::move(rotated));
}

std::shared_ptr<ktui::ImageBuffer> flip_image(const ktui::ImageBuffer& src, bool horizontal) {
    if (!src.valid()) return nullptr;
    const uint16_t ori = horizontal ? 2 : 4;
    const uint32_t sw = src.width;
    const uint32_t sh = src.height;
    uint32_t dw = sw, dh = sh;

    if (!src.frames.empty()) {
        std::vector<ktui::ImageFrame> frames;
        frames.reserve(src.frames.size());
        for (const auto& fr : src.frames) {
            ktui::ImageFrame out_fr{};
            out_fr.delay_ms = fr.delay_ms;
            transform_rgba_pixels(fr.pixels.data(), sw, sh, out_fr.pixels, dw, dh, ori);
            frames.push_back(std::move(out_fr));
        }
        return ktui::ImageBuffer::from_frames(dw, dh, std::move(frames));
    }

    std::vector<uint8_t> flipped;
    transform_rgba_pixels(src.pixels.data(), sw, sh, flipped, dw, dh, ori);
    return ktui::ImageBuffer::from_rgba8(dw, dh, std::move(flipped));
}

std::shared_ptr<ktui::ImageBuffer> crop_image(const ktui::ImageBuffer& src,
                                              uint32_t x, uint32_t y,
                                              uint32_t w, uint32_t h) {
    if (!src.valid() || src.width == 0 || src.height == 0) return nullptr;
    if (x >= src.width || y >= src.height) return nullptr;
    const uint32_t cw = std::min(w, src.width - x);
    const uint32_t ch = std::min(h, src.height - y);
    if (cw == 0 || ch == 0) return nullptr;

    auto crop_plane = [&](const uint8_t* spx) -> std::vector<uint8_t> {
        std::vector<uint8_t> dst(static_cast<size_t>(cw) * static_cast<size_t>(ch) * 4u);
        const size_t row_bytes = static_cast<size_t>(cw) * 4u;
        for (uint32_t row = 0; row < ch; ++row) {
            const uint8_t* srow = spx + (static_cast<size_t>(y + row) * src.width + x) * 4u;
            std::memcpy(dst.data() + static_cast<size_t>(row) * row_bytes, srow, row_bytes);
        }
        return dst;
    };

    if (!src.frames.empty()) {
        std::vector<ktui::ImageFrame> frames;
        frames.reserve(src.frames.size());
        for (const auto& fr : src.frames) {
            ktui::ImageFrame out_fr{};
            out_fr.delay_ms = fr.delay_ms;
            out_fr.pixels = crop_plane(fr.pixels.data());
            frames.push_back(std::move(out_fr));
        }
        return ktui::ImageBuffer::from_frames(cw, ch, std::move(frames));
    }

    return ktui::ImageBuffer::from_rgba8(cw, ch, crop_plane(src.pixels.data()));
}

// ==================== CodecRegistry ====================
CodecRegistry::CodecRegistry() {
    register_codec(create_jpeg_turbo_codec());
#if defined(KPHOTO_HAS_WEBP)
    register_codec(std::make_unique<WebpCodec>());
#endif
    register_codec(create_gif_codec());
    register_codec(create_apng_codec());
    register_codec(create_tiff_codec());
    register_codec(create_heif_avif_codec());
    register_codec(create_tga_codec());
    register_codec(create_pnm_codec());
    register_codec(create_hdr_codec());
    register_codec(create_psd_codec());
    register_codec(create_dds_codec());
    register_codec(create_ktx2_codec());
    register_codec(create_pcx_codec());
    register_codec(create_wbmp_codec());
    register_codec(std::make_unique<QoiCodec>());
    register_codec(std::make_unique<IcoCodec>());
    register_codec(std::make_unique<SvgCodec>());
    register_codec(std::make_unique<RawPreviewCodec>());
    register_codec(std::make_unique<StbCodec>());
}

void CodecRegistry::register_codec(std::unique_ptr<IImageCodec> codec) {
    if (codec) m_codecs.push_back(std::move(codec));
}

DecodedImage CodecRegistry::decode_file(const std::string& utf8_path, const DecodeOptions& opt) const {
    DecodedImage out{};
    out.file_path = utf8_path;
    out.file_name = extract_filename(utf8_path);

    std::vector<uint8_t> bytes;
    if (!read_file_bytes(utf8_path, bytes)) {
        out.error_message = "无法读取文件（路径不存在、无权限或超过 256 MB 上限）";
        return out;
    }
    out.file_size_bytes = bytes.size();
    auto decoded = decode_memory(bytes, out.file_name, opt);
    decoded.file_path = utf8_path;
    decoded.file_name = out.file_name;
    decoded.file_size_bytes = out.file_size_bytes;
    return decoded;
}

DecodedImage CodecRegistry::decode_memory(std::span<const uint8_t> bytes,
                                          std::string_view file_name,
                                          const DecodeOptions& opt) const {
    DecodedImage out{};
    out.file_name = std::string(file_name);
    out.file_size_bytes = bytes.size();
    if (bytes.empty()) {
        out.error_message = "文件为空";
        return out;
    }

    const std::string ext = extract_ext_lower(file_name);
    if (ext == "hdr" && bytes.size() >= 4 && std::memcmp(bytes.data(), "ISc(", 4) == 0) {
        out.error_message = "该 .hdr 文件为 InstallShield 安装包头，并非 Radiance HDR 图像";
        return out;
    }
    out.format = detect_image_format(bytes, ext);
    if (out.format == ImageFormat::Jpeg || out.format == ImageFormat::RawPreview) {
        out.has_alpha = false;
    }
    out.exif = parse_exif_from_image(bytes, out.format);

    const auto header = bytes.subspan(0, std::min<size_t>(bytes.size(), 64));
    for (const auto& codec : m_codecs) {
        if (!codec->supports(out.format, header)) continue;
        if (codec->decode(bytes, out.format, opt, out)) {
            out.codec_name = codec->name();
            const bool codec_handles_orientation =
                (out.format == ImageFormat::Tiff || out.format == ImageFormat::Heif || out.format == ImageFormat::Avif);
            if (opt.apply_exif_rotation && !out.is_svg && out.buffer &&
                !codec_handles_orientation && out.exif.orientation > 1) {
                apply_exif_orientation(*out.buffer, out.exif.orientation);
                out.original_width = out.buffer->width;
                out.original_height = out.buffer->height;
            }
            const bool codec_handles_icc =
                (out.format == ImageFormat::Tiff || out.format == ImageFormat::Heif ||
                 out.format == ImageFormat::Avif || out.format == ImageFormat::Psd);
            if (opt.apply_icc_profile && !out.is_svg && out.buffer && !codec_handles_icc) {
                ExtractedIcc icc = extract_icc_profile(bytes, out.format);
                if (!icc.bytes.empty() || !icc.hint_name.empty()) {
                    out.icc_applied = apply_icc_profile_to_buffer(
                        *out.buffer, icc.bytes, icc.hint_name, out.icc_profile_name);
                }
            }
            if (!out.is_svg && out.buffer && out.buffer->valid() &&
                out.format != ImageFormat::Jpeg && out.format != ImageFormat::RawPreview &&
                out.format != ImageFormat::Gif && out.format != ImageFormat::WebP &&
                !out.is_animated()) {
                const auto& px = out.buffer->pixels;
                bool any_alpha = false;
                for (size_t i = 3; i < px.size(); i += 4) {
                    if (px[i] < 255u) {
                        any_alpha = true;
                        break;
                    }
                }
                out.has_alpha = any_alpha;
            }
            return out;
        }
    }

    if (out.error_message.empty()) {
        out.error_message = std::string("暂不支持的图像格式：") + image_format_name(out.format);
    }
    return out;
}

bool CodecRegistry::is_supported_extension(std::string_view ext_lower) noexcept {
    static constexpr const char* kExts[] = {
        "jpg", "jpeg", "jpe", "jfif", "png", "apng", "webp", "gif", "bmp", "dib",
        "heic", "heif", "hif", "avif",
        "tif", "tiff", "qoi", "ico", "cur", "svg", "svgz",
        "tga", "psd", "hdr", "ppm", "pgm", "pbm", "pnm", "pam", "dds", "ktx2", "pcx", "wbmp",
        "cr2", "cr3", "nef", "arw", "dng", "orf", "rw2", "pef", "srw", "raf"
    };
    for (const char* e : kExts) {
        if (ext_lower == e) return true;
    }
    return false;
}

std::vector<ktui::FileFilter> CodecRegistry::file_dialog_filters() {
    return {
        {"所有支持的图像", "*.jpg;*.jpeg;*.jpe;*.jfif;*.png;*.apng;*.webp;*.gif;*.bmp;*.dib;*.heic;*.heif;*.hif;*.avif;*.tif;*.tiff;*.qoi;*.ico;*.cur;*.svg;*.svgz;*.tga;*.psd;*.hdr;*.ppm;*.pgm;*.pbm;*.pnm;*.pam;*.dds;*.ktx2;*.pcx;*.wbmp;*.cr2;*.cr3;*.nef;*.arw;*.dng;*.orf;*.rw2;*.pef;*.srw;*.raf"},
        {"常见与现代图片 (JPEG / PNG / APNG / WebP / HEIC / AVIF / GIF / BMP / TIFF)", "*.jpg;*.jpeg;*.jpe;*.jfif;*.png;*.apng;*.webp;*.heic;*.heif;*.hif;*.avif;*.gif;*.bmp;*.dib;*.tif;*.tiff"},
        {"设计 / 3D / 游戏贴图 (PSD / HDR / TGA / DDS / KTX2 / PNM / QOI / SVG / SVGZ / PCX / WBMP / ICO)", "*.psd;*.hdr;*.tga;*.dds;*.ktx2;*.ppm;*.pgm;*.pbm;*.pnm;*.pam;*.qoi;*.svg;*.svgz;*.pcx;*.wbmp;*.ico;*.cur"},
        {"相机 RAW 预览 (CR2 / NEF / ARW / DNG)", "*.cr2;*.cr3;*.nef;*.arw;*.dng;*.orf;*.rw2;*.pef;*.srw;*.raf"},
        {"所有文件", "*.*"},
    };
}

} // namespace kphoto
