#include "svg_codec.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#if defined(KPHOTO_HAS_ZLIB)
#include <zlib.h>
#endif

#if defined(KPHOTO_HAS_LUNASVG)
#include <lunasvg.h>
#endif

namespace kphoto {

namespace {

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

#if defined(KPHOTO_HAS_LUNASVG)
void register_system_svg_fonts_once() {
    static std::once_flag once;
    std::call_once(once, []() {
        auto try_reg = [](const char* family, bool bold, bool italic, const char* path) {
            (void)lunasvg_add_font_face_from_file(family, bold, italic, path);
        };
#if defined(_WIN32)
        // Default fallback font ("") + common Windows sans/serif/mono families
        try_reg("", false, false, "C:\\Windows\\Fonts\\segoeui.ttf");
        try_reg("", true,  false, "C:\\Windows\\Fonts\\segoeuib.ttf");
        try_reg("", false, true,  "C:\\Windows\\Fonts\\segoeuii.ttf");
        try_reg("sans-serif", false, false, "C:\\Windows\\Fonts\\arial.ttf");
        try_reg("sans-serif", true,  false, "C:\\Windows\\Fonts\\arialbd.ttf");
        try_reg("Arial",      false, false, "C:\\Windows\\Fonts\\arial.ttf");
        try_reg("Arial",      true,  false, "C:\\Windows\\Fonts\\arialbd.ttf");
        try_reg("Calibri",    false, false, "C:\\Windows\\Fonts\\calibri.ttf");
        try_reg("Calibri",    true,  false, "C:\\Windows\\Fonts\\calibrib.ttf");
        try_reg("Segoe UI",   false, false, "C:\\Windows\\Fonts\\segoeui.ttf");
        try_reg("Segoe UI",   true,  false, "C:\\Windows\\Fonts\\segoeuib.ttf");
        try_reg("serif",      false, false, "C:\\Windows\\Fonts\\times.ttf");
        try_reg("serif",      true,  false, "C:\\Windows\\Fonts\\timesbd.ttf");
        try_reg("Times New Roman", false, false, "C:\\Windows\\Fonts\\times.ttf");
        try_reg("Times New Roman", true,  false, "C:\\Windows\\Fonts\\timesbd.ttf");
        try_reg("monospace",  false, false, "C:\\Windows\\Fonts\\consola.ttf");
        try_reg("Consolas",   false, false, "C:\\Windows\\Fonts\\consola.ttf");
        try_reg("Microsoft YaHei", false, false, "C:\\Windows\\Fonts\\msyh.ttc");
#elif defined(__APPLE__)
        try_reg("",           false, false, "/System/Library/Fonts/Helvetica.ttc");
        try_reg("sans-serif", false, false, "/System/Library/Fonts/Helvetica.ttc");
        try_reg("Arial",      false, false, "/System/Library/Fonts/Supplemental/Arial.ttf");
        try_reg("serif",      false, false, "/System/Library/Fonts/Times.ttc");
        try_reg("Times New Roman", false, false, "/System/Library/Fonts/Supplemental/Times New Roman.ttf");
        try_reg("monospace",  false, false, "/System/Library/Fonts/Menlo.ttc");
#else
        try_reg("",           false, false, "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
        try_reg("",           true,  false, "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf");
        try_reg("sans-serif", false, false, "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
        try_reg("serif",      false, false, "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf");
        try_reg("monospace",  false, false, "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf");
        try_reg("",           false, false, "/usr/share/fonts/TTF/DejaVuSans.ttf");
#endif
    });
}
#endif

class SvgCodec final : public IImageCodec {
public:
    const char* name() const noexcept override {
#if defined(KPHOTO_HAS_LUNASVG)
        return "LunaSVG";
#else
        return "KerneTile-SVG";
#endif
    }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Svg;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions& opt, DecodedImage& out) const override {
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

#if defined(KPHOTO_HAS_LUNASVG)
        register_system_svg_fonts_once();

        auto doc = lunasvg::Document::loadFromData(xml.data(), xml.size());
        if (!doc) {
            out.error_message = "LunaSVG 解析 SVG 文档失败";
            return false;
        }

        float iw = doc->width();
        float ih = doc->height();
        if (!std::isfinite(iw) || iw <= 0.0f || !std::isfinite(ih) || ih <= 0.0f) {
            const auto box = doc->boundingBox();
            if (box.w > 0.0f && box.h > 0.0f) {
                iw = box.w;
                ih = box.h;
            } else {
                iw = 512.0f;
                ih = 512.0f;
            }
        }

        const uint32_t max_cap = (opt.max_dimension > 0) ? opt.max_dimension : 2048u;
        const float max_dim = std::max(iw, ih);
        float target_max = max_dim;
        if (max_cap <= 512u) {
            target_max = static_cast<float>(max_cap);
        } else {
            target_max = std::clamp(max_dim, 1024.0f, std::min(static_cast<float>(max_cap), 2048.0f));
        }
        const float scale = target_max / std::max(1.0f, max_dim);
        const int rw = std::clamp(static_cast<int>(std::lround(iw * scale)), 1, static_cast<int>(max_cap));
        const int rh = std::clamp(static_cast<int>(std::lround(ih * scale)), 1, static_cast<int>(max_cap));

        lunasvg::Bitmap bmp = doc->renderToBitmap(rw, rh, 0x00000000u);
        if (bmp.isNull() || bmp.width() <= 0 || bmp.height() <= 0) {
            out.error_message = "LunaSVG 渲染失败";
            return false;
        }

        bmp.convertToRGBA();
        const int sw = bmp.width();
        const int sh = bmp.height();
        const int stride = bmp.stride();
        const uint8_t* src = bmp.data();

        std::vector<uint8_t> rgba(static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u);
        for (int y = 0; y < sh; ++y) {
            std::memcpy(rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(sw) * 4u,
                        src + static_cast<size_t>(y) * static_cast<size_t>(stride),
                        static_cast<size_t>(sw) * 4u);
        }

        out.is_svg = false;
        out.original_width = static_cast<uint32_t>(sw);
        out.original_height = static_cast<uint32_t>(sh);
        out.buffer = ktui::ImageBuffer::from_rgba8(out.original_width, out.original_height, std::move(rgba));
        return out.buffer && out.buffer->valid();
#else
        float vw = 512.0f, vh = 512.0f;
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
#endif
    }
};

} // namespace

std::unique_ptr<IImageCodec> create_svg_codec() {
    return std::make_unique<SvgCodec>();
}

} // namespace kphoto
