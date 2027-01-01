#include "texture_codecs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#if defined(KPHOTO_HAS_ZLIB)
#include <zlib.h>
#endif

namespace kphoto {

namespace {

constexpr uint64_t kMaxTexPixels = 64ULL * 1024ULL * 1024ULL;

inline uint16_t rd16le(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

inline uint32_t rd32le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t rd64le(const uint8_t* p) noexcept {
    return static_cast<uint64_t>(rd32le(p)) | (static_cast<uint64_t>(rd32le(p + 4)) << 32);
}

inline uint32_t get_bits128(const uint8_t blk[16], int bit_pos, int count) noexcept {
    if (count <= 0) return 0;
    uint32_t val = 0;
    for (int i = 0; i < count; ++i) {
        const int b = bit_pos + i;
        if (b >= 0 && b < 128) {
            val |= static_cast<uint32_t>((blk[b >> 3] >> (b & 7)) & 1u) << i;
        }
    }
    return val;
}

inline int32_t sign_extend(uint32_t v, int bits) noexcept {
    const int shift = 32 - bits;
    return static_cast<int32_t>(v << shift) >> shift;
}

// ==================== BC1 / BC2 / BC3 / BC4 / BC5 ====================
inline void rgb565_to_rgb8(uint16_t c, uint8_t out[3]) noexcept {
    out[0] = static_cast<uint8_t>((((c >> 11) & 0x1Fu) * 527u + 23u) >> 6);
    out[1] = static_cast<uint8_t>((((c >> 5) & 0x3Fu) * 259u + 33u) >> 6);
    out[2] = static_cast<uint8_t>(((c & 0x1Fu) * 527u + 23u) >> 6);
}

void decode_bc1_color(const uint8_t* blk, uint8_t out[16][4], bool bc1_alpha) noexcept {
    const uint16_t c0 = rd16le(blk);
    const uint16_t c1 = rd16le(blk + 2);
    uint8_t pal[4][4]{};
    rgb565_to_rgb8(c0, pal[0]); pal[0][3] = 255;
    rgb565_to_rgb8(c1, pal[1]); pal[1][3] = 255;

    if (!bc1_alpha || c0 > c1) {
        for (int i = 0; i < 3; ++i) {
            pal[2][i] = static_cast<uint8_t>((2 * pal[0][i] + pal[1][i] + 1) / 3);
            pal[3][i] = static_cast<uint8_t>((pal[0][i] + 2 * pal[1][i] + 1) / 3);
        }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int i = 0; i < 3; ++i) {
            pal[2][i] = static_cast<uint8_t>((pal[0][i] + pal[1][i]) / 2);
            pal[3][i] = 0;
        }
        pal[2][3] = 255;
        pal[3][3] = 0;
    }

    const uint32_t bits = rd32le(blk + 4);
    for (int i = 0; i < 16; ++i) {
        std::memcpy(out[i], pal[(bits >> (i * 2)) & 3u], 4);
    }
}

void decode_bc4_channel(const uint8_t* blk, uint8_t out[16], bool is_signed) noexcept {
    uint8_t lut[8];
    if (!is_signed) {
        lut[0] = blk[0];
        lut[1] = blk[1];
        if (lut[0] > lut[1]) {
            for (int i = 1; i <= 6; ++i) lut[i + 1] = static_cast<uint8_t>(((7 - i) * lut[0] + i * lut[1] + 3) / 7);
        } else {
            for (int i = 1; i <= 4; ++i) lut[i + 1] = static_cast<uint8_t>(((5 - i) * lut[0] + i * lut[1] + 2) / 5);
            lut[6] = 0;
            lut[7] = 255;
        }
    } else {
        const int s0 = static_cast<int8_t>(blk[0]);
        const int s1 = static_cast<int8_t>(blk[1]);
        auto to_u8 = [](int s) -> uint8_t {
            return static_cast<uint8_t>(std::clamp(s + 128, 0, 255));
        };
        lut[0] = to_u8(s0);
        lut[1] = to_u8(s1);
        if (s0 > s1) {
            for (int i = 1; i <= 6; ++i) lut[i + 1] = to_u8(((7 - i) * s0 + i * s1) / 7);
        } else {
            for (int i = 1; i <= 4; ++i) lut[i + 1] = to_u8(((5 - i) * s0 + i * s1) / 5);
            lut[6] = 0;
            lut[7] = 255;
        }
    }

    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= static_cast<uint64_t>(blk[2 + i]) << (i * 8);
    for (int i = 0; i < 16; ++i) out[i] = lut[(bits >> (i * 3)) & 7u];
}

void decode_bc3_block(const uint8_t* blk, uint8_t out[16][4]) noexcept {
    decode_bc1_color(blk + 8, out, false);
    uint8_t alpha[16];
    decode_bc4_channel(blk, alpha, false);
    for (int i = 0; i < 16; ++i) out[i][3] = alpha[i];
}

void decode_bc2_block(const uint8_t* blk, uint8_t out[16][4]) noexcept {
    decode_bc1_color(blk + 8, out, false);
    for (int i = 0; i < 16; ++i) {
        const uint8_t a4 = (blk[i / 2] >> ((i & 1) * 4)) & 0x0Fu;
        out[i][3] = static_cast<uint8_t>(a4 * 17u);
    }
}

void decode_bc4_block(const uint8_t* blk, uint8_t out[16][4], bool is_signed) noexcept {
    uint8_t ch[16];
    decode_bc4_channel(blk, ch, is_signed);
    for (int i = 0; i < 16; ++i) {
        out[i][0] = out[i][1] = out[i][2] = ch[i];
        out[i][3] = 255;
    }
}

void decode_bc5_block(const uint8_t* blk, uint8_t out[16][4], bool is_signed) noexcept {
    uint8_t ch0[16], ch1[16];
    decode_bc4_channel(blk, ch0, is_signed);
    decode_bc4_channel(blk + 8, ch1, is_signed);
    for (int i = 0; i < 16; ++i) {
        out[i][0] = ch0[i];
        out[i][1] = ch1[i];
        out[i][2] = 0;
        out[i][3] = 255;
    }
}

// ==================== Shared BC6H / BC7 Partition & Weight Tables ====================
// Standard 64-entry 2-subset partition table (16 pixels x 1 bit = uint16_t)
static constexpr uint16_t kPart2[64] = {
    0xCCCC, 0x8888, 0xEEEE, 0xECC8, 0xC880, 0xFEEC, 0xFEC8, 0xEC80,
    0xC800, 0xFFEC, 0xFE80, 0xE800, 0xFFE8, 0xFF00, 0xFFF0, 0xF000,
    0xF710, 0x008E, 0x7100, 0x08CE, 0x008C, 0x7310, 0x3100, 0x8CCE,
    0x088C, 0x3110, 0x6666, 0x366C, 0x17E8, 0x0FF0, 0x718E, 0x399C,
    0xAAAA, 0xF0F0, 0x5A5A, 0x33CC, 0x3C3C, 0x55AA, 0x9696, 0xA55A,
    0x73CE, 0x13C8, 0x324C, 0x3BDC, 0x6996, 0xC33C, 0x9966, 0x0660,
    0x0272, 0x04E4, 0x4E40, 0x2720, 0xC936, 0x936C, 0x39C6, 0x639C,
    0x9336, 0x9CC6, 0x817E, 0xE718, 0xCCF0, 0x0FCC, 0x7744, 0xEE22
};

// Standard 64-entry 3-subset partition table (16 pixels x 2 bits = uint32_t)
static constexpr uint32_t kPart3[64] = {
    0xAA685050, 0x6A5A5040, 0x5A5A4200, 0x5450A0A8, 0xA5A50000, 0xA0A05050, 0x5555A0A0, 0x5A5A5050,
    0xAA550000, 0xAA555500, 0xAAAA5500, 0x90909090, 0x94949494, 0xA4A4A4A4, 0xA9A59450, 0x2A0A4250,
    0xA5945040, 0x0A425054, 0xA5A5A500, 0x55A0A0A0, 0xA8A85454, 0x6A6A4040, 0xA4A45000, 0x1A1A0500,
    0x0050A4A4, 0xAAA59090, 0x14696914, 0x69691400, 0xA08585A0, 0xAA821414, 0x50A4A450, 0x6A5A0200,
    0xA9A58000, 0x5090A0A8, 0xA8A09050, 0x24242424, 0x00AA5500, 0x24924924, 0x24499224, 0x50A50A50,
    0x500AA550, 0xAAAA4444, 0x66660000, 0xA5A0A5A0, 0x50A050A0, 0x69286928, 0x44AAAA44, 0x66666600,
    0xAA444444, 0x54A854A8, 0x95809580, 0x96969600, 0xA85454A8, 0x80959580, 0xAA141414, 0x96960000,
    0xAAAA1414, 0xA05050A0, 0xA0A5A5A0, 0x96000000, 0x40804080, 0xA9A8A9A8, 0xAAAAAA44, 0x2A4A5254
};

static constexpr uint8_t kAnchor2[64] = {
    15,15,15,15,15,15,15,15,15,15,15,15,15,15,15,15,
    15, 2, 8, 2, 2, 8, 8,15, 2, 8, 2, 2, 8, 8, 2, 2,
    15,15, 6, 8, 2, 8,15,15, 2, 8, 2, 2, 2,15,15, 6,
     6, 2, 6, 8,15,15, 2, 2,15,15,15,15,15, 2, 2,15
};

static constexpr uint8_t kAnchor3a[64] = {
     3, 3,15,15, 8, 3,15,15, 8, 8, 6, 6, 6, 5, 3, 3,
     3, 3, 8,15, 3, 3, 6,10, 5, 8, 8, 6, 8, 5,15,15,
     8,15, 3, 5, 6,10, 8,15,15, 3,15, 5,15,15,15,15,
     3,15, 5, 5, 5, 8, 5,10, 5,10, 8,13,15,12, 3, 3
};

static constexpr uint8_t kAnchor3b[64] = {
    15, 8, 8, 3,15,15, 3, 8,15,15,15,15,15,15,15, 8,
    15, 8,15, 3,15, 8,15, 8, 3,15, 6,10,15,15,10, 8,
    15, 3,15,10,10, 8, 9,10, 6,15, 8,15, 3, 6, 6, 8,
    15, 3,15,15,15,15,15,15,15,15,15,15, 3,15,15, 8
};

static constexpr uint8_t kWeights2[4] = {0, 21, 43, 64};
static constexpr uint8_t kWeights3[8] = {0, 9, 18, 27, 37, 46, 55, 64};
static constexpr uint8_t kWeights4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

inline uint8_t interp64(int a, int b, int w) noexcept {
    return static_cast<uint8_t>((a * (64 - w) + b * w + 32) >> 6);
}

// ==================== BC7 Decoder (All 8 Modes: 0..7) ====================
void decode_bc7_block(const uint8_t blk[16], uint8_t out[16][4]) noexcept {
    int mode = 0;
    while (mode < 8 && ((blk[0] >> mode) & 1u) == 0u) ++mode;
    if (mode >= 8) {
        std::memset(out, 0, 64);
        return;
    }

    struct ModeInfo {
        uint8_t ns, pb, rb, isb, cb, ab, epb, spb, ib, ib2;
    };
    static constexpr ModeInfo kModes[8] = {
        // ns, pb, rb, isb, cb, ab, epb, spb, ib, ib2
        {3, 4, 0, 0, 4, 0, 1, 0, 3, 0}, // mode 0
        {2, 6, 0, 0, 6, 0, 0, 1, 3, 0}, // mode 1
        {3, 6, 0, 0, 5, 0, 0, 0, 2, 0}, // mode 2
        {2, 6, 0, 0, 7, 0, 1, 0, 2, 0}, // mode 3
        {1, 0, 2, 1, 5, 6, 0, 0, 2, 3}, // mode 4
        {1, 0, 2, 0, 7, 8, 0, 0, 2, 2}, // mode 5
        {1, 0, 0, 0, 7, 7, 1, 0, 4, 0}, // mode 6
        {2, 6, 0, 0, 5, 5, 1, 0, 2, 0}, // mode 7
    };

    const ModeInfo m = kModes[mode];
    int bit = mode + 1;
    const uint32_t part = get_bits128(blk, bit, m.pb); bit += m.pb;
    const uint32_t rot = get_bits128(blk, bit, m.rb); bit += m.rb;
    const uint32_t isel = get_bits128(blk, bit, m.isb); bit += m.isb;

    const int n_ep = m.ns * 2;
    uint8_t ep[6][4]{}; // up to 3 subsets x 2 endpoints x RGBA

    for (int ch = 0; ch < 3; ++ch) {
        for (int i = 0; i < n_ep; ++i) {
            ep[i][ch] = static_cast<uint8_t>(get_bits128(blk, bit, m.cb));
            bit += m.cb;
        }
    }
    if (m.ab > 0) {
        for (int i = 0; i < n_ep; ++i) {
            ep[i][3] = static_cast<uint8_t>(get_bits128(blk, bit, m.ab));
            bit += m.ab;
        }
    } else {
        for (int i = 0; i < n_ep; ++i) ep[i][3] = 255;
    }

    int cb_eff = m.cb;
    int ab_eff = m.ab;
    if (m.epb > 0) {
        for (int i = 0; i < n_ep; ++i) {
            const uint8_t p = static_cast<uint8_t>(get_bits128(blk, bit, 1));
            ++bit;
            for (int ch = 0; ch < 3; ++ch) ep[i][ch] = static_cast<uint8_t>((ep[i][ch] << 1) | p);
            if (m.ab > 0) ep[i][3] = static_cast<uint8_t>((ep[i][3] << 1) | p);
        }
        cb_eff += 1;
        if (m.ab > 0) ab_eff += 1;
    } else if (m.spb > 0) {
        for (int s = 0; s < m.ns; ++s) {
            const uint8_t p = static_cast<uint8_t>(get_bits128(blk, bit, 1));
            ++bit;
            for (int e = 0; e < 2; ++e) {
                for (int ch = 0; ch < 3; ++ch) ep[s * 2 + e][ch] = static_cast<uint8_t>((ep[s * 2 + e][ch] << 1) | p);
            }
        }
        cb_eff += 1;
    }

    // Expand endpoints to 8 bits
    for (int i = 0; i < n_ep; ++i) {
        for (int ch = 0; ch < 3; ++ch) {
            const uint8_t v = ep[i][ch];
            ep[i][ch] = static_cast<uint8_t>((v << (8 - cb_eff)) | (v >> (2 * cb_eff - 8)));
        }
        if (m.ab > 0) {
            const uint8_t v = ep[i][3];
            ep[i][3] = static_cast<uint8_t>((v << (8 - ab_eff)) | (v >> (2 * ab_eff - 8)));
        }
    }

    // Read primary indices (and secondary indices for modes 4 & 5)
    uint8_t idx1[16]{};
    uint8_t idx2[16]{};
    for (int i = 0; i < 16; ++i) {
        bool is_anchor = (i == 0);
        if (m.ns == 2 && i == kAnchor2[part & 63u]) is_anchor = true;
        if (m.ns == 3 && (i == kAnchor3a[part & 63u] || i == kAnchor3b[part & 63u])) is_anchor = true;
        const int bits = is_anchor ? (m.ib - 1) : m.ib;
        idx1[i] = static_cast<uint8_t>(get_bits128(blk, bit, bits));
        bit += bits;
    }
    if (m.ib2 > 0) {
        for (int i = 0; i < 16; ++i) {
            const int bits = (i == 0) ? (m.ib2 - 1) : m.ib2;
            idx2[i] = static_cast<uint8_t>(get_bits128(blk, bit, bits));
            bit += bits;
        }
    }

    auto weight_for = [](uint8_t idx, int ib) -> uint8_t {
        if (ib == 2) return kWeights2[idx & 3u];
        if (ib == 3) return kWeights3[idx & 7u];
        return kWeights4[idx & 15u];
    };

    for (int i = 0; i < 16; ++i) {
        int subset = 0;
        if (m.ns == 2) subset = (kPart2[part & 63u] >> i) & 1u;
        else if (m.ns == 3) subset = (kPart3[part & 63u] >> (i * 2)) & 3u;
        if (subset >= m.ns) subset = 0;

        const uint8_t* e0 = ep[subset * 2 + 0];
        const uint8_t* e1 = ep[subset * 2 + 1];

        uint8_t wc = 0, wa = 0;
        if (m.ib2 == 0) {
            wc = wa = weight_for(idx1[i], m.ib);
        } else if (isel == 0) {
            wc = weight_for(idx1[i], m.ib);
            wa = weight_for(idx2[i], m.ib2);
        } else {
            wc = weight_for(idx2[i], m.ib2);
            wa = weight_for(idx1[i], m.ib);
        }

        uint8_t px[4];
        px[0] = interp64(e0[0], e1[0], wc);
        px[1] = interp64(e0[1], e1[1], wc);
        px[2] = interp64(e0[2], e1[2], wc);
        px[3] = (m.ab > 0) ? interp64(e0[3], e1[3], wa) : 255u;

        if (rot == 1) std::swap(px[3], px[0]);
        else if (rot == 2) std::swap(px[3], px[1]);
        else if (rot == 3) std::swap(px[3], px[2]);

        std::memcpy(out[i], px, 4);
    }
}

// ==================== BC6H Decoder (UF16 & SF16, All 14 Modes) ====================
inline float bc6h_f16_to_float(uint16_t h) noexcept {
    const uint32_t sign = (h >> 15) & 1u;
    const uint32_t exp = (h >> 10) & 0x1Fu;
    const uint32_t mant = h & 0x3FFu;
    float v = 0.0f;
    if (exp == 0) {
        v = std::ldexp(static_cast<float>(mant), -24);
    } else if (exp == 31) {
        v = 65504.0f;
    } else {
        v = std::ldexp(static_cast<float>(1024u + mant), static_cast<int>(exp) - 25);
    }
    return sign ? -v : v;
}

inline uint8_t hdr_linear_to_srgb8(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0u;
    const float tm = v / (1.0f + v); // Reinhard tone mapping
    const float srgb = (tm <= 0.0031308f) ? (tm * 12.92f) : (1.055f * std::pow(tm, 1.0f / 2.4f) - 0.055f);
    return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(srgb * 255.0f)), 0, 255));
}

int32_t bc6h_unquantize(int32_t val, int bits, bool is_signed) noexcept {
    if (!is_signed) {
        if (bits >= 15) return val;
        if (val == 0) return 0;
        if (val == ((1 << bits) - 1)) return 0xFFFF;
        return ((val << 16) + 0x8000) >> bits;
    }
    bool neg = false;
    if (bits >= 16) return val;
    if (val < 0) {
        neg = true;
        val = -val;
    }
    int32_t uq = 0;
    if (val == 0) uq = 0;
    else if (val >= ((1 << (bits - 1)) - 1)) uq = 0x7FFF;
    else uq = ((val << 15) + 0x4000) >> (bits - 1);
    return neg ? -uq : uq;
}

uint16_t bc6h_finish_unquantize(int32_t comp, bool is_signed) noexcept {
    if (!is_signed) {
        return static_cast<uint16_t>((comp * 31) >> 6);
    }
    comp = (comp < 0) ? -((-comp * 31) >> 5) : ((comp * 31) >> 5);
    int32_t s = 0;
    if (comp < 0) {
        s = 0x8000;
        comp = -comp;
    }
    return static_cast<uint16_t>(s | std::min<int32_t>(comp, 0x7BFF));
}

void decode_bc6h_block(const uint8_t blk[16], uint8_t out[16][4], bool is_signed) noexcept {
    const uint32_t mode2 = get_bits128(blk, 0, 2);
    const uint32_t mode5 = get_bits128(blk, 0, 5);

    auto gb = [&](int pos, int n) -> uint32_t { return get_bits128(blk, pos, n); };
    auto gb_rev = [&](int pos, int n) -> uint32_t {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i) v |= gb(pos + i, 1) << (n - 1 - i);
        return v;
    };

    int ep_bits = 0;
    int delta_bits[3] = {0, 0, 0};
    bool transformed = true;
    bool two_subset = true;
    int32_t ep[4][3]{}; // [0..3][R,G,B]

    if (mode2 == 0) { // Mode 1: 10, 5,5,5
        ep_bits = 10; delta_bits[0] = delta_bits[1] = delta_bits[2] = 5;
        ep[0][0] = gb(5, 10); ep[0][1] = gb(15, 10); ep[0][2] = gb(25, 10);
        ep[1][0] = gb(35, 5); ep[1][1] = gb(45, 5);  ep[1][2] = gb(55, 5);
        ep[2][0] = gb(65, 5); ep[2][1] = gb(41, 4) | (gb(2, 1) << 4); ep[2][2] = gb(61, 4) | (gb(3, 1) << 4);
        ep[3][0] = gb(71, 5); ep[3][1] = gb(51, 4) | (gb(40, 1) << 4); ep[3][2] = gb(50, 1) | (gb(60, 1) << 1) | (gb(70, 1) << 2) | (gb(76, 1) << 3) | (gb(4, 1) << 4);
    } else if (mode2 == 1) { // Mode 2: 7, 6,6,6
        ep_bits = 7; delta_bits[0] = delta_bits[1] = delta_bits[2] = 6;
        ep[0][0] = gb(5, 7);  ep[0][1] = gb(15, 7);  ep[0][2] = gb(25, 7);
        ep[1][0] = gb(35, 6); ep[1][1] = gb(45, 6);  ep[1][2] = gb(55, 6);
        ep[2][0] = gb(65, 6); ep[2][1] = gb(41, 4) | (gb(24, 1) << 4) | (gb(2, 1) << 5);
        ep[2][2] = gb(61, 4) | (gb(14, 1) << 4) | (gb(22, 1) << 5);
        ep[3][0] = gb(71, 6); ep[3][1] = gb(51, 4) | (gb(3, 2) << 4);
        ep[3][2] = gb(12, 2) | (gb(23, 1) << 2) | (gb(32, 1) << 3) | (gb(34, 1) << 4) | (gb(33, 1) << 5);
    } else if (mode5 == 2) { // Mode 3: 11, 5,4,4
        ep_bits = 11; delta_bits[0] = 5; delta_bits[1] = 4; delta_bits[2] = 4;
        ep[0][0] = gb(5, 10) | (gb(40, 1) << 10);
        ep[0][1] = gb(15, 10) | (gb(49, 1) << 10);
        ep[0][2] = gb(25, 10) | (gb(59, 1) << 10);
        ep[1][0] = gb(35, 5); ep[1][1] = gb(45, 4); ep[1][2] = gb(55, 4);
        ep[2][0] = gb(65, 5); ep[2][1] = gb(41, 4); ep[2][2] = gb(61, 4);
        ep[3][0] = gb(71, 5); ep[3][1] = gb(51, 4); ep[3][2] = gb(50, 1) | (gb(60, 1) << 1) | (gb(70, 1) << 2) | (gb(76, 1) << 3);
    } else if (mode5 == 6) { // Mode 4: 11, 4,5,4
        ep_bits = 11; delta_bits[0] = 4; delta_bits[1] = 5; delta_bits[2] = 4;
        ep[0][0] = gb(5, 10) | (gb(39, 1) << 10);
        ep[0][1] = gb(15, 10) | (gb(50, 1) << 10);
        ep[0][2] = gb(25, 10) | (gb(59, 1) << 10);
        ep[1][0] = gb(35, 4); ep[1][1] = gb(45, 5); ep[1][2] = gb(55, 4);
        ep[2][0] = gb(65, 4); ep[2][1] = gb(41, 4) | (gb(75, 1) << 4); ep[2][2] = gb(61, 4);
        ep[3][0] = gb(71, 4); ep[3][1] = gb(51, 4) | (gb(40, 1) << 4);
        ep[3][2] = gb(69, 1) | (gb(60, 1) << 1) | (gb(70, 1) << 2) | (gb(76, 1) << 3);
    } else if (mode5 == 10) { // Mode 5: 11, 4,4,5
        ep_bits = 11; delta_bits[0] = 4; delta_bits[1] = 4; delta_bits[2] = 5;
        ep[0][0] = gb(5, 10) | (gb(39, 1) << 10);
        ep[0][1] = gb(15, 10) | (gb(49, 1) << 10);
        ep[0][2] = gb(25, 10) | (gb(60, 1) << 10);
        ep[1][0] = gb(35, 4); ep[1][1] = gb(45, 4); ep[1][2] = gb(55, 5);
        ep[2][0] = gb(65, 4); ep[2][1] = gb(41, 4); ep[2][2] = gb(61, 4) | (gb(40, 1) << 4);
        ep[3][0] = gb(71, 4); ep[3][1] = gb(51, 4);
        ep[3][2] = gb(50, 1) | (gb(69, 1) << 1) | (gb(70, 1) << 2) | (gb(76, 1) << 3) | (gb(75, 1) << 4);
    } else if (mode5 == 14) { // Mode 6: 9, 5,5,5
        ep_bits = 9; delta_bits[0] = delta_bits[1] = delta_bits[2] = 5;
        ep[0][0] = gb(5, 9); ep[0][1] = gb(15, 9); ep[0][2] = gb(25, 9);
        ep[1][0] = gb(35, 5); ep[1][1] = gb(45, 5); ep[1][2] = gb(55, 5);
        ep[2][0] = gb(65, 5); ep[2][1] = gb(41, 4) | (gb(24, 1) << 4); ep[2][2] = gb(61, 4) | (gb(14, 1) << 4);
        ep[3][0] = gb(71, 5); ep[3][1] = gb(51, 4) | (gb(40, 1) << 4);
        ep[3][2] = gb(50, 1) | (gb(60, 1) << 1) | (gb(70, 1) << 2) | (gb(76, 1) << 3) | (gb(34, 1) << 4);
    } else if (mode5 == 18) { // Mode 7: 8, 6,5,5
        ep_bits = 8; delta_bits[0] = 6; delta_bits[1] = 5; delta_bits[2] = 5;
        ep[0][0] = gb(5, 8); ep[0][1] = gb(15, 8); ep[0][2] = gb(25, 8);
        ep[1][0] = gb(35, 6); ep[1][1] = gb(45, 5); ep[1][2] = gb(55, 5);
        ep[2][0] = gb(65, 6); ep[2][1] = gb(41, 4) | (gb(24, 1) << 4); ep[2][2] = gb(61, 4) | (gb(14, 1) << 4);
        ep[3][0] = gb(71, 6); ep[3][1] = gb(51, 4) | (gb(13, 1) << 4);
        ep[3][2] = gb(50, 1) | (gb(60, 1) << 1) | (gb(23, 1) << 2) | (gb(33, 1) << 3) | (gb(34, 1) << 4);
    } else if (mode5 == 22) { // Mode 8: 8, 5,6,5
        ep_bits = 8; delta_bits[0] = 5; delta_bits[1] = 6; delta_bits[2] = 5;
        ep[0][0] = gb(5, 8); ep[0][1] = gb(15, 8); ep[0][2] = gb(25, 8);
        ep[1][0] = gb(35, 5); ep[1][1] = gb(45, 6); ep[1][2] = gb(55, 5);
        ep[2][0] = gb(65, 5); ep[2][1] = gb(41, 4) | (gb(24, 1) << 4) | (gb(23, 1) << 5); ep[2][2] = gb(61, 4) | (gb(14, 1) << 4);
        ep[3][0] = gb(71, 5); ep[3][1] = gb(51, 4) | (gb(40, 1) << 4) | (gb(33, 1) << 5);
        ep[3][2] = gb(13, 1) | (gb(60, 1) << 1) | (gb(70, 1) << 2) | (gb(76, 1) << 3) | (gb(34, 1) << 4);
    } else if (mode5 == 26) { // Mode 9: 8, 5,5,6
        ep_bits = 8; delta_bits[0] = 5; delta_bits[1] = 5; delta_bits[2] = 6;
        ep[0][0] = gb(5, 8); ep[0][1] = gb(15, 8); ep[0][2] = gb(25, 8);
        ep[1][0] = gb(35, 5); ep[1][1] = gb(45, 5); ep[1][2] = gb(55, 6);
        ep[2][0] = gb(65, 5); ep[2][1] = gb(41, 4) | (gb(24, 1) << 4); ep[2][2] = gb(61, 4) | (gb(14, 1) << 4) | (gb(23, 1) << 5);
        ep[3][0] = gb(71, 5); ep[3][1] = gb(51, 4) | (gb(40, 1) << 4);
        ep[3][2] = gb(50, 1) | (gb(13, 1) << 1) | (gb(70, 1) << 2) | (gb(76, 1) << 3) | (gb(34, 1) << 4) | (gb(33, 1) << 5);
    } else if (mode5 == 30) { // Mode 10: 6, 6,6,6 untransformed
        ep_bits = 6; transformed = false;
        ep[0][0] = gb(5, 6); ep[0][1] = gb(15, 6); ep[0][2] = gb(25, 6);
        ep[1][0] = gb(35, 6); ep[1][1] = gb(45, 6); ep[1][2] = gb(55, 6);
        ep[2][0] = gb(65, 6); ep[2][1] = gb(41, 4) | (gb(24, 1) << 4) | (gb(21, 1) << 5);
        ep[2][2] = gb(61, 4) | (gb(14, 1) << 4) | (gb(22, 1) << 5);
        ep[3][0] = gb(71, 6); ep[3][1] = gb(51, 4) | (gb(11, 1) << 4) | (gb(31, 1) << 5);
        ep[3][2] = gb(12, 2) | (gb(23, 1) << 2) | (gb(32, 1) << 3) | (gb(34, 1) << 4) | (gb(33, 1) << 5);
    } else if (mode5 == 3) { // Mode 11: 1-subset 10, 10,10,10 untransformed
        ep_bits = 10; transformed = false; two_subset = false;
        ep[0][0] = gb(5, 10); ep[0][1] = gb(15, 10); ep[0][2] = gb(25, 10);
        ep[1][0] = gb(35, 10); ep[1][1] = gb(45, 10); ep[1][2] = gb(55, 10);
    } else if (mode5 == 7) { // Mode 12: 1-subset 11, 9,9,9
        ep_bits = 11; delta_bits[0] = delta_bits[1] = delta_bits[2] = 9; two_subset = false;
        ep[0][0] = gb(5, 10) | (gb(44, 1) << 10);
        ep[0][1] = gb(15, 10) | (gb(54, 1) << 10);
        ep[0][2] = gb(25, 10) | (gb(64, 1) << 10);
        ep[1][0] = gb(35, 9); ep[1][1] = gb(45, 9); ep[1][2] = gb(55, 9);
    } else if (mode5 == 11) { // Mode 13: 1-subset 12, 8,8,8
        ep_bits = 12; delta_bits[0] = delta_bits[1] = delta_bits[2] = 8; two_subset = false;
        ep[0][0] = gb(5, 10) | (gb_rev(43, 2) << 10);
        ep[0][1] = gb(15, 10) | (gb_rev(53, 2) << 10);
        ep[0][2] = gb(25, 10) | (gb_rev(63, 2) << 10);
        ep[1][0] = gb(35, 8); ep[1][1] = gb(45, 8); ep[1][2] = gb(55, 8);
    } else if (mode5 == 15) { // Mode 14: 1-subset 16, 4,4,4
        ep_bits = 16; delta_bits[0] = delta_bits[1] = delta_bits[2] = 4; two_subset = false;
        ep[0][0] = gb(5, 10) | (gb_rev(39, 6) << 10);
        ep[0][1] = gb(15, 10) | (gb_rev(49, 6) << 10);
        ep[0][2] = gb(25, 10) | (gb_rev(59, 6) << 10);
        ep[1][0] = gb(35, 4); ep[1][1] = gb(45, 4); ep[1][2] = gb(55, 4);
    } else {
        std::memset(out, 0, 64);
        return;
    }

    const int n_ep = two_subset ? 4 : 2;
    if (is_signed) {
        for (int c = 0; c < 3; ++c) ep[0][c] = sign_extend(static_cast<uint32_t>(ep[0][c]), ep_bits);
    }
    if (transformed) {
        const int32_t mask = (1 << ep_bits) - 1;
        for (int e = 1; e < n_ep; ++e) {
            for (int c = 0; c < 3; ++c) {
                const int32_t d = sign_extend(static_cast<uint32_t>(ep[e][c]), delta_bits[c]);
                ep[e][c] = (ep[0][c] + d) & mask;
                if (is_signed) ep[e][c] = sign_extend(static_cast<uint32_t>(ep[e][c]), ep_bits);
            }
        }
    } else if (is_signed) {
        for (int e = 1; e < n_ep; ++e) {
            for (int c = 0; c < 3; ++c) ep[e][c] = sign_extend(static_cast<uint32_t>(ep[e][c]), ep_bits);
        }
    }

    for (int e = 0; e < n_ep; ++e) {
        for (int c = 0; c < 3; ++c) ep[e][c] = bc6h_unquantize(ep[e][c], ep_bits, is_signed);
    }

    const uint32_t part = two_subset ? gb(77, 5) : 0u;
    int bit = two_subset ? 82 : 65;
    const int ib = two_subset ? 3 : 4;

    for (int i = 0; i < 16; ++i) {
        const bool is_anchor = (i == 0) || (two_subset && i == kAnchor2[part & 31u]);
        const int nbits = is_anchor ? (ib - 1) : ib;
        const uint32_t idx = gb(bit, nbits);
        bit += nbits;
        const int w = two_subset ? kWeights3[idx & 7u] : kWeights4[idx & 15u];
        const int subset = two_subset ? ((kPart2[part & 31u] >> i) & 1u) : 0;

        for (int c = 0; c < 3; ++c) {
            const int32_t e0 = ep[subset * 2 + 0][c];
            const int32_t e1 = ep[subset * 2 + 1][c];
            const int32_t interp = ((64 - w) * e0 + w * e1 + 32) >> 6;
            const uint16_t f16 = bc6h_finish_unquantize(interp, is_signed);
            out[i][c] = hdr_linear_to_srgb8(bc6h_f16_to_float(f16));
        }
        out[i][3] = 255;
    }
}

// ==================== ASTC 2D LDR Decoder (4x4 .. 12x12) ====================
namespace astc {

struct BiseRange {
    uint8_t bits;
    uint8_t trits;
    uint8_t quints;
};

// ASTC range index 0..20 -> (bits, trits, quints)
static constexpr BiseRange kBiseTable[21] = {
    {1,0,0}, {0,1,0}, {2,0,0}, {0,0,1}, {1,1,0}, {3,0,0}, {1,0,1},
    {2,1,0}, {4,0,0}, {2,0,1}, {3,1,0}, {5,0,0}, {3,0,1}, {4,1,0},
    {6,0,0}, {4,0,1}, {5,1,0}, {7,0,0}, {5,0,1}, {6,1,0}, {8,0,0},
};

inline int bise_bit_count(int count, int range_idx) noexcept {
    if (range_idx < 0 || range_idx > 20 || count <= 0) return 0;
    const auto r = kBiseTable[range_idx];
    return count * r.bits + ((count * 8 * r.trits + 4) / 5) + ((count * 7 * r.quints + 2) / 3);
}

void decode_trit_block(uint8_t T, uint8_t t[5]) noexcept {
    uint8_t C = 0;
    if (((T >> 2) & 7u) == 7u) {
        C = static_cast<uint8_t>(((T >> 5) & 7u) << 2 | (T & 3u));
        t[4] = t[3] = 2;
    } else {
        C = static_cast<uint8_t>(T & 0x1Fu);
        if (((T >> 5) & 3u) == 3u) {
            t[4] = 2;
            t[3] = static_cast<uint8_t>((T >> 7) & 1u);
        } else {
            t[4] = static_cast<uint8_t>((T >> 7) & 1u);
            t[3] = static_cast<uint8_t>((T >> 5) & 3u);
        }
    }
    if ((C & 3u) == 3u) {
        t[2] = 2;
        t[1] = static_cast<uint8_t>((C >> 4) & 1u);
        t[0] = static_cast<uint8_t>(((C >> 3) & 1u) << 1 | ((C >> 2) & 1u));
    } else if (((C >> 2) & 3u) == 3u) {
        t[2] = 2;
        t[1] = 2;
        t[0] = static_cast<uint8_t>(C & 3u);
    } else {
        t[2] = static_cast<uint8_t>((C >> 4) & 1u);
        t[1] = static_cast<uint8_t>((C >> 2) & 3u);
        t[0] = static_cast<uint8_t>(C & 3u);
    }
}

void decode_quint_block(uint8_t Q, uint8_t q[3]) noexcept {
    uint8_t C = 0;
    if (((Q >> 1) & 3u) == 3u && ((Q >> 5) & 3u) == 0u) {
        q[2] = static_cast<uint8_t>(((Q & 1u) << 2) | ((((~Q) >> 3) & 3u)));
        q[1] = q[0] = 4;
        return;
    }
    if (((Q >> 1) & 3u) == 3u) {
        q[2] = 4;
        C = static_cast<uint8_t>((((Q >> 3) & 3u) << 3) | ((((~Q) >> 5) & 3u) << 1) | (Q & 1u));
    } else {
        q[2] = static_cast<uint8_t>((Q >> 5) & 3u);
        C = static_cast<uint8_t>(Q & 0x1Fu);
    }
    if ((C & 7u) == 5u) {
        q[1] = 4;
        q[0] = static_cast<uint8_t>((C >> 3) & 3u);
    } else {
        q[1] = static_cast<uint8_t>((C >> 3) & 3u);
        q[0] = static_cast<uint8_t>(C & 7u);
    }
}

void decode_bise(const uint8_t blk[16], int bit_offset, int count, int range_idx, uint8_t* out) noexcept {
    const auto r = kBiseTable[std::clamp(range_idx, 0, 20)];
    int pos = bit_offset;
    if (r.trits == 0 && r.quints == 0) {
        for (int i = 0; i < count; ++i) {
            out[i] = static_cast<uint8_t>(get_bits128(blk, pos, r.bits));
            pos += r.bits;
        }
        return;
    }
    if (r.trits == 1) {
        for (int base = 0; base < count; base += 5) {
            uint8_t m[5]{};
            uint8_t T = 0;
            static constexpr int kShift[5] = {0, 2, 4, 5, 7};
            static constexpr int kBits[5] = {2, 2, 1, 2, 1};
            for (int k = 0; k < 5; ++k) {
                m[k] = static_cast<uint8_t>(get_bits128(blk, pos, r.bits));
                pos += r.bits;
                T |= static_cast<uint8_t>(get_bits128(blk, pos, kBits[k]) << kShift[k]);
                pos += kBits[k];
            }
            uint8_t t[5]{};
            decode_trit_block(T, t);
            for (int k = 0; k < 5 && base + k < count; ++k) {
                out[base + k] = static_cast<uint8_t>((t[k] << r.bits) | m[k]);
            }
        }
        return;
    }
    // Quints
    for (int base = 0; base < count; base += 3) {
        uint8_t m[3]{};
        uint8_t Q = 0;
        static constexpr int kShift[3] = {0, 3, 5};
        static constexpr int kBits[3] = {3, 2, 2};
        for (int k = 0; k < 3; ++k) {
            m[k] = static_cast<uint8_t>(get_bits128(blk, pos, r.bits));
            pos += r.bits;
            Q |= static_cast<uint8_t>(get_bits128(blk, pos, kBits[k]) << kShift[k]);
            pos += kBits[k];
        }
        uint8_t q[3]{};
        decode_quint_block(Q, q);
        for (int k = 0; k < 3 && base + k < count; ++k) {
            out[base + k] = static_cast<uint8_t>((q[k] << r.bits) | m[k]);
        }
    }
}

uint8_t unquantize_weight(uint8_t v, int range_idx) noexcept {
    // Map [0..max_val] -> [0..64]
    static constexpr int kMaxVal[12] = {1, 2, 3, 4, 5, 7, 9, 11, 15, 19, 23, 31};
    const int mv = kMaxVal[std::clamp(range_idx, 0, 11)];
    if (v == 0) return 0;
    if (v >= mv) return 64;
    int w = (static_cast<int>(v) * 64 + mv / 2) / mv;
    if (w > 32) ++w;
    return static_cast<uint8_t>(std::clamp(w, 0, 64));
}

uint8_t unquantize_color(uint8_t v, int range_idx) noexcept {
    static constexpr int kMaxVal[21] = {
        1, 2, 3, 4, 5, 7, 9, 11, 15, 19, 23, 31, 39, 47, 63, 79, 95, 127, 159, 191, 255
    };
    const int mv = kMaxVal[std::clamp(range_idx, 0, 20)];
    if (mv == 255) return v;
    return static_cast<uint8_t>((static_cast<int>(v) * 255 + mv / 2) / mv);
}

uint32_t astc_hash52(uint32_t p) noexcept {
    p ^= p >> 15; p -= p << 17; p += p << 7; p += p << 4;
    p ^= p >> 5;  p += p << 16; p ^= p >> 7; p ^= p >> 3;
    p ^= p << 6;  p ^= p >> 17;
    return p;
}

int select_partition(int seed, int x, int y, int part_count, bool small_block) noexcept {
    if (small_block) { x <<= 1; y <<= 1; }
    seed += (part_count - 1) * 1024;
    const uint32_t rnum = astc_hash52(static_cast<uint32_t>(seed));
    uint8_t s1 = static_cast<uint8_t>(rnum & 0xFu);
    uint8_t s2 = static_cast<uint8_t>((rnum >> 4) & 0xFu);
    uint8_t s3 = static_cast<uint8_t>((rnum >> 8) & 0xFu);
    uint8_t s4 = static_cast<uint8_t>((rnum >> 12) & 0xFu);
    uint8_t s5 = static_cast<uint8_t>((rnum >> 16) & 0xFu);
    uint8_t s6 = static_cast<uint8_t>((rnum >> 20) & 0xFu);
    uint8_t s7 = static_cast<uint8_t>((rnum >> 24) & 0xFu);
    uint8_t s8 = static_cast<uint8_t>((rnum >> 28) & 0xFu);
    uint8_t s9 = static_cast<uint8_t>((rnum >> 18) & 0xFu);
    uint8_t s10 = static_cast<uint8_t>((rnum >> 22) & 0xFu);
    uint8_t s11 = static_cast<uint8_t>((rnum >> 26) & 0xFu);
    uint8_t s12 = static_cast<uint8_t>(((rnum >> 30) | (rnum << 2)) & 0xFu);
    s1 *= s1; s2 *= s2; s3 *= s3; s4 *= s4; s5 *= s5; s6 *= s6;
    s7 *= s7; s8 *= s8; s9 *= s9; s10 *= s10; s11 *= s11; s12 *= s12;

    int sh1 = (seed & 1) ? ((seed & 2) ? 4 : 5) : ((seed & 2) ? 5 : 6);
    int sh2 = (part_count == 3) ? 6 : 5;
    if ((seed & 1) == 0) std::swap(sh1, sh2);
    s1 >>= sh1; s2 >>= sh2; s3 >>= sh1; s4 >>= sh2;
    s5 >>= sh1; s6 >>= sh2; s7 >>= sh1; s8 >>= sh2;
    s9 >>= sh2; s10 >>= sh2; s11 >>= sh2; s12 >>= sh2;

    int a = (s1 * x + s2 * y + (static_cast<int>(rnum >> 14) & 0x3F)) & 0x3F;
    int b = (s3 * x + s4 * y + (static_cast<int>(rnum >> 10) & 0x3F)) & 0x3F;
    int c = (part_count >= 3) ? ((s5 * x + s6 * y + (static_cast<int>(rnum >> 6) & 0x3F)) & 0x3F) : 0;
    int d = (part_count >= 4) ? ((s7 * x + s8 * y + (static_cast<int>(rnum >> 2) & 0x3F)) & 0x3F) : 0;
    if (a >= b && a >= c && a >= d) return 0;
    if (b >= c && b >= d) return 1;
    if (c >= d) return 2;
    return 3;
}

inline uint8_t clamp8(int v) noexcept { return static_cast<uint8_t>(std::clamp(v, 0, 255)); }

void decode_endpoints_ldr(int cem, const uint8_t* v, uint8_t e0[4], uint8_t e1[4]) noexcept {
    auto bit_transfer_signed = [](int& a, int& b) {
        b >>= 1; b |= a & 0x80; a >>= 1; a &= 0x3F;
        if (a & 0x20) a -= 0x40;
    };
    auto blue_contract = [](int r, int g, int b, int a, uint8_t out[4]) {
        out[0] = clamp8((r + b) >> 1);
        out[1] = clamp8((g + b) >> 1);
        out[2] = clamp8(b);
        out[3] = clamp8(a);
    };

    switch (cem) {
        case 0: // LDR Luminance direct
            e0[0] = e0[1] = e0[2] = v[0]; e0[3] = 255;
            e1[0] = e1[1] = e1[2] = v[1]; e1[3] = 255;
            break;
        case 1: { // LDR Luminance base+offset
            int l0 = (v[0] >> 2) | (v[1] & 0xC0);
            int l1 = std::min(255, l0 + (v[1] & 0x3F));
            e0[0] = e0[1] = e0[2] = clamp8(l0); e0[3] = 255;
            e1[0] = e1[1] = e1[2] = clamp8(l1); e1[3] = 255;
            break;
        }
        case 4: // LDR Luminance+Alpha direct
            e0[0] = e0[1] = e0[2] = v[0]; e0[3] = v[2];
            e1[0] = e1[1] = e1[2] = v[1]; e1[3] = v[3];
            break;
        case 5: { // LDR Luminance+Alpha base+offset
            int v0 = v[0], v1 = v[1], v2 = v[2], v3 = v[3];
            bit_transfer_signed(v1, v0);
            bit_transfer_signed(v3, v2);
            e0[0] = e0[1] = e0[2] = clamp8(v0); e0[3] = clamp8(v2);
            e1[0] = e1[1] = e1[2] = clamp8(v0 + v1); e1[3] = clamp8(v2 + v3);
            break;
        }
        case 6: // LDR RGB base+scale
            e0[0] = clamp8((v[0] * v[3]) >> 8);
            e0[1] = clamp8((v[1] * v[3]) >> 8);
            e0[2] = clamp8((v[2] * v[3]) >> 8);
            e0[3] = 255;
            e1[0] = v[0]; e1[1] = v[1]; e1[2] = v[2]; e1[3] = 255;
            break;
        case 8: { // LDR RGB direct
            int s0 = v[0] + v[2] + v[4];
            int s1 = v[1] + v[3] + v[5];
            if (s1 >= s0) {
                e0[0] = v[0]; e0[1] = v[2]; e0[2] = v[4]; e0[3] = 255;
                e1[0] = v[1]; e1[1] = v[3]; e1[2] = v[5]; e1[3] = 255;
            } else {
                blue_contract(v[1], v[3], v[5], 255, e0);
                blue_contract(v[0], v[2], v[4], 255, e1);
            }
            break;
        }
        case 9: { // LDR RGB base+offset
            int v0 = v[0], v1 = v[1], v2 = v[2], v3 = v[3], v4 = v[4], v5 = v[5];
            bit_transfer_signed(v1, v0);
            bit_transfer_signed(v3, v2);
            bit_transfer_signed(v5, v4);
            if (v1 + v3 + v5 >= 0) {
                e0[0] = clamp8(v0); e0[1] = clamp8(v2); e0[2] = clamp8(v4); e0[3] = 255;
                e1[0] = clamp8(v0 + v1); e1[1] = clamp8(v2 + v3); e1[2] = clamp8(v4 + v5); e1[3] = 255;
            } else {
                blue_contract(v0 + v1, v2 + v3, v4 + v5, 255, e0);
                blue_contract(v0, v2, v4, 255, e1);
            }
            break;
        }
        case 10: // LDR RGB base+scale plus two A
            e0[0] = clamp8((v[0] * v[3]) >> 8);
            e0[1] = clamp8((v[1] * v[3]) >> 8);
            e0[2] = clamp8((v[2] * v[3]) >> 8);
            e0[3] = v[4];
            e1[0] = v[0]; e1[1] = v[1]; e1[2] = v[2]; e1[3] = v[5];
            break;
        case 12: { // LDR RGBA direct
            int s0 = v[0] + v[2] + v[4];
            int s1 = v[1] + v[3] + v[5];
            if (s1 >= s0) {
                e0[0] = v[0]; e0[1] = v[2]; e0[2] = v[4]; e0[3] = v[6];
                e1[0] = v[1]; e1[1] = v[3]; e1[2] = v[5]; e1[3] = v[7];
            } else {
                blue_contract(v[1], v[3], v[5], v[7], e0);
                blue_contract(v[0], v[2], v[4], v[6], e1);
            }
            break;
        }
        case 13: { // LDR RGBA base+offset
            int v0 = v[0], v1 = v[1], v2 = v[2], v3 = v[3], v4 = v[4], v5 = v[5], v6 = v[6], v7 = v[7];
            bit_transfer_signed(v1, v0);
            bit_transfer_signed(v3, v2);
            bit_transfer_signed(v5, v4);
            bit_transfer_signed(v7, v6);
            if (v1 + v3 + v5 >= 0) {
                e0[0] = clamp8(v0); e0[1] = clamp8(v2); e0[2] = clamp8(v4); e0[3] = clamp8(v6);
                e1[0] = clamp8(v0 + v1); e1[1] = clamp8(v2 + v3); e1[2] = clamp8(v4 + v5); e1[3] = clamp8(v6 + v7);
            } else {
                blue_contract(v0 + v1, v2 + v3, v4 + v5, v6 + v7, e0);
                blue_contract(v0, v2, v4, v6, e1);
            }
            break;
        }
        default: // Fallback for HDR/other modes: treat first 2 values as grayscale
            e0[0] = e0[1] = e0[2] = v[0]; e0[3] = 255;
            e1[0] = e1[1] = e1[2] = v[1]; e1[3] = 255;
            break;
    }
}

void decode_block_2d(const uint8_t blk[16], int bw, int bh, uint8_t* out_block_rgba) noexcept {
    const uint32_t bm = get_bits128(blk, 0, 11);

    // 1. Check void-extent constant color block (bits[0..8] == 0b111111100 == 0x1FC)
    if ((bm & 0x1FFu) == 0x1FCu) {
        const uint8_t r = static_cast<uint8_t>(get_bits128(blk, 64, 16) >> 8);
        const uint8_t g = static_cast<uint8_t>(get_bits128(blk, 80, 16) >> 8);
        const uint8_t b = static_cast<uint8_t>(get_bits128(blk, 96, 16) >> 8);
        const uint8_t a = static_cast<uint8_t>(get_bits128(blk, 112, 16) >> 8);
        for (int i = 0; i < bw * bh; ++i) {
            out_block_rgba[i * 4 + 0] = r;
            out_block_rgba[i * 4 + 1] = g;
            out_block_rgba[i * 4 + 2] = b;
            out_block_rgba[i * 4 + 3] = a;
        }
        return;
    }

    // 2. Decode block mode -> weight grid (gw, gh), weight range, dual_plane
    const bool dual_plane = ((bm >> 10) & 1u) != 0;
    const bool high_prec = ((bm >> 9) & 1u) != 0;
    int gw = 0, gh = 0, r_lo = 0;
    if ((bm & 3u) == 0u) {
        const int r0 = (bm >> 4) & 1u;
        const int r1 = (bm >> 2) & 1u;
        const int r2 = (bm >> 3) & 1u;
        r_lo = (r2 << 2) | (r1 << 1) | r0;
        const int a = (bm >> 5) & 3u;
        const int b = (bm >> 7) & 3u;
        switch (b) {
            case 0: gw = 12; gh = a + 2; break;
            case 1: gw = a + 2; gh = 12; break;
            case 2: gw = a + 6; gh = ((bm >> 9) & 3u) + 6; break; // note: dual_plane=false, high_prec=false
            case 3:
                if (a == 0) { gw = 6; gh = 10; }
                else if (a == 1) { gw = 10; gh = 6; }
                else { std::memset(out_block_rgba, 0, static_cast<size_t>(bw * bh * 4)); return; }
                break;
        }
    } else {
        const int r0 = (bm >> 4) & 1u;
        const int r1 = (bm >> 0) & 1u;
        const int r2 = (bm >> 1) & 1u;
        r_lo = (r2 << 2) | (r1 << 1) | r0;
        const int a = (bm >> 5) & 3u;
        const int b = (bm >> 7) & 3u;
        const int mode_sel = (bm >> 2) & 3u;
        switch (mode_sel) {
            case 0: gw = b + 4; gh = a + 2; break;
            case 1: gw = b + 8; gh = a + 2; break;
            case 2: gw = a + 2; gh = b + 8; break;
            case 3:
                if ((b & 2) == 0) { gw = a + 2; gh = (b & 1) + 6; }
                else { gw = (b & 1) + 2; gh = a + 2; }
                break;
        }
    }

    const int weight_range_idx = (high_prec ? 6 : 0) + (r_lo - 2);
    if (gw <= 0 || gh <= 0 || gw > bw || gh > bh || weight_range_idx < 0 || weight_range_idx > 11) {
        std::memset(out_block_rgba, 0, static_cast<size_t>(bw * bh * 4));
        return;
    }

    const int n_planes = dual_plane ? 2 : 1;
    const int n_weights = gw * gh * n_planes;
    const int weight_bits = bise_bit_count(n_weights, weight_range_idx);
    if (weight_bits <= 0 || weight_bits > 96 || n_weights > 64) {
        std::memset(out_block_rgba, 0, static_cast<size_t>(bw * bh * 4));
        return;
    }

    // 3. Reverse bit-order of the 128-bit block to read weights starting at bit 0
    uint8_t rev_blk[16]{};
    for (int i = 0; i < 128; ++i) {
        const int src_bit = 127 - i;
        if ((blk[src_bit >> 3] >> (src_bit & 7)) & 1u) {
            rev_blk[i >> 3] |= static_cast<uint8_t>(1u << (i & 7));
        }
    }
    uint8_t raw_w[64]{};
    decode_bise(rev_blk, 0, n_weights, weight_range_idx, raw_w);
    uint8_t weights[64]{};
    for (int i = 0; i < n_weights; ++i) {
        weights[i] = unquantize_weight(raw_w[i], weight_range_idx);
    }

    // 4. Decode partition count, seed, and CEMs
    const int part_count = static_cast<int>(get_bits128(blk, 11, 2)) + 1;
    int part_seed = 0;
    int cem[4]{};
    int config_bits = 17;
    int ccs = 0; // dual-plane color component selector

    if (part_count == 1) {
        cem[0] = static_cast<int>(get_bits128(blk, 13, 4));
        config_bits = 17;
    } else {
        part_seed = static_cast<int>(get_bits128(blk, 13, 10));
        const int cem_base = static_cast<int>(get_bits128(blk, 23, 6));
        if ((cem_base & 3) == 0) {
            const int shared_cem = cem_base >> 2;
            for (int p = 0; p < part_count; ++p) cem[p] = shared_cem;
            config_bits = 29;
        } else {
            // Multi-CEM: class = (cem_base & 3) - 1
            const int base_class = (cem_base & 3) - 1;
            int extra_pos = 128 - weight_bits - (dual_plane ? 2 : 0) - (part_count * 3 - 4);
            int c_bits[4]{}, m_bits[4]{};
            for (int p = 0; p < part_count; ++p) {
                c_bits[p] = (p < 4) ? static_cast<int>(get_bits128(blk, 25 + p, 1)) : 0;
            }
            for (int p = 0; p < part_count; ++p) {
                const int b0 = (p == 0 && part_count == 2) ? static_cast<int>(get_bits128(blk, 27, 2))
                                                           : static_cast<int>(get_bits128(blk, extra_pos + p * 2, 2));
                m_bits[p] = b0;
                cem[p] = ((base_class + c_bits[p]) << 2) | (m_bits[p] & 3);
            }
            config_bits = 29;
        }
    }
    if (dual_plane) {
        ccs = static_cast<int>(get_bits128(blk, 128 - weight_bits - 2, 2));
    }

    int total_ep_vals = 0;
    int ep_val_cnt[4]{};
    for (int p = 0; p < part_count; ++p) {
        ep_val_cnt[p] = ((cem[p] >> 2) + 1) * 2;
        total_ep_vals += ep_val_cnt[p];
    }

    const int avail_color_bits = 128 - weight_bits - config_bits - (dual_plane ? 2 : 0);
    if (total_ep_vals <= 0 || total_ep_vals > 18 || avail_color_bits <= 0) {
        std::memset(out_block_rgba, 0, static_cast<size_t>(bw * bh * 4));
        return;
    }

    // Find highest color range index whose BISE bit count fits in avail_color_bits
    int color_range = -1;
    for (int r = 20; r >= 0; --r) {
        if (bise_bit_count(total_ep_vals, r) <= avail_color_bits) {
            color_range = r;
            break;
        }
    }
    if (color_range < 0) {
        std::memset(out_block_rgba, 0, static_cast<size_t>(bw * bh * 4));
        return;
    }

    uint8_t raw_c[20]{};
    decode_bise(blk, config_bits, total_ep_vals, color_range, raw_c);
    uint8_t ep_vals[20]{};
    for (int i = 0; i < total_ep_vals; ++i) {
        ep_vals[i] = unquantize_color(raw_c[i], color_range);
    }

    uint8_t e0[4][4]{}, e1[4][4]{};
    int off = 0;
    for (int p = 0; p < part_count; ++p) {
        decode_endpoints_ldr(cem[p], ep_vals + off, e0[p], e1[p]);
        off += ep_val_cnt[p];
    }

    // 5. Infill weight grid (gw x gh) -> block (bw x bh) and interpolate endpoints
    const bool small_blk = (bw * bh) < 31;
    const int ds = (1024 + bw / 2) / (bw - 1);
    const int dt = (1024 + bh / 2) / (bh - 1);

    for (int y = 0; y < bh; ++y) {
        const int cs = (dt * y * (gh - 1) + 32) >> 6;
        const int js = cs >> 4;
        const int fs = cs & 0xF;
        for (int x = 0; x < bw; ++x) {
            const int cr = (ds * x * (gw - 1) + 32) >> 6;
            const int jr = cr >> 4;
            const int fr = cr & 0xF;

            const int w11 = (fr * fs + 8) >> 4;
            const int w10 = fs - w11;
            const int w01 = fr - w11;
            const int w00 = 16 - fr - fs + w11;

            const int i00 = js * gw + jr;
            const int i01 = i00 + (jr + 1 < gw ? 1 : 0);
            const int i10 = i00 + (js + 1 < gh ? gw : 0);
            const int i11 = i10 + (jr + 1 < gw ? 1 : 0);

            auto sample_w = [&](int plane) -> int {
                const int p00 = weights[i00 * n_planes + plane];
                const int p01 = weights[i01 * n_planes + plane];
                const int p10 = weights[i10 * n_planes + plane];
                const int p11 = weights[i11 * n_planes + plane];
                return (p00 * w00 + p01 * w01 + p10 * w10 + p11 * w11 + 8) >> 4;
            };

            const int w_p0 = sample_w(0);
            const int w_p1 = dual_plane ? sample_w(1) : w_p0;
            const int p = (part_count == 1) ? 0 : select_partition(part_seed, x, y, part_count, small_blk);

            uint8_t* dst = out_block_rgba + (y * bw + x) * 4;
            for (int c = 0; c < 4; ++c) {
                const int w = (dual_plane && c == ccs) ? w_p1 : w_p0;
                dst[c] = interp64(e0[p][c], e1[p][c], w);
            }
        }
    }
}

} // namespace astc

// ==================== Shared Block-Compressed Surface Decoder ====================
enum class TexFmt {
    Unknown,
    RGBA8, BGRA8, RGB8, BGR8, R8, RG8,
    BC1, BC2, BC3, BC4U, BC4S, BC5U, BC5S, BC6HU, BC6HS, BC7,
    ASTC
};

bool decode_surface(std::span<const uint8_t> data,
                    uint32_t w, uint32_t h,
                    TexFmt fmt, int astc_bw, int astc_bh,
                    bool has_alpha_hint,
                    std::vector<uint8_t>& out_rgba,
                    std::string& err) {
    out_rgba.resize(static_cast<size_t>(w) * h * 4u);

    if (fmt == TexFmt::RGBA8 || fmt == TexFmt::BGRA8 || fmt == TexFmt::RGB8 ||
        fmt == TexFmt::BGR8 || fmt == TexFmt::R8 || fmt == TexFmt::RG8) {
        const size_t bpp = (fmt == TexFmt::RGBA8 || fmt == TexFmt::BGRA8) ? 4u
                         : (fmt == TexFmt::RGB8 || fmt == TexFmt::BGR8) ? 3u
                         : (fmt == TexFmt::RG8) ? 2u : 1u;
        const size_t need = static_cast<size_t>(w) * h * bpp;
        if (data.size() < need) {
            err = "纹理像素数据截断";
            return false;
        }
        const uint8_t* src = data.data();
        for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
            if (fmt == TexFmt::BGRA8 || fmt == TexFmt::BGR8) {
                out_rgba[i * 4 + 0] = src[i * bpp + 2];
                out_rgba[i * 4 + 1] = src[i * bpp + 1];
                out_rgba[i * 4 + 2] = src[i * bpp + 0];
                out_rgba[i * 4 + 3] = (bpp == 4 && has_alpha_hint) ? src[i * bpp + 3] : 255u;
            } else if (fmt == TexFmt::RGBA8 || fmt == TexFmt::RGB8) {
                out_rgba[i * 4 + 0] = src[i * bpp + 0];
                out_rgba[i * 4 + 1] = src[i * bpp + 1];
                out_rgba[i * 4 + 2] = src[i * bpp + 2];
                out_rgba[i * 4 + 3] = (bpp == 4 && has_alpha_hint) ? src[i * bpp + 3] : 255u;
            } else if (fmt == TexFmt::RG8) {
                out_rgba[i * 4 + 0] = src[i * 2 + 0];
                out_rgba[i * 4 + 1] = src[i * 2 + 1];
                out_rgba[i * 4 + 2] = 0;
                out_rgba[i * 4 + 3] = 255u;
            } else {
                out_rgba[i * 4 + 0] = out_rgba[i * 4 + 1] = out_rgba[i * 4 + 2] = src[i];
                out_rgba[i * 4 + 3] = 255u;
            }
        }
        return true;
    }

    if (fmt == TexFmt::ASTC) {
        if (astc_bw < 4 || astc_bh < 4 || astc_bw > 12 || astc_bh > 12) {
            err = "不支持的 ASTC 块尺寸";
            return false;
        }
        const uint32_t bx_cnt = (w + static_cast<uint32_t>(astc_bw) - 1u) / static_cast<uint32_t>(astc_bw);
        const uint32_t by_cnt = (h + static_cast<uint32_t>(astc_bh) - 1u) / static_cast<uint32_t>(astc_bh);
        const size_t need = static_cast<size_t>(bx_cnt) * by_cnt * 16u;
        if (data.size() < need) {
            err = "ASTC 压缩块数据截断";
            return false;
        }
        uint8_t blk_rgba[12 * 12 * 4];
        const uint8_t* src = data.data();
        for (uint32_t by = 0; by < by_cnt; ++by) {
            for (uint32_t bx = 0; bx < bx_cnt; ++bx) {
                astc::decode_block_2d(src, astc_bw, astc_bh, blk_rgba);
                src += 16;
                for (int py = 0; py < astc_bh; ++py) {
                    const uint32_t y = by * static_cast<uint32_t>(astc_bh) + static_cast<uint32_t>(py);
                    if (y >= h) continue;
                    const uint32_t x0 = bx * static_cast<uint32_t>(astc_bw);
                    const uint32_t copy_w = std::min<uint32_t>(static_cast<uint32_t>(astc_bw), w - x0);
                    std::memcpy(
                        out_rgba.data() + (static_cast<size_t>(y) * w + x0) * 4u,
                        blk_rgba + static_cast<size_t>(py) * astc_bw * 4u,
                        static_cast<size_t>(copy_w) * 4u);
                }
            }
        }
        return true;
    }

    // BC1..BC7 (4x4 blocks)
    const uint32_t bw = (w + 3u) / 4u;
    const uint32_t bh = (h + 3u) / 4u;
    const size_t blk_sz = (fmt == TexFmt::BC1 || fmt == TexFmt::BC4U || fmt == TexFmt::BC4S) ? 8u : 16u;
    if (data.size() < static_cast<size_t>(bw) * bh * blk_sz) {
        err = "BCn 压缩块数据截断";
        return false;
    }
    const uint8_t* src = data.data();
    for (uint32_t by = 0; by < bh; ++by) {
        for (uint32_t bx = 0; bx < bw; ++bx) {
            uint8_t blk_px[16][4];
            switch (fmt) {
                case TexFmt::BC1:   decode_bc1_color(src, blk_px, true); break;
                case TexFmt::BC2:   decode_bc2_block(src, blk_px); break;
                case TexFmt::BC3:   decode_bc3_block(src, blk_px); break;
                case TexFmt::BC4U:  decode_bc4_block(src, blk_px, false); break;
                case TexFmt::BC4S:  decode_bc4_block(src, blk_px, true); break;
                case TexFmt::BC5U:  decode_bc5_block(src, blk_px, false); break;
                case TexFmt::BC5S:  decode_bc5_block(src, blk_px, true); break;
                case TexFmt::BC6HU: decode_bc6h_block(src, blk_px, false); break;
                case TexFmt::BC6HS: decode_bc6h_block(src, blk_px, true); break;
                case TexFmt::BC7:   decode_bc7_block(src, blk_px); break;
                default: std::memset(blk_px, 0, sizeof(blk_px)); break;
            }
            src += blk_sz;
            for (uint32_t py = 0; py < 4; ++py) {
                const uint32_t y = by * 4u + py;
                if (y >= h) continue;
                for (uint32_t px = 0; px < 4; ++px) {
                    const uint32_t x = bx * 4u + px;
                    if (x >= w) continue;
                    std::memcpy(out_rgba.data() + (static_cast<size_t>(y) * w + x) * 4u, blk_px[py * 4u + px], 4);
                }
            }
        }
    }
    return true;
}

// ==================== DDS Codec (Classic + DX10 + BC1..BC7) ====================
class DdsCodec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-DDS"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Dds;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions&, DecodedImage& out) const override {
        if (bytes.size() < 128 || std::memcmp(bytes.data(), "DDS ", 4) != 0) {
            out.error_message = "无效的 DDS 文件头";
            return false;
        }
        const uint32_t hdr_sz = rd32le(bytes.data() + 4);
        const uint32_t h = rd32le(bytes.data() + 12);
        const uint32_t w = rd32le(bytes.data() + 16);
        if (hdr_sz != 124 || w == 0 || h == 0 || static_cast<uint64_t>(w) * h > kMaxTexPixels) {
            out.error_message = "DDS 头信息或尺寸无效";
            return false;
        }

        const uint32_t pf_flags = rd32le(bytes.data() + 80);
        const uint8_t* fourcc = bytes.data() + 84;
        const uint32_t rgb_bit_count = rd32le(bytes.data() + 88);
        const uint32_t r_mask = rd32le(bytes.data() + 92);
        const uint32_t g_mask = rd32le(bytes.data() + 96);
        const uint32_t b_mask = rd32le(bytes.data() + 100);
        const uint32_t a_mask = rd32le(bytes.data() + 104);

        size_t data_off = 128;
        TexFmt fmt = TexFmt::Unknown;

        if (pf_flags & 0x4u) { // DDPF_FOURCC
            if (std::memcmp(fourcc, "DXT1", 4) == 0) fmt = TexFmt::BC1;
            else if (std::memcmp(fourcc, "DXT3", 4) == 0) fmt = TexFmt::BC2;
            else if (std::memcmp(fourcc, "DXT5", 4) == 0) fmt = TexFmt::BC3;
            else if (std::memcmp(fourcc, "ATI1", 4) == 0 || std::memcmp(fourcc, "BC4U", 4) == 0) fmt = TexFmt::BC4U;
            else if (std::memcmp(fourcc, "BC4S", 4) == 0) fmt = TexFmt::BC4S;
            else if (std::memcmp(fourcc, "ATI2", 4) == 0 || std::memcmp(fourcc, "BC5U", 4) == 0) fmt = TexFmt::BC5U;
            else if (std::memcmp(fourcc, "BC5S", 4) == 0) fmt = TexFmt::BC5S;
            else if (std::memcmp(fourcc, "DX10", 4) == 0 && bytes.size() >= 148) {
                const uint32_t dxgi = rd32le(bytes.data() + 128);
                data_off = 148;
                switch (dxgi) {
                    case 28: case 29: fmt = TexFmt::RGBA8; break;
                    case 87: case 88: case 91: fmt = TexFmt::BGRA8; break;
                    case 61: fmt = TexFmt::R8; break;
                    case 49: fmt = TexFmt::RG8; break;
                    case 71: case 72: fmt = TexFmt::BC1; break;
                    case 74: case 75: fmt = TexFmt::BC2; break;
                    case 77: case 78: fmt = TexFmt::BC3; break;
                    case 80: fmt = TexFmt::BC4U; break;
                    case 81: fmt = TexFmt::BC4S; break;
                    case 83: fmt = TexFmt::BC5U; break;
                    case 84: fmt = TexFmt::BC5S; break;
                    case 95: fmt = TexFmt::BC6HU; break;
                    case 96: fmt = TexFmt::BC6HS; break;
                    case 98: case 99: fmt = TexFmt::BC7; break;
                    default: break;
                }
            }
        } else if (pf_flags & 0x40u) { // DDPF_RGB
            if (rgb_bit_count == 32) {
                fmt = (r_mask == 0x00FF0000u && g_mask == 0x0000FF00u && b_mask == 0x000000FFu)
                    ? TexFmt::BGRA8 : TexFmt::RGBA8;
            } else if (rgb_bit_count == 24) {
                fmt = (r_mask == 0x00FF0000u) ? TexFmt::BGR8 : TexFmt::RGB8;
            }
        }

        if (fmt == TexFmt::Unknown) {
            out.error_message = "暂不支持该 DDS 像素格式（支持未压缩 RGB/RGBA 与 BC1–BC7）";
            return false;
        }

        std::vector<uint8_t> rgba;
        const bool has_alpha = (a_mask != 0 || data_off == 148);
        if (!decode_surface(bytes.subspan(data_off), w, h, fmt, 4, 4, has_alpha, rgba, out.error_message)) {
            return false;
        }
        out.original_width = w;
        out.original_height = h;
        out.buffer = ktui::ImageBuffer::from_rgba8(w, h, std::move(rgba));
        return out.buffer && out.buffer->valid();
    }
};

// ==================== KTX2 Codec (Uncompressed + BC1..BC7 + ASTC 2D LDR) ====================
class Ktx2Codec final : public IImageCodec {
public:
    const char* name() const noexcept override { return "KPhoto-KTX2"; }

    bool supports(ImageFormat fmt, std::span<const uint8_t>) const noexcept override {
        return fmt == ImageFormat::Ktx2;
    }

    bool decode(std::span<const uint8_t> bytes, ImageFormat, const DecodeOptions&, DecodedImage& out) const override {
        static constexpr uint8_t kKtx2Sig[12] = {
            0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A
        };
        if (bytes.size() < 104 || std::memcmp(bytes.data(), kKtx2Sig, 12) != 0) {
            out.error_message = "无效的 KTX2 文件头";
            return false;
        }

        const uint32_t vk_fmt = rd32le(bytes.data() + 12);
        const uint32_t w = rd32le(bytes.data() + 20);
        const uint32_t h = std::max<uint32_t>(1u, rd32le(bytes.data() + 24));
        const uint32_t supercomp = rd32le(bytes.data() + 44);
        if (w == 0 || static_cast<uint64_t>(w) * h > kMaxTexPixels) {
            out.error_message = "KTX2 纹理尺寸无效";
            return false;
        }

        // Level 0 index is at offset 80 (byteOffset, byteLength, uncompressedByteLength)
        const uint64_t lvl_off = rd64le(bytes.data() + 80);
        const uint64_t lvl_len = rd64le(bytes.data() + 88);
        const uint64_t lvl_uncomp = rd64le(bytes.data() + 96);
        if (lvl_off + lvl_len > bytes.size() || lvl_len == 0) {
            out.error_message = "KTX2 Level 0 数据范围无效";
            return false;
        }

        TexFmt fmt = TexFmt::Unknown;
        int astc_bw = 4, astc_bh = 4;
        switch (vk_fmt) {
            case 9:   fmt = TexFmt::R8; break;
            case 16:  fmt = TexFmt::RG8; break;
            case 23: case 29: fmt = TexFmt::RGB8; break;
            case 37: case 43: fmt = TexFmt::RGBA8; break;
            case 44: case 50: fmt = TexFmt::BGRA8; break;
            case 131: case 132: case 133: case 134: fmt = TexFmt::BC1; break;
            case 135: case 136: fmt = TexFmt::BC2; break;
            case 137: case 138: fmt = TexFmt::BC3; break;
            case 139: fmt = TexFmt::BC4U; break;
            case 140: fmt = TexFmt::BC4S; break;
            case 141: fmt = TexFmt::BC5U; break;
            case 142: fmt = TexFmt::BC5S; break;
            case 143: fmt = TexFmt::BC6HU; break;
            case 144: fmt = TexFmt::BC6HS; break;
            case 145: case 146: fmt = TexFmt::BC7; break;
            // VK_FORMAT_ASTC_4x4..12x12 (UNORM/SRGB pairs)
            case 157: case 158: fmt = TexFmt::ASTC; astc_bw = 4;  astc_bh = 4;  break;
            case 159: case 160: fmt = TexFmt::ASTC; astc_bw = 5;  astc_bh = 4;  break;
            case 161: case 162: fmt = TexFmt::ASTC; astc_bw = 5;  astc_bh = 5;  break;
            case 163: case 164: fmt = TexFmt::ASTC; astc_bw = 6;  astc_bh = 5;  break;
            case 165: case 166: fmt = TexFmt::ASTC; astc_bw = 6;  astc_bh = 6;  break;
            case 167: case 168: fmt = TexFmt::ASTC; astc_bw = 8;  astc_bh = 5;  break;
            case 169: case 170: fmt = TexFmt::ASTC; astc_bw = 8;  astc_bh = 6;  break;
            case 171: case 172: fmt = TexFmt::ASTC; astc_bw = 8;  astc_bh = 8;  break;
            case 173: case 174: fmt = TexFmt::ASTC; astc_bw = 10; astc_bh = 5;  break;
            case 175: case 176: fmt = TexFmt::ASTC; astc_bw = 10; astc_bh = 6;  break;
            case 177: case 178: fmt = TexFmt::ASTC; astc_bw = 10; astc_bh = 8;  break;
            case 179: case 180: fmt = TexFmt::ASTC; astc_bw = 10; astc_bh = 10; break;
            case 181: case 182: fmt = TexFmt::ASTC; astc_bw = 12; astc_bh = 10; break;
            case 183: case 184: fmt = TexFmt::ASTC; astc_bw = 12; astc_bh = 12; break;
            default: break;
        }

        if (fmt == TexFmt::Unknown) {
            out.error_message = "暂不支持该 KTX2 VkFormat（支持未压缩、BC1–BC7 与 ASTC 2D）";
            return false;
        }

        std::span<const uint8_t> level_span(bytes.data() + lvl_off, static_cast<size_t>(lvl_len));
        std::vector<uint8_t> inflated;
        if (supercomp == 3u) { // KTX2 ZLIB supercompression
#if defined(KPHOTO_HAS_ZLIB)
            if (lvl_uncomp == 0 || lvl_uncomp > 256ULL * 1024ULL * 1024ULL) {
                out.error_message = "KTX2 ZLIB 解压尺寸无效";
                return false;
            }
            inflated.resize(static_cast<size_t>(lvl_uncomp));
            uLongf dst_len = static_cast<uLongf>(inflated.size());
            if (::uncompress(inflated.data(), &dst_len, level_span.data(), static_cast<uLong>(level_span.size())) != Z_OK) {
                out.error_message = "KTX2 ZLIB 解压失败";
                return false;
            }
            inflated.resize(static_cast<size_t>(dst_len));
            level_span = inflated;
#else
            out.error_message = "当前构建未启用 zlib，无法解压 KTX2 ZLIB";
            return false;
#endif
        } else if (supercomp != 0u) {
            out.error_message = "暂不支持该 KTX2 超级压缩格式（支持无压缩与 ZLIB）";
            return false;
        }

        std::vector<uint8_t> rgba;
        if (!decode_surface(level_span, w, h, fmt, astc_bw, astc_bh, true, rgba, out.error_message)) {
            return false;
        }
        out.original_width = w;
        out.original_height = h;
        out.buffer = ktui::ImageBuffer::from_rgba8(w, h, std::move(rgba));
        return out.buffer && out.buffer->valid();
    }
};

} // namespace

std::unique_ptr<IImageCodec> create_dds_codec() { return std::make_unique<DdsCodec>(); }
std::unique_ptr<IImageCodec> create_ktx2_codec() { return std::make_unique<Ktx2Codec>(); }

} // namespace kphoto
