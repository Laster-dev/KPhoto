#include "svg_codec.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#if defined(KPHOTO_HAS_ZLIB)
#include <zlib.h>
#endif

#if defined(KPHOTO_HAS_PLUTOSVG)
#include <plutosvg.h>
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

// Lightweight CSS <style> class inliner so Adobe Illustrator / Figma SVGs (.cls-1 { fill: ... })
// render accurately in PlutoSVG (which supports inline style="..." attributes).
void inline_svg_style_classes(std::string& xml) {
    if (xml.find("<style") == std::string::npos) return;

    auto trim = [](std::string_view sv) -> std::string_view {
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
        return sv;
    };

    std::vector<std::pair<std::string, std::string>> rules;
    size_t pos = 0;
    while ((pos = xml.find("<style", pos)) != std::string::npos) {
        const size_t open_end = xml.find('>', pos);
        if (open_end == std::string::npos) break;
        const size_t close_pos = xml.find("</style>", open_end + 1);
        if (close_pos == std::string::npos) break;

        std::string css = xml.substr(open_end + 1, close_pos - (open_end + 1));
        // Strip /* ... */ comments and <![CDATA[ ... ]]>
        size_t cpos = 0;
        while ((cpos = css.find("/*")) != std::string::npos) {
            const size_t cend = css.find("*/", cpos + 2);
            if (cend == std::string::npos) { css.erase(cpos); break; }
            css.erase(cpos, cend + 2 - cpos);
        }
        if (size_t cd = css.find("<![CDATA["); cd != std::string::npos) {
            css.erase(cd, 9);
            if (size_t cde = css.find("]]>"); cde != std::string::npos) css.erase(cde, 3);
        }

        size_t rpos = 0;
        while (rpos < css.size()) {
            const size_t lb = css.find('{', rpos);
            if (lb == std::string::npos) break;
            const size_t rb = css.find('}', lb + 1);
            if (rb == std::string::npos) break;
            const std::string_view selectors = trim(std::string_view(css).substr(rpos, lb - rpos));
            std::string body(trim(std::string_view(css).substr(lb + 1, rb - lb - 1)));
            if (!body.empty() && body.back() != ';') body.push_back(';');

            size_t spos = 0;
            while (spos < selectors.size()) {
                const size_t comma = selectors.find(',', spos);
                const std::string_view sel = trim(selectors.substr(
                    spos, (comma == std::string_view::npos) ? (selectors.size() - spos) : (comma - spos)));
                if (sel.size() > 1 && sel.front() == '.') {
                    rules.emplace_back(std::string(sel.substr(1)), body);
                }
                if (comma == std::string_view::npos) break;
                spos = comma + 1;
            }
            rpos = rb + 1;
        }
        pos = close_pos + 8;
    }

    if (rules.empty()) return;

    // Replace class="..." on tags by appending matched CSS rules into inline style="..."
    std::string out;
    out.reserve(xml.size() + 512);
    size_t i = 0;
    while (i < xml.size()) {
        const size_t lt = xml.find('<', i);
        if (lt == std::string::npos) {
            out.append(xml, i, std::string::npos);
            break;
        }
        out.append(xml, i, lt - i);
        const size_t gt = xml.find('>', lt + 1);
        if (gt == std::string::npos) {
            out.append(xml, lt, std::string::npos);
            break;
        }
        std::string tag = xml.substr(lt, gt - lt + 1);
        const size_t cls_pos = tag.find("class=");
        if (cls_pos != std::string::npos && cls_pos + 7 < tag.size()) {
            const char q = tag[cls_pos + 6];
            if (q == '"' || q == '\'') {
                const size_t qend = tag.find(q, cls_pos + 7);
                if (qend != std::string::npos) {
                    const std::string_view cls_val(tag.data() + cls_pos + 7, qend - (cls_pos + 7));
                    std::string merged_css;
                    size_t tok = 0;
                    while (tok < cls_val.size()) {
                        while (tok < cls_val.size() && std::isspace(static_cast<unsigned char>(cls_val[tok]))) ++tok;
                        size_t tend = tok;
                        while (tend < cls_val.size() && !std::isspace(static_cast<unsigned char>(cls_val[tend]))) ++tend;
                        if (tend > tok) {
                            const std::string_view cname = cls_val.substr(tok, tend - tok);
                            for (const auto& kv : rules) {
                                if (kv.first == cname) merged_css += kv.second;
                            }
                        }
                        tok = tend;
                    }
                    if (!merged_css.empty()) {
                        const size_t st_pos = tag.find("style=");
                        if (st_pos != std::string::npos && st_pos + 7 < tag.size() &&
                            (tag[st_pos + 6] == '"' || tag[st_pos + 6] == '\'')) {
                            tag.insert(st_pos + 7, merged_css);
                        } else {
                            const size_t insert_at = (tag.size() >= 2 && tag[tag.size() - 2] == '/')
                                ? (tag.size() - 2) : (tag.size() - 1);
                            tag.insert(insert_at, " style=\"" + merged_css + "\"");
                        }
                    }
                }
            }
        }
        out += tag;
        i = gt + 1;
    }
    xml = std::move(out);
}

class SvgCodec final : public IImageCodec {
public:
    const char* name() const noexcept override {
#if defined(KPHOTO_HAS_PLUTOSVG)
        return "PlutoSVG";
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

#if defined(KPHOTO_HAS_PLUTOSVG)
        inline_svg_style_classes(xml);
        plutosvg_document_t* doc = plutosvg_document_load_from_data(
            xml.data(), static_cast<int>(xml.size()), -1.0f, -1.0f, nullptr, nullptr);
        if (!doc) {
            out.error_message = "PlutoSVG 解析 SVG 文档失败";
            return false;
        }

        float iw = plutosvg_document_get_width(doc);
        float ih = plutosvg_document_get_height(doc);
        if (!std::isfinite(iw) || iw <= 0.0f || !std::isfinite(ih) || ih <= 0.0f) {
            plutovg_rect_t ext{};
            if (plutosvg_document_extents(doc, nullptr, &ext) && ext.w > 0.0f && ext.h > 0.0f) {
                iw = ext.w;
                ih = ext.h;
            } else {
                iw = 512.0f;
                ih = 512.0f;
            }
        }

        // Rasterize small SVG icons at crisp 1024px long-edge for main viewing,
        // or respect opt.max_dimension for thumbnails / large SVGs.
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

        plutovg_surface_t* surface = plutosvg_document_render_to_surface(
            doc, nullptr, rw, rh, nullptr, nullptr, nullptr);
        plutosvg_document_destroy(doc);
        if (!surface) {
            out.error_message = "PlutoSVG 渲染失败";
            return false;
        }

        const int sw = plutovg_surface_get_width(surface);
        const int sh = plutovg_surface_get_height(surface);
        const int stride = plutovg_surface_get_stride(surface);
        const unsigned char* argb = plutovg_surface_get_data(surface);
        if (!argb || sw <= 0 || sh <= 0) {
            plutovg_surface_destroy(surface);
            out.error_message = "PlutoSVG 输出缓冲区无效";
            return false;
        }

        std::vector<uint8_t> rgba(static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u);
        plutovg_convert_argb_to_rgba(rgba.data(), argb, sw, sh, stride);
        plutovg_surface_destroy(surface);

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
