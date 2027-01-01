#include "codec/codec_registry.hpp"
#include "codec/image_encoder.hpp"
#include "codec/icc_profile.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
#include <jpeglib.h>
#endif
#include <tiffio.h>
#include <zlib.h>
#if defined(KPHOTO_HAS_HEIF_AVIF)
#include <libheif/heif.h>
#endif

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                              \
    do {                                                                              \
        if (!(cond)) {                                                                \
            std::fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));   \
            ++g_failures;                                                             \
        }                                                                             \
    } while (0)

void wr16be(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[1] = static_cast<uint8_t>(v & 0xFFu);
}

void wr32be(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[3] = static_cast<uint8_t>(v & 0xFFu);
}

uint32_t crc32_png(const uint8_t* data, size_t len) {
    return static_cast<uint32_t>(crc32(0L, data, static_cast<uInt>(len)));
}

void append_chunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* data, size_t len) {
    const size_t base = out.size();
    out.resize(base + 8 + len + 4);
    wr32be(out.data() + base, static_cast<uint32_t>(len));
    std::memcpy(out.data() + base + 4, type, 4);
    if (len > 0 && data) std::memcpy(out.data() + base + 8, data, len);
    wr32be(out.data() + base + 8 + len, crc32_png(out.data() + base + 4, 4 + len));
}

std::vector<uint8_t> zlib_compress(const uint8_t* src, size_t len) {
    uLongf dst_len = compressBound(static_cast<uLong>(len));
    std::vector<uint8_t> out(dst_len);
    int rc = compress2(out.data(), &dst_len, src, static_cast<uLong>(len), Z_DEFAULT_COMPRESSION);
    CHECK(rc == Z_OK, "zlib compress2 succeeded");
    out.resize(dst_len);
    return out;
}

std::vector<uint8_t> make_png_scanlines_rgba(uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (1 + static_cast<size_t>(w) * 4));
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0); // filter type None
        for (uint32_t x = 0; x < w; ++x) {
            raw.push_back(r);
            raw.push_back(g);
            raw.push_back(b);
            raw.push_back(a);
        }
    }
    return zlib_compress(raw.data(), raw.size());
}

// Build a minimal valid ICC v2 Display P3 profile (D50 PCS)
std::vector<uint8_t> build_display_p3_icc() {
    auto s15fixed16 = [](double v) -> uint32_t {
        return static_cast<uint32_t>(static_cast<int32_t>(std::lround(v * 65536.0)));
    };
    auto make_xyz = [&](double x, double y, double z) {
        std::vector<uint8_t> b(20, 0);
        std::memcpy(b.data(), "XYZ ", 4);
        wr32be(b.data() + 8, s15fixed16(x));
        wr32be(b.data() + 12, s15fixed16(y));
        wr32be(b.data() + 16, s15fixed16(z));
        return b;
    };
    auto make_desc = [](const char* text) {
        const uint32_t n = static_cast<uint32_t>(std::strlen(text) + 1);
        std::vector<uint8_t> b(12 + n + 78, 0);
        std::memcpy(b.data(), "desc", 4);
        wr32be(b.data() + 8, n);
        std::memcpy(b.data() + 12, text, n);
        return b;
    };
    auto make_curv_gamma = []() {
        // 1-entry u8Fixed8Number gamma = 2.2 (0x0233)
        std::vector<uint8_t> b(14, 0);
        std::memcpy(b.data(), "curv", 4);
        wr32be(b.data() + 8, 1);
        wr16be(b.data() + 12, 0x0233);
        return b;
    };

    struct Tag {
        const char* sig;
        std::vector<uint8_t> data;
    };
    // Display P3 D50-adapted primaries (Bradford)
    std::vector<Tag> tags = {
        {"desc", make_desc("Display P3")},
        {"wtpt", make_xyz(0.9642, 1.0000, 0.8249)},
        {"rXYZ", make_xyz(0.5151, 0.2412, -0.0011)},
        {"gXYZ", make_xyz(0.2920, 0.6922, 0.0419)},
        {"bXYZ", make_xyz(0.1571, 0.0666, 0.7841)},
        {"rTRC", make_curv_gamma()},
        {"gTRC", make_curv_gamma()},
        {"bTRC", make_curv_gamma()},
    };

    const size_t header_and_table = 128 + 4 + tags.size() * 12;
    std::vector<uint8_t> icc(header_and_table, 0);
    std::memcpy(icc.data() + 12, "mntr", 4);
    std::memcpy(icc.data() + 16, "RGB ", 4);
    std::memcpy(icc.data() + 20, "XYZ ", 4);
    std::memcpy(icc.data() + 36, "acsp", 4);
    wr32be(icc.data() + 68, s15fixed16(0.9642));
    wr32be(icc.data() + 72, s15fixed16(1.0000));
    wr32be(icc.data() + 76, s15fixed16(0.8249));
    wr32be(icc.data() + 128, static_cast<uint32_t>(tags.size()));

    for (size_t i = 0; i < tags.size(); ++i) {
        while (icc.size() & 3u) icc.push_back(0);
        const uint32_t off = static_cast<uint32_t>(icc.size());
        const uint32_t sz = static_cast<uint32_t>(tags[i].data.size());
        icc.insert(icc.end(), tags[i].data.begin(), tags[i].data.end());
        uint8_t* ent = icc.data() + 132 + i * 12;
        std::memcpy(ent, tags[i].sig, 4);
        wr32be(ent + 4, off);
        wr32be(ent + 8, sz);
    }
    wr32be(icc.data(), static_cast<uint32_t>(icc.size()));
    return icc;
}

#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
std::vector<uint8_t> encode_jpeg_rgb(uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b,
                                     const std::vector<uint8_t>* icc = nullptr) {
    jpeg_compress_struct cinfo{};
    jpeg_error_mgr jerr{};
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);

    unsigned char* out_buf = nullptr;
    unsigned long out_size = 0;
    jpeg_mem_dest(&cinfo, &out_buf, &out_size);

    cinfo.image_width = w;
    cinfo.image_height = h;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, 98, TRUE);
    jpeg_start_compress(&cinfo, TRUE);

    if (icc && !icc->empty()) {
        std::vector<uint8_t> marker(14 + icc->size());
        std::memcpy(marker.data(), "ICC_PROFILE\0", 12);
        marker[12] = 1;
        marker[13] = 1;
        std::memcpy(marker.data() + 14, icc->data(), icc->size());
        jpeg_write_marker(&cinfo, JPEG_APP0 + 2, marker.data(), static_cast<unsigned int>(marker.size()));
    }

    std::vector<uint8_t> row(static_cast<size_t>(w) * 3u);
    for (uint32_t x = 0; x < w; ++x) {
        row[x * 3 + 0] = r;
        row[x * 3 + 1] = g;
        row[x * 3 + 2] = b;
    }
    JSAMPROW rp = row.data();
    while (cinfo.next_scanline < cinfo.image_height) {
        jpeg_write_scanlines(&cinfo, &rp, 1);
    }
    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);

    std::vector<uint8_t> result(out_buf, out_buf + out_size);
    std::free(out_buf);
    return result;
}
#endif

void test_apng(const kphoto::CodecRegistry& codecs) {
    static constexpr uint8_t kSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> apng(std::begin(kSig), std::end(kSig));

    // IHDR: 8x8 RGBA8
    uint8_t ihdr[13] = {};
    wr32be(ihdr, 8);
    wr32be(ihdr + 4, 8);
    ihdr[8] = 8; // bit depth
    ihdr[9] = 6; // RGBA
    append_chunk(apng, "IHDR", ihdr, 13);

    // acTL: 2 frames, infinite loop
    uint8_t actl[8] = {};
    wr32be(actl, 2);
    wr32be(actl + 4, 0);
    append_chunk(apng, "acTL", actl, 8);

    // fcTL #0: 8x8 at (0,0), 50ms, DISPOSE_NONE, BLEND_SOURCE
    uint8_t fctl0[26] = {};
    wr32be(fctl0 + 0, 0);
    wr32be(fctl0 + 4, 8);
    wr32be(fctl0 + 8, 8);
    wr32be(fctl0 + 12, 0);
    wr32be(fctl0 + 16, 0);
    wr16be(fctl0 + 20, 50);
    wr16be(fctl0 + 22, 1000);
    fctl0[24] = 0; // NONE
    fctl0[25] = 0; // SOURCE
    append_chunk(apng, "fcTL", fctl0, 26);

    auto idat0 = make_png_scanlines_rgba(8, 8, 255, 0, 0, 255);
    append_chunk(apng, "IDAT", idat0.data(), idat0.size());

    // fcTL #1: 4x4 at (2,2), 100ms, DISPOSE_NONE, BLEND_OVER (semi-transparent green over red)
    uint8_t fctl1[26] = {};
    wr32be(fctl1 + 0, 1);
    wr32be(fctl1 + 4, 4);
    wr32be(fctl1 + 8, 4);
    wr32be(fctl1 + 12, 2);
    wr32be(fctl1 + 16, 2);
    wr16be(fctl1 + 20, 1);
    wr16be(fctl1 + 22, 10);
    fctl1[24] = 0; // NONE
    fctl1[25] = 1; // OVER
    append_chunk(apng, "fcTL", fctl1, 26);

    auto fdat1_z = make_png_scanlines_rgba(4, 4, 0, 255, 0, 128);
    std::vector<uint8_t> fdat1(4 + fdat1_z.size());
    wr32be(fdat1.data(), 2);
    std::memcpy(fdat1.data() + 4, fdat1_z.data(), fdat1_z.size());
    append_chunk(apng, "fdAT", fdat1.data(), fdat1.size());

    append_chunk(apng, "IEND", nullptr, 0);

    auto img = codecs.decode_memory(apng, "anim.apng");
    CHECK(img.ok(), "APNG decoded successfully");
    CHECK(img.format == kphoto::ImageFormat::Apng, "APNG format detected");
    CHECK(img.codec_name == "KPhoto-APNG", "APNG codec used");
    CHECK(img.is_animated(), "APNG is animated");
    CHECK(img.frame_count() == 2 && img.anim_stream != nullptr, "APNG has 2 streaming frames");
    if (img.ok() && img.anim_stream && img.frame_count() == 2) {
        CHECK(img.anim_stream->current_delay_ms() == 50, "APNG frame 0 delay == 50ms");
        // Frame 0 pixel (0,0) should be pure red
        CHECK(img.buffer->pixels[0] == 255 && img.buffer->pixels[1] == 0 && img.buffer->pixels[2] == 0 && img.buffer->pixels[3] == 255,
              "APNG frame 0 pixel is pure red");
        CHECK(img.anim_stream->seek_frame(1, img.buffer->pixels), "APNG seek_frame(1) succeeded");
        CHECK(img.anim_stream->current_delay_ms() == 100, "APNG frame 1 delay == 100ms");
        // Frame 1 pixel (0,0) outside sub-rect stays red
        CHECK(img.buffer->pixels[0] == 255 && img.buffer->pixels[1] == 0 && img.buffer->pixels[3] == 255,
              "APNG frame 1 outside sub-rect stays red");
        // Frame 1 pixel (3,3) inside sub-rect is green(a=128) OVER red(a=255) -> R~127, G~128, B=0, A=255
        const size_t idx = (3u * 8u + 3u) * 4u;
        CHECK(std::abs(static_cast<int>(img.buffer->pixels[idx + 0]) - 127) <= 2 &&
              std::abs(static_cast<int>(img.buffer->pixels[idx + 1]) - 128) <= 2 &&
              img.buffer->pixels[idx + 2] == 0 && img.buffer->pixels[idx + 3] == 255,
              "APNG frame 1 alpha OVER compositing accurate");
    }
    std::printf("[PASS] APNG single-canvas streaming & alpha compositing\n");
}

#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
void test_jpeg_turbo(const kphoto::CodecRegistry& codecs) {
    auto jpg = encode_jpeg_rgb(64, 48, 220, 80, 40);
    auto img = codecs.decode_memory(jpg, "sample.jpg");
    CHECK(img.ok(), "libjpeg-turbo decoded JPEG");
    CHECK(img.format == kphoto::ImageFormat::Jpeg, "JPEG format detected");
    CHECK(img.codec_name == "libjpeg-turbo", "libjpeg-turbo codec used");
    CHECK(img.original_width == 64 && img.original_height == 48, "JPEG dimensions 64x48");
    if (img.ok()) {
        const auto& px = img.buffer->pixels;
        CHECK(std::abs(static_cast<int>(px[0]) - 220) <= 5 &&
              std::abs(static_cast<int>(px[1]) - 80) <= 5 &&
              std::abs(static_cast<int>(px[2]) - 40) <= 5 &&
              px[3] == 255,
              "JPEG pixel RGB matches");
    }

    // Test DCT downscaling via max_dimension
    kphoto::DecodeOptions opt{};
    opt.max_dimension = 32;
    auto small = codecs.decode_memory(jpg, "sample.jpg", opt);
    CHECK(small.ok(), "libjpeg-turbo DCT downscale decoded");
    CHECK(small.original_width <= 32 && small.original_height <= 32, "libjpeg-turbo respected max_dimension");
    std::printf("[PASS] libjpeg-turbo SIMD decode & DCT downscaling\n");
}
#endif

struct MemTiffBuf {
    std::vector<uint8_t> data;
    size_t pos{0};
};

tmsize_t mem_tiff_read(thandle_t h, void* buf, tmsize_t sz) {
    auto* m = static_cast<MemTiffBuf*>(h);
    if (m->pos >= m->data.size()) return 0;
    const size_t n = std::min<size_t>(static_cast<size_t>(sz), m->data.size() - m->pos);
    std::memcpy(buf, m->data.data() + m->pos, n);
    m->pos += n;
    return static_cast<tmsize_t>(n);
}

tmsize_t mem_tiff_write(thandle_t h, void* buf, tmsize_t sz) {
    auto* m = static_cast<MemTiffBuf*>(h);
    const size_t end = m->pos + static_cast<size_t>(sz);
    if (end > m->data.size()) m->data.resize(end);
    std::memcpy(m->data.data() + m->pos, buf, static_cast<size_t>(sz));
    m->pos = end;
    return sz;
}

toff_t mem_tiff_seek(thandle_t h, toff_t off, int whence) {
    auto* m = static_cast<MemTiffBuf*>(h);
    int64_t next = 0;
    if (whence == SEEK_SET) next = static_cast<int64_t>(off);
    else if (whence == SEEK_CUR) next = static_cast<int64_t>(m->pos) + static_cast<int64_t>(off);
    else if (whence == SEEK_END) next = static_cast<int64_t>(m->data.size()) + static_cast<int64_t>(off);
    if (next < 0) return static_cast<toff_t>(-1);
    m->pos = static_cast<size_t>(next);
    return static_cast<toff_t>(m->pos);
}

int mem_tiff_close(thandle_t) { return 0; }
toff_t mem_tiff_size(thandle_t h) { return static_cast<toff_t>(static_cast<MemTiffBuf*>(h)->data.size()); }
int mem_tiff_map(thandle_t, void**, toff_t*) { return 0; }
void mem_tiff_unmap(thandle_t, void*, toff_t) {}

void write_tiff_page(TIFF* tif, uint32_t w, uint32_t h, uint16_t compression, uint8_t r, uint8_t g, uint8_t b) {
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, w);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, h);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, compression);
    if (compression == COMPRESSION_JPEG) {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 16);
        TIFFSetField(tif, TIFFTAG_JPEGQUALITY, 95);
    } else {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, h);
    }
    std::vector<uint8_t> row(static_cast<size_t>(w) * 3u);
    for (uint32_t x = 0; x < w; ++x) {
        row[x * 3 + 0] = r;
        row[x * 3 + 1] = g;
        row[x * 3 + 2] = b;
    }
    for (uint32_t y = 0; y < h; ++y) {
        CHECK(TIFFWriteScanline(tif, row.data(), y, 0) == 1, "TIFFWriteScanline succeeded");
    }
    CHECK(TIFFWriteDirectory(tif) == 1, "TIFFWriteDirectory succeeded");
}

void test_multipage_tiff(const kphoto::CodecRegistry& codecs) {
    MemTiffBuf buf;
    TIFF* tif = TIFFClientOpen("test.tif", "wm", &buf,
                               mem_tiff_read, mem_tiff_write, mem_tiff_seek,
                               mem_tiff_close, mem_tiff_size, mem_tiff_map, mem_tiff_unmap);
    CHECK(tif != nullptr, "Created in-memory TIFF writer");
    if (!tif) return;

    write_tiff_page(tif, 32, 24, COMPRESSION_LZW, 0, 0, 255);           // Page 1: LZW Blue
    write_tiff_page(tif, 24, 32, COMPRESSION_ADOBE_DEFLATE, 0, 255, 0); // Page 2: Deflate Green
#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
    write_tiff_page(tif, 32, 32, COMPRESSION_JPEG, 255, 0, 0);          // Page 3: JPEG Red
#else
    write_tiff_page(tif, 32, 32, COMPRESSION_PACKBITS, 255, 0, 0);      // Page 3: PackBits Red
#endif
    TIFFClose(tif);

    auto img = codecs.decode_memory(buf.data, "multipage.tif");
    CHECK(img.ok(), "Multi-page TIFF decoded");
    CHECK(img.format == kphoto::ImageFormat::Tiff, "TIFF format detected");
    CHECK(img.codec_name == "libtiff", "libtiff codec used");
    CHECK(img.is_multipage(), "TIFF detected as multi-page");
    CHECK(img.page_count() == 3, "TIFF has 3 pages");
    if (img.ok() && img.pages.size() == 3) {
        // Page 0: 32x24 Blue
        CHECK(img.pages[0]->width == 32 && img.pages[0]->height == 24, "TIFF page 1 is 32x24");
        CHECK(img.pages[0]->pixels[0] == 0 && img.pages[0]->pixels[1] == 0 && img.pages[0]->pixels[2] == 255,
              "TIFF page 1 LZW pixel is Blue");
        // Page 1: 24x32 Green
        CHECK(img.pages[1]->width == 24 && img.pages[1]->height == 32, "TIFF page 2 is 24x32");
        CHECK(img.pages[1]->pixels[0] == 0 && img.pages[1]->pixels[1] == 255 && img.pages[1]->pixels[2] == 0,
              "TIFF page 2 Deflate pixel is Green");
        // Page 2: 32x32 Red (JPEG lossy tolerance)
        CHECK(img.pages[2]->width == 32 && img.pages[2]->height == 32, "TIFF page 3 is 32x32");
        CHECK(img.pages[2]->pixels[0] >= 245 && img.pages[2]->pixels[1] <= 10 && img.pages[2]->pixels[2] <= 10,
              "TIFF page 3 JPEG pixel is Red");
    }
    std::printf("[PASS] libtiff multi-page (LZW + Deflate + %s)\n",
#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
                "JPEG"
#else
                "PackBits"
#endif
    );

    // Optional real-world JPEG-in-TIFF fixture from bundled libtiff test images
    const std::string quad_tile = "D:/KPhoto/build/release/_deps/libtiff-src/test/images/quad-tile.jpg.tiff";
    std::vector<uint8_t> qt_bytes;
    if (kphoto::read_file_bytes(quad_tile, qt_bytes)) {
        auto qt_img = codecs.decode_memory(qt_bytes, "quad-tile.jpg.tiff");
        CHECK(qt_img.ok(), "quad-tile.jpg.tiff (JPEG-compressed tiled TIFF) decoded");
        CHECK(qt_img.original_width == 512 && qt_img.original_height == 384, "quad-tile.jpg.tiff is 512x384");
        if (qt_img.ok()) {
            // Verify image is NOT flat gray (#808080): must contain real color variance across tiles
            bool has_color = false;
            const auto& px = qt_img.buffer->pixels;
            for (size_t i = 0; i + 3 < px.size(); i += 64) {
                if (std::abs(int(px[i]) - int(px[i + 1])) > 15 ||
                    std::abs(int(px[i]) - int(px[i + 2])) > 15 ||
                    std::abs(int(px[i]) - 128) > 30) {
                    has_color = true;
                    break;
                }
            }
            CHECK(has_color, "quad-tile.jpg.tiff decoded with real color pixels (not flat gray)");
        }
        std::printf("[PASS] quad-tile.jpg.tiff (JPEG-compressed tiled TIFF via zero-overhead fallback)\n");
    }
}

void test_icc_color_management(const kphoto::CodecRegistry& codecs) {
    auto p3_icc = build_display_p3_icc();
    CHECK(kphoto::parse_icc_description(p3_icc) == "Display P3", "ICC desc parsed as Display P3");

    kphoto::DecodeOptions opt_on{};
    opt_on.apply_icc_profile = true;
    kphoto::DecodeOptions opt_off{};
    opt_off.apply_icc_profile = false;

#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
    // 1. Display P3 embedded in JPEG APP2
    auto jpg = encode_jpeg_rgb(16, 16, 200, 60, 40, &p3_icc);
    auto img_managed = codecs.decode_memory(jpg, "p3.jpg", opt_on);
    auto img_raw = codecs.decode_memory(jpg, "p3.jpg", opt_off);
    CHECK(img_managed.ok() && img_raw.ok(), "Display P3 JPEG decoded");
    CHECK(img_managed.icc_profile_name == "Display P3", "JPEG ICC profile name == Display P3");
    CHECK(img_managed.icc_applied, "JPEG ICC transform applied via skcms");
    if (img_managed.ok() && img_raw.ok()) {
        // Converting wide-gamut Display P3 red (200,60,40) to sRGB increases R saturation relative to unmanaged values
        const int r_managed = img_managed.buffer->pixels[0];
        const int r_raw = img_raw.buffer->pixels[0];
        CHECK(r_managed > r_raw + 5, "Display P3 -> sRGB shifted red channel significantly");
    }
#endif

    // 2. Display P3 embedded in PNG iCCP (zlib-compressed)
    static constexpr uint8_t kSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> png(std::begin(kSig), std::end(kSig));
    uint8_t ihdr[13] = {};
    wr32be(ihdr, 8);
    wr32be(ihdr + 4, 8);
    ihdr[8] = 8;
    ihdr[9] = 6;
    append_chunk(png, "IHDR", ihdr, 13);

    auto iccp_z = zlib_compress(p3_icc.data(), p3_icc.size());
    std::vector<uint8_t> iccp;
    const char* name = "Display P3";
    iccp.insert(iccp.end(), name, name + std::strlen(name) + 1);
    iccp.push_back(0); // compression method 0 (zlib)
    iccp.insert(iccp.end(), iccp_z.begin(), iccp_z.end());
    append_chunk(png, "iCCP", iccp.data(), iccp.size());

    auto idat = make_png_scanlines_rgba(8, 8, 60, 200, 40, 255);
    append_chunk(png, "IDAT", idat.data(), idat.size());
    append_chunk(png, "IEND", nullptr, 0);

    auto png_managed = codecs.decode_memory(png, "p3.png", opt_on);
    auto png_raw = codecs.decode_memory(png, "p3.png", opt_off);
    CHECK(png_managed.ok() && png_raw.ok(), "Display P3 PNG decoded");
    CHECK(png_managed.icc_profile_name == "Display P3", "PNG ICC profile name == Display P3");
    CHECK(png_managed.icc_applied, "PNG iCCP transform applied via skcms");
    if (png_managed.ok() && png_raw.ok()) {
        const int g_managed = png_managed.buffer->pixels[1];
        const int g_raw = png_raw.buffer->pixels[1];
        CHECK(g_managed != g_raw, "Display P3 PNG -> sRGB transformed green channel");
    }
    std::printf("[PASS] skcms ICC color management (Display P3 -> sRGB on JPEG & PNG)\n");
}

void test_tga_pnm_hdr_psd_dds(const kphoto::CodecRegistry& codecs) {
    // 1. TGA (RLE 32-bit BGRA, 4x4 top-down)
    {
        std::vector<uint8_t> tga(18, 0);
        tga[2] = 10; // RLE true-color
        tga[12] = 4; tga[14] = 4; // 4x4
        tga[16] = 32; // 32bpp
        tga[17] = 0x28; // top-down + 8 alpha bits
        tga.push_back(0x80 | 15); // 16 repeated pixels (BGRA: 10, 20, 240, 200)
        tga.push_back(10); tga.push_back(20); tga.push_back(240); tga.push_back(200);
        auto img = codecs.decode_memory(tga, "tex.tga");
        CHECK(img.ok() && img.format == kphoto::ImageFormat::Tga && img.codec_name == "KPhoto-TGA", "TGA RLE decoded");
        if (img.ok()) {
            const auto& px = img.buffer->pixels;
            CHECK(px[0] == 240 && px[1] == 20 && px[2] == 10 && px[3] == 200, "TGA BGRA->RGBA pixel matches");
        }
    }

    // 2. PNM (P6 binary PPM) + PAM (P7 RGBA)
    {
        std::string ppm_s = "P6\n# comment\n2 2\n255\n";
        std::vector<uint8_t> ppm(ppm_s.begin(), ppm_s.end());
        for (int i = 0; i < 4; ++i) { ppm.push_back(12); ppm.push_back(34); ppm.push_back(56); }
        auto img = codecs.decode_memory(ppm, "img.ppm");
        CHECK(img.ok() && img.format == kphoto::ImageFormat::Pnm && img.codec_name == "KPhoto-PNM", "PPM P6 decoded");
        if (img.ok()) {
            CHECK(img.buffer->pixels[0] == 12 && img.buffer->pixels[1] == 34 && img.buffer->pixels[2] == 56, "PPM pixel matches");
        }

        std::string pam_s = "P7\nWIDTH 2\nHEIGHT 2\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
        std::vector<uint8_t> pam(pam_s.begin(), pam_s.end());
        for (int i = 0; i < 4; ++i) { pam.push_back(90); pam.push_back(180); pam.push_back(45); pam.push_back(128); }
        auto img7 = codecs.decode_memory(pam, "img.pam");
        CHECK(img7.ok() && img7.format == kphoto::ImageFormat::Pnm, "PAM P7 decoded");
        if (img7.ok()) {
            CHECK(img7.buffer->pixels[0] == 90 && img7.buffer->pixels[3] == 128, "PAM RGBA pixel matches");
        }
    }

    // 3. HDR (Radiance RGBE with ACES Filmic tone mapping)
    {
        std::string hdr_s = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 2\n";
        std::vector<uint8_t> hdr(hdr_s.begin(), hdr_s.end());
        // 4 uncompressed RGBE pixels: bright linear ~1.0 white (128, 128, 128, 129)
        for (int i = 0; i < 4; ++i) {
            hdr.push_back(128); hdr.push_back(128); hdr.push_back(128); hdr.push_back(129);
        }
        auto img = codecs.decode_memory(hdr, "env.hdr");
        CHECK(img.ok() && img.format == kphoto::ImageFormat::Hdr && img.codec_name == "KPhoto-HDR", "HDR Radiance decoded");
        if (img.ok()) {
            CHECK(img.buffer->pixels[0] > 180 && img.buffer->pixels[0] == img.buffer->pixels[1] && img.buffer->pixels[3] == 255,
                  "HDR ACES tone-mapped grayscale pixel valid");
        }
    }

    // 4. PSD (8BPS 4x4 RGB Raw + embedded Display P3 ICC in resource 0x040F)
    {
        auto p3_icc = build_display_p3_icc();
        std::vector<uint8_t> psd;
        auto push_be16 = [&](uint16_t v) { psd.push_back(static_cast<uint8_t>(v >> 8)); psd.push_back(static_cast<uint8_t>(v & 0xFF)); };
        auto push_be32 = [&](uint32_t v) {
            psd.push_back(static_cast<uint8_t>(v >> 24)); psd.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
            psd.push_back(static_cast<uint8_t>((v >> 8) & 0xFF)); psd.push_back(static_cast<uint8_t>(v & 0xFF));
        };
        psd.insert(psd.end(), {'8', 'B', 'P', 'S'});
        push_be16(1); // version
        for (int i = 0; i < 6; ++i) psd.push_back(0);
        push_be16(3); // channels = RGB
        push_be32(4); // height
        push_be32(4); // width
        push_be16(8); // depth
        push_be16(3); // RGB color mode
        push_be32(0); // Color Mode Data len = 0
        // Image Resources section with 0x040F ICC profile
        const uint32_t padded_icc = static_cast<uint32_t>(p3_icc.size() + (p3_icc.size() & 1u));
        push_be32(12u + padded_icc);
        psd.insert(psd.end(), {'8', 'B', 'I', 'M'});
        push_be16(0x040F);
        psd.push_back(0); psd.push_back(0); // empty Pascal name (padded to 2)
        push_be32(static_cast<uint32_t>(p3_icc.size()));
        psd.insert(psd.end(), p3_icc.begin(), p3_icc.end());
        if (p3_icc.size() & 1u) psd.push_back(0);
        push_be32(0); // Layer & Mask len = 0
        push_be16(0); // Compression = Raw
        for (int i = 0; i < 16; ++i) psd.push_back(200); // R plane
        for (int i = 0; i < 16; ++i) psd.push_back(60);  // G plane
        for (int i = 0; i < 16; ++i) psd.push_back(40);  // B plane

        auto img = codecs.decode_memory(psd, "doc.psd");
        CHECK(img.ok() && img.format == kphoto::ImageFormat::Psd && img.codec_name == "KPhoto-PSD", "PSD decoded");
        CHECK(img.icc_profile_name == "Display P3" && img.icc_applied, "PSD embedded Display P3 ICC applied");
    }

    // 5. DDS (BC1 / DXT1 4x4 solid pure red block)
    {
        std::vector<uint8_t> dds(128 + 8, 0);
        std::memcpy(dds.data(), "DDS ", 4);
        dds[4] = 124; // header size
        dds[12] = 4;  // height = 4
        dds[16] = 4;  // width = 4
        dds[80] = 0x4; // DDPF_FOURCC
        std::memcpy(dds.data() + 84, "DXT1", 4);
        // BC1 block: c0 = 0xF800 (pure red in RGB565), c1 = 0x0000, all indices = 0
        dds[128] = 0x00; dds[129] = 0xF8;
        dds[130] = 0x00; dds[131] = 0x00;
        auto img = codecs.decode_memory(dds, "albedo.dds");
        CHECK(img.ok() && img.format == kphoto::ImageFormat::Dds && img.codec_name == "KPhoto-DDS", "DDS BC1 decoded");
        if (img.ok()) {
            CHECK(img.buffer->pixels[0] == 255 && img.buffer->pixels[1] == 0 && img.buffer->pixels[2] == 0 && img.buffer->pixels[3] == 255,
                  "DDS BC1 pure red pixel matches");
        }
    }
    std::printf("[PASS] Pure C++20 codecs (TGA / PNM+PAM / HDR / PSD+ICC / DDS BC1)\n");
}

void test_flip_image() {
    // 2x2 RGBA8: [R, G / B, W]
    std::vector<uint8_t> px = {
        255, 0, 0, 255,    0, 255, 0, 255,
        0, 0, 255, 255,    255, 255, 255, 255,
    };
    auto src = ktui::ImageBuffer::from_rgba8(2, 2, std::move(px));
    auto fh = kphoto::flip_image(*src, true);
    CHECK(fh && fh->valid() && fh->width == 2 && fh->height == 2, "Horizontal flip succeeded");
    if (fh && fh->valid()) {
        CHECK(fh->pixels[0] == 0 && fh->pixels[1] == 255 && fh->pixels[2] == 0, "Flip H top-left == Green");
        CHECK(fh->pixels[4] == 255 && fh->pixels[5] == 0 && fh->pixels[6] == 0, "Flip H top-right == Red");
    }
    auto fv = kphoto::flip_image(*src, false);
    CHECK(fv && fv->valid() && fv->width == 2 && fv->height == 2, "Vertical flip succeeded");
    if (fv && fv->valid()) {
        CHECK(fv->pixels[0] == 0 && fv->pixels[1] == 0 && fv->pixels[2] == 255, "Flip V top-left == Blue");
        CHECK(fv->pixels[8] == 255 && fv->pixels[9] == 0 && fv->pixels[10] == 0, "Flip V bottom-left == Red");
    }
    std::printf("[PASS] Image horizontal & vertical flip\n");
}

void test_image_encoder_roundtrip(const kphoto::CodecRegistry& codecs) {
    // 3x2 RGBA8 with semi-transparent pixel
    std::vector<uint8_t> rgba_px = {
        255, 10, 20, 255,   30, 200, 40, 128,   50, 60, 240, 255,
        10, 20, 30, 255,    240, 220, 10, 64,   128, 128, 128, 255,
    };
    auto rgba_src = ktui::ImageBuffer::from_rgba8(3, 2, std::move(rgba_px));
    std::vector<uint8_t> png_bytes;
    CHECK(kphoto::encode_png_to_memory(*rgba_src, png_bytes) && png_bytes.size() > 32,
          "PNG RGBA encoding succeeded");
    auto png_dec = codecs.decode_memory(png_bytes, "encoded.png");
    CHECK(png_dec.ok() && png_dec.buffer && png_dec.buffer->width == 3 && png_dec.buffer->height == 2,
          "PNG RGBA round-trip decoded 3x2");
    if (png_dec.ok() && png_dec.buffer) {
        CHECK(png_dec.buffer->pixels[0] == 255 && png_dec.buffer->pixels[1] == 10 &&
              png_dec.buffer->pixels[2] == 20 && png_dec.buffer->pixels[3] == 255,
              "PNG RGBA pixel(0,0) exact match");
        CHECK(png_dec.buffer->pixels[4] == 30 && png_dec.buffer->pixels[5] == 200 &&
              png_dec.buffer->pixels[6] == 40 && png_dec.buffer->pixels[7] == 128,
              "PNG RGBA pixel(1,0) alpha preserved");
    }

    // 2x2 opaque RGBA8 -> compact 24-bit RGB PNG + 32-bit BMP
    std::vector<uint8_t> rgb_px = {
        200, 100, 50, 255,   10, 20, 30, 255,
        40, 50, 60, 255,     250, 240, 230, 255,
    };
    auto rgb_src = ktui::ImageBuffer::from_rgba8(2, 2, std::move(rgb_px));
    std::vector<uint8_t> png_rgb_bytes;
    CHECK(kphoto::encode_png_to_memory(*rgb_src, png_rgb_bytes), "PNG RGB (opaque) encoding succeeded");
    auto png_rgb_dec = codecs.decode_memory(png_rgb_bytes, "opaque.png");
    CHECK(png_rgb_dec.ok() && png_rgb_dec.buffer &&
          png_rgb_dec.buffer->pixels[0] == 200 && png_rgb_dec.buffer->pixels[1] == 100 &&
          png_rgb_dec.buffer->pixels[2] == 50,
          "PNG RGB round-trip pixel exact match");

    std::vector<uint8_t> bmp_bytes;
    CHECK(kphoto::encode_bmp_to_memory(*rgb_src, bmp_bytes) && bmp_bytes.size() == 54 + 16,
          "BMP 32-bit encoding succeeded");
    auto bmp_dec = codecs.decode_memory(bmp_bytes, "encoded.bmp");
    CHECK(bmp_dec.ok() && bmp_dec.buffer && bmp_dec.buffer->width == 2 && bmp_dec.buffer->height == 2,
          "BMP round-trip decoded 2x2");
    if (bmp_dec.ok() && bmp_dec.buffer) {
        CHECK(bmp_dec.buffer->pixels[0] == 200 && bmp_dec.buffer->pixels[1] == 100 &&
              bmp_dec.buffer->pixels[2] == 50,
              "BMP top-left pixel exact match");
        CHECK(bmp_dec.buffer->pixels[12] == 250 && bmp_dec.buffer->pixels[13] == 240 &&
              bmp_dec.buffer->pixels[14] == 230,
              "BMP bottom-right pixel exact match");
    }
    CHECK(!bmp_dec.has_alpha, "Opaque BMP auto-detected as has_alpha == false");

#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
    std::vector<uint8_t> jpg_bytes;
    CHECK(kphoto::encode_jpeg_to_memory(*rgb_src, 95, jpg_bytes) && jpg_bytes.size() > 32,
          "JPEG encoding succeeded");
    auto jpg_dec = codecs.decode_memory(jpg_bytes, "encoded.jpg");
    CHECK(jpg_dec.ok() && jpg_dec.original_width == 2 && jpg_dec.original_height == 2 && !jpg_dec.has_alpha,
          "JPEG round-trip decoded 2x2 opaque");
#endif
    std::printf("[PASS] PNG (RGBA + opaque RGB), JPEG & BMP 32-bit encoder round-trip\n");
}

#if defined(KPHOTO_HAS_HEIF_AVIF)
void test_heif_avif_support() {
    CHECK(heif_have_decoder_for_format(heif_compression_HEVC) != 0, "libheif has HEVC (libde265) decoder");
    CHECK(heif_have_decoder_for_format(heif_compression_AV1) != 0, "libheif has AV1 (dav1d) decoder");

    // Verify ISO BMFF magic-byte format detection for HEIC and AVIF
    const uint8_t heic_hdr[16] = {0, 0, 0, 16, 'f', 't', 'y', 'p', 'h', 'e', 'i', 'c', 0, 0, 0, 0};
    const uint8_t avif_hdr[20] = {0, 0, 0, 20, 'f', 't', 'y', 'p', 'm', 'i', 'f', '1', 0, 0, 0, 0, 'a', 'v', 'i', 'f'};
    CHECK(kphoto::detect_image_format(heic_hdr, "heic") == kphoto::ImageFormat::Heif, "HEIC ftyp detected as Heif");
    CHECK(kphoto::detect_image_format(avif_hdr, "avif") == kphoto::ImageFormat::Avif, "AVIF ftyp detected as Avif");
    std::printf("[PASS] libheif HEVC (libde265) & AV1 (dav1d) decoders + ftyp detection\n");
}
#endif

void test_crop_image() {
    auto src = std::make_shared<ktui::ImageBuffer>();
    src->width = 4;
    src->height = 4;
    src->pixels.resize(4u * 4u * 4u);
    for (uint32_t y = 0; y < 4; ++y) {
        for (uint32_t x = 0; x < 4; ++x) {
            const size_t off = (static_cast<size_t>(y) * 4u + x) * 4u;
            src->pixels[off + 0] = static_cast<uint8_t>(x * 50u);
            src->pixels[off + 1] = static_cast<uint8_t>(y * 60u);
            src->pixels[off + 2] = static_cast<uint8_t>(x + y);
            src->pixels[off + 3] = 255u;
        }
    }

    auto cropped = kphoto::crop_image(*src, 1, 2, 2, 2);
    CHECK(cropped && cropped->valid() && cropped->width == 2 && cropped->height == 2,
          "crop_image produced 2x2 buffer");
    if (cropped && cropped->valid()) {
        // (0,0) in cropped == (1,2) in src -> R=50, G=120, B=3
        CHECK(cropped->pixels[0] == 50 && cropped->pixels[1] == 120 && cropped->pixels[2] == 3,
              "crop_image top-left pixel matches (1,2)");
        // (1,1) in cropped == (2,3) in src -> R=100, G=180, B=5
        const size_t br = (1u * 2u + 1u) * 4u;
        CHECK(cropped->pixels[br + 0] == 100 && cropped->pixels[br + 1] == 180 && cropped->pixels[br + 2] == 5,
              "crop_image bottom-right pixel matches (2,3)");
    }

    // Out-of-bounds clamping
    auto clamped = kphoto::crop_image(*src, 3, 3, 10, 10);
    CHECK(clamped && clamped->valid() && clamped->width == 1 && clamped->height == 1,
          "crop_image clamps rect to image bounds");
    std::printf("[PASS] crop_image static & bounds clamping\n");
}

void test_tga_cur_disambiguation_and_fax4(const kphoto::CodecRegistry& codecs) {
    // Uncompressed 32-bit TGA starts with 00 00 02 00 (same 4-byte prefix as Windows .cur!)
    std::vector<uint8_t> tga(18 + 4 * 4 * 4, 0);
    tga[2] = 2;   // Uncompressed true-color
    tga[12] = 4;  // width = 4
    tga[14] = 4;  // height = 4
    tga[16] = 32; // 32 bpp
    tga[17] = 8;  // 8-bit alpha
    // Fill BGRA pixel (B=10, G=20, R=30, A=255)
    for (size_t i = 0; i < 16; ++i) {
        tga[18 + i * 4 + 0] = 10;
        tga[18 + i * 4 + 1] = 20;
        tga[18 + i * 4 + 2] = 30;
        tga[18 + i * 4 + 3] = 255;
    }
    CHECK(kphoto::detect_image_format(tga, "tga") == kphoto::ImageFormat::Tga,
          "32-bit uncompressed TGA not misclassified as CUR");
    auto dec = codecs.decode_memory(tga, "HoverEnemy.tga");
    CHECK(dec.ok() && dec.original_width == 4 && dec.original_height == 4,
          "32-bit uncompressed TGA decoded cleanly");

    // Verify InstallShield .hdr gives clear non-image diagnostic
    const uint8_t isc_hdr[8] = {'I', 'S', 'c', '(', 0x34, 0x08, 0x00, 0x04};
    auto hdr_dec = codecs.decode_memory(isc_hdr, "data1.hdr");
    CHECK(!hdr_dec.ok() && hdr_dec.error_message.find("InstallShield") != std::string::npos,
          "InstallShield .hdr reports clear non-image error");

    // Verify real CCITT Fax4 TIFF if present in build tree
    const char* fax4_path = "D:/KPhoto/build/release/_deps/libtiff-src/test/images/testfax4.tiff";
    if (FILE* f = std::fopen(fax4_path, "rb")) {
        std::fclose(f);
        auto fax = codecs.decode_file(fax4_path);
        CHECK(fax.ok() && fax.original_width > 0 && fax.original_height > 0,
              "testfax4.tiff (CCITT Fax4) decoded cleanly");
    }
    std::printf("[PASS] TGA/CUR disambiguation, InstallShield .hdr check & CCITT Fax4 TIFF\n");
}

void test_fast_gif_codec(const kphoto::CodecRegistry& codecs) {
    // Minimal valid 2-frame 2x2 GIF89a (frame 0: red, frame 1: green with index 0 transparent)
    const uint8_t gif[] = {
        'G','I','F','8','9','a',
        2, 0, 2, 0,             // 2x2
        0x80, 0, 0,             // GCT 2 colors (color 0 = red, color 1 = green)
        255, 0, 0,              // color 0: red
        0, 255, 0,              // color 1: green
        // GCE frame 0: delay 50ms (5 cs), no transparency
        0x21, 0xF9, 0x04, 0x00, 0x05, 0x00, 0x00, 0x00,
        // Image descriptor frame 0 (0,0,2x2)
        0x2C, 0, 0, 0, 0, 2, 0, 2, 0, 0x00,
        0x02,                   // LZW min code size = 2 (clear=4, eoi=5)
        0x02, 0x44, 0x01, 0x00, // 4 pixels of index 0 (4, 0, 0, 0, 0, 5 packed in 3-bit codes -> 0x44, 0x01? let's encode cleanly!)
    };
    (void)gif;
    // Build exact 3-bit LZW stream: clear(4), idx0, idx0, idx0, idx0, eoi(5)
    auto pack_lzw2 = [](std::initializer_list<int> codes) {
        std::vector<uint8_t> out;
        uint32_t bits = 0;
        int nbits = 0;
        for (int c : codes) {
            bits |= (static_cast<uint32_t>(c) << nbits);
            nbits += 3;
            while (nbits >= 8) {
                out.push_back(static_cast<uint8_t>(bits & 0xFFu));
                bits >>= 8;
                nbits -= 8;
            }
        }
        if (nbits > 0) out.push_back(static_cast<uint8_t>(bits & 0xFFu));
        return out;
    };

    std::vector<uint8_t> data = {
        'G','I','F','8','9','a',
        2, 0, 2, 0,
        0x80, 0, 0,
        255, 0, 0,   // idx 0: red
        0, 255, 0,   // idx 1: green
        // Frame 0 GCE: delay=50ms
        0x21, 0xF9, 0x04, 0x00, 0x05, 0x00, 0x00, 0x00,
        0x2C, 0, 0, 0, 0, 2, 0, 2, 0, 0x00,
        0x02
    };
    auto f0_lzw = pack_lzw2({4, 0, 0, 0, 0, 5});
    data.push_back(static_cast<uint8_t>(f0_lzw.size()));
    data.insert(data.end(), f0_lzw.begin(), f0_lzw.end());
    data.push_back(0x00);

    // Frame 1 GCE: delay=80ms, transparent index=0
    const uint8_t f1_hdr[] = {
        0x21, 0xF9, 0x04, 0x01, 0x08, 0x00, 0x00, 0x00,
        0x2C, 0, 0, 0, 0, 2, 0, 2, 0, 0x00,
        0x02
    };
    data.insert(data.end(), std::begin(f1_hdr), std::end(f1_hdr));
    auto f1_lzw = pack_lzw2({4, 0, 1, 1, 0, 5});
    data.push_back(static_cast<uint8_t>(f1_lzw.size()));
    data.insert(data.end(), f1_lzw.begin(), f1_lzw.end());
    data.push_back(0x00);
    data.push_back(0x3B);

    // 1. First-frame-only fast path
    kphoto::DecodeOptions fast_opt{};
    fast_opt.first_frame_only = true;
    auto fast = codecs.decode_memory(data, "anim.gif", fast_opt);
    CHECK(fast.ok() && fast.codec_name == "KPhoto-GIF" && !fast.is_animated(),
          "GifCodec first_frame_only decoded static frame 0");
    if (fast.ok()) {
        CHECK(fast.buffer->pixels[0] == 255 && fast.buffer->pixels[1] == 0 && fast.buffer->pixels[2] == 0,
              "GifCodec frame 0 pixel is red");
    }

    // 2. Streaming animated decode (single canvas + on-demand seek_frame)
    auto full = codecs.decode_memory(data, "anim.gif");
    CHECK(full.ok() && full.is_animated() && full.frame_count() == 2 && full.anim_stream != nullptr,
          "GifCodec opened 2-frame streaming GIF with single canvas");
    if (full.ok() && full.anim_stream && full.frame_count() == 2) {
        CHECK(full.anim_stream->current_delay_ms() == 50, "GifCodec frame 0 delay == 50ms");
        CHECK(full.buffer->pixels[0] == 255 && full.buffer->pixels[1] == 0 && full.buffer->pixels[2] == 0,
              "GifCodec frame 0 pixel is red");
        CHECK(full.anim_stream->seek_frame(1, full.buffer->pixels), "GifCodec seek_frame(1) succeeded");
        CHECK(full.anim_stream->current_delay_ms() == 80, "GifCodec frame 1 delay == 80ms");
        // Pixel (0,0) had transparent index 0 -> keeps red from frame 0
        CHECK(full.buffer->pixels[0] == 255 && full.buffer->pixels[1] == 0 && full.buffer->pixels[2] == 0,
              "GifCodec frame 1 transparent pixel preserves previous canvas");
        // Pixel (1,0) had index 1 -> updated to green
        CHECK(full.buffer->pixels[4] == 0 && full.buffer->pixels[5] == 255 && full.buffer->pixels[6] == 0,
              "GifCodec frame 1 opaque pixel updated to green");
        // Seek back to frame 0
        CHECK(full.anim_stream->seek_frame(0, full.buffer->pixels), "GifCodec seek_frame(0) wrap-around succeeded");
        CHECK(full.buffer->pixels[4] == 255 && full.buffer->pixels[5] == 0 && full.buffer->pixels[6] == 0,
              "GifCodec frame 0 restored cleanly after wrap-around");
    }
    std::printf("[PASS] KPhoto-GIF single-canvas streaming LZW decoder\n");
}

void test_svgz_pcx_wbmp_and_advanced_textures(const kphoto::CodecRegistry& codecs) {
    // 1. SVGZ (gzip-compressed SVG)
#if defined(KPHOTO_HAS_ZLIB)
    {
        const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 32\">"
                                "<style>.r{fill:#ff0000;}</style>"
                                "<rect class=\"r\" width=\"64\" height=\"32\"/></svg>";
        z_stream zs{};
        CHECK(deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK,
              "zlib gzip deflateInit2 succeeded");
        std::vector<uint8_t> svgz(svg.size() + 64);
        zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(svg.data()));
        zs.avail_in = static_cast<uInt>(svg.size());
        zs.next_out = svgz.data();
        zs.avail_out = static_cast<uInt>(svgz.size());
        CHECK(deflate(&zs, Z_FINISH) == Z_STREAM_END, "zlib gzip deflate succeeded");
        svgz.resize(zs.total_out);
        deflateEnd(&zs);

        auto dec = codecs.decode_memory(svgz, "icon.svgz");
        CHECK(dec.ok() && dec.format == kphoto::ImageFormat::Svg &&
              dec.original_width == dec.original_height * 2 && dec.original_width >= 64,
              "SVGZ decompressed & rendered via PlutoSVG with CSS <style> and 2:1 aspect");
#if defined(KPHOTO_HAS_PLUTOSVG)
        if (dec.ok() && dec.buffer && dec.buffer->valid()) {
            CHECK(dec.codec_name == "PlutoSVG", "PlutoSVG codec used for SVG/SVGZ");
            // Verify CSS .r { fill: #ff0000; } was rendered as pure red
            CHECK(dec.buffer->pixels[0] == 255 && dec.buffer->pixels[1] == 0 && dec.buffer->pixels[2] == 0 &&
                  dec.buffer->pixels[3] == 255,
                  "PlutoSVG rendered CSS <style> red rect accurately");
        }
#endif
    }
#endif

    // 2. PCX (2x2 24-bit planar uncompressed)
    {
        std::vector<uint8_t> pcx(128 + 2 * 3 * 2, 0);
        pcx[0] = 0x0A; // magic
        pcx[1] = 5;    // version
        pcx[2] = 0;    // uncompressed
        pcx[3] = 8;    // bpp
        pcx[8] = 1;    // xmax = 1 -> w = 2
        pcx[10] = 1;   // ymax = 1 -> h = 2
        pcx[65] = 3;   // 3 planes (RGB)
        pcx[66] = 2;   // bytes_per_line = 2
        // Row 0: R={200,10}, G={100,20}, B={50,30}
        pcx[128 + 0] = 200; pcx[128 + 1] = 10;
        pcx[128 + 2] = 100; pcx[128 + 3] = 20;
        pcx[128 + 4] = 50;  pcx[128 + 5] = 30;
        auto dec = codecs.decode_memory(pcx, "sample.pcx");
        CHECK(dec.ok() && dec.format == kphoto::ImageFormat::Pcx && dec.original_width == 2 && dec.original_height == 2,
              "PCX 24-bit planar decoded 2x2");
        if (dec.ok()) {
            CHECK(dec.buffer->pixels[0] == 200 && dec.buffer->pixels[1] == 100 && dec.buffer->pixels[2] == 50,
                  "PCX pixel (0,0) RGB exact match");
        }
    }

    // 3. WBMP (Type 0 monochrome 8x2)
    {
        const uint8_t wbmp[] = {
            0x00, 0x00, // Type 0, fixed header 0
            0x08, 0x02, // 8x2
            0xAA,       // row 0: 10101010 (white, black, ...)
            0x55        // row 1: 01010101 (black, white, ...)
        };
        auto dec = codecs.decode_memory(wbmp, "wap.wbmp");
        CHECK(dec.ok() && dec.format == kphoto::ImageFormat::Wbmp && dec.original_width == 8 && dec.original_height == 2,
              "WBMP monochrome decoded 8x2");
        if (dec.ok()) {
            CHECK(dec.buffer->pixels[0] == 255 && dec.buffer->pixels[4] == 0,
                  "WBMP row 0 alternating white/black exact match");
        }
    }

    // 4. DDS DX10 BC7 (Mode 6: 4x4 constant color block)
    {
        std::vector<uint8_t> dds(148 + 16, 0);
        std::memcpy(dds.data(), "DDS ", 4);
        dds[4] = 124; // header size
        dds[12] = 4;  // height = 4
        dds[16] = 4;  // width = 4
        dds[80] = 0x04; // DDPF_FOURCC
        std::memcpy(dds.data() + 84, "DX10", 4);
        dds[128] = 98; // DXGI_FORMAT_BC7_UNORM
        // BC7 Mode 6 block: bit 6 = 1 (0x40), endpoints R0=127,R1=127, G0=64,G1=64, B0=0,B1=0, A0=127,A1=127, P0=1,P1=1
        auto set_bits = [](uint8_t blk[16], int pos, int count, uint32_t val) {
            for (int i = 0; i < count; ++i) {
                if ((val >> i) & 1u) blk[(pos + i) >> 3] |= static_cast<uint8_t>(1u << ((pos + i) & 7));
            }
        };
        uint8_t* blk = dds.data() + 148;
        set_bits(blk, 6, 1, 1);    // mode 6
        set_bits(blk, 7, 7, 127);  // R0
        set_bits(blk, 14, 7, 127); // R1
        set_bits(blk, 21, 7, 64);  // G0
        set_bits(blk, 28, 7, 64);  // G1
        set_bits(blk, 35, 7, 0);   // B0
        set_bits(blk, 42, 7, 0);   // B1
        set_bits(blk, 49, 7, 127); // A0
        set_bits(blk, 56, 7, 127); // A1
        set_bits(blk, 63, 1, 1);   // P0
        set_bits(blk, 64, 1, 1);   // P1
        auto dec = codecs.decode_memory(dds, "bc7.dds");
        CHECK(dec.ok() && dec.original_width == 4 && dec.original_height == 4, "DDS DX10 BC7 decoded 4x4");
        if (dec.ok()) {
            CHECK(dec.buffer->pixels[0] == 255 && dec.buffer->pixels[1] == 129 &&
                  dec.buffer->pixels[2] == 1 && dec.buffer->pixels[3] == 255,
                  "DDS BC7 mode 6 pixel exact match");
        }
    }

    // 5. DDS DX10 BC6H UF16 (Mode 11: 1-subset 10-bit endpoints)
    {
        std::vector<uint8_t> dds(148 + 16, 0);
        std::memcpy(dds.data(), "DDS ", 4);
        dds[4] = 124; dds[12] = 4; dds[16] = 4; dds[80] = 0x04;
        std::memcpy(dds.data() + 84, "DX10", 4);
        dds[128] = 95; // DXGI_FORMAT_BC6H_UF16
        uint8_t* blk = dds.data() + 148;
        blk[0] = static_cast<uint8_t>(3u | (0x07u << 5)); // mode 11 + bright R0
        blk[1] = 0x7F;
        auto dec = codecs.decode_memory(dds, "bc6h.dds");
        CHECK(dec.ok() && dec.original_width == 4 && dec.original_height == 4, "DDS DX10 BC6H UF16 decoded 4x4");
        if (dec.ok()) {
            CHECK(dec.buffer->pixels[0] > 0 && dec.buffer->pixels[3] == 255, "DDS BC6H tone-mapped HDR pixel valid");
        }
    }

    // 6. KTX2 ASTC 4x4 (Void-extent constant color block: RGBA = 220, 120, 40, 255)
    {
        std::vector<uint8_t> ktx2(104 + 16, 0);
        const uint8_t sig[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
        std::memcpy(ktx2.data(), sig, 12);
        auto wr32le = [](uint8_t* p, uint32_t v) {
            p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF;
        };
        wr32le(ktx2.data() + 12, 157); // VK_FORMAT_ASTC_4x4_UNORM_BLOCK
        wr32le(ktx2.data() + 20, 4);   // width
        wr32le(ktx2.data() + 24, 4);   // height
        wr32le(ktx2.data() + 40, 1);   // levelCount
        wr32le(ktx2.data() + 80, 104); // level 0 byteOffset
        wr32le(ktx2.data() + 88, 16);  // level 0 byteLength
        wr32le(ktx2.data() + 96, 16);  // level 0 uncompressedByteLength
        // ASTC void-extent block: bits[0..8] = 0x1FC
        uint8_t* blk = ktx2.data() + 104;
        blk[0] = 0xFC; blk[1] = 0xFD;
        blk[8] = 0; blk[9] = 220;  // R = 220
        blk[10] = 0; blk[11] = 120; // G = 120
        blk[12] = 0; blk[13] = 40;  // B = 40
        blk[14] = 0; blk[15] = 255; // A = 255

        auto dec = codecs.decode_memory(ktx2, "tex.ktx2");
        CHECK(dec.ok() && dec.format == kphoto::ImageFormat::Ktx2 && dec.original_width == 4 && dec.original_height == 4,
              "KTX2 ASTC 4x4 decoded 4x4");
        if (dec.ok()) {
            CHECK(dec.buffer->pixels[0] == 220 && dec.buffer->pixels[1] == 120 &&
                  dec.buffer->pixels[2] == 40 && dec.buffer->pixels[3] == 255,
                  "KTX2 ASTC 4x4 void-extent RGBA exact match");
        }
    }
    std::printf("[PASS] SVGZ, PCX, WBMP, DDS(BC6H/BC7) & KTX2(ASTC 4x4) codecs\n");
}

} // namespace

int main() {
    kphoto::CodecRegistry codecs;
    test_apng(codecs);
#if defined(KPHOTO_HAS_LIBJPEG_TURBO)
    test_jpeg_turbo(codecs);
#endif
    test_multipage_tiff(codecs);
    test_icc_color_management(codecs);
    test_tga_pnm_hdr_psd_dds(codecs);
    test_flip_image();
    test_crop_image();
    test_tga_cur_disambiguation_and_fax4(codecs);
    test_fast_gif_codec(codecs);
    test_svgz_pcx_wbmp_and_advanced_textures(codecs);
    test_image_encoder_roundtrip(codecs);
#if defined(KPHOTO_HAS_HEIF_AVIF)
    test_heif_avif_support();
#endif

    if (g_failures > 0) {
        std::fprintf(stderr, "\nTotal failures: %d\n", g_failures);
        return 1;
    }
    std::printf("\nAll Phase 2 & Phase 3 codec & ICC tests passed!\n");
    return 0;
}
