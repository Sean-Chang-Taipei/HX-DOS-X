// Zero-dependency Open-Source TrueType (.TTF/.OTF) -> HX-DOS-X HXFNT1 Atlas Baker
// Uses Public-Domain/MIT single-header stb_truetype.h. Builds with clang++ -std=c++17 -static.
//
// Usage:
//   bake_ttf_font <input.ttf> <out.hxf> [--size 16] [--page-size 256]
//                 [--em-scale] [--pixel-scale N]
//                 [--charset ascii|cjk-basic|cjk-full] [--range HEX-HEX]...
//                 [--text-file <utf8.txt>] [--mono] [--preview <out.bmp>]
//                 [--sample-bmp <out.bmp>]
//   bake_ttf_font --make-test-font <out.hxf>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#define HX_FONT_FLAG_ALPHA8  1u
#define HX_FONT_FLAG_MONO1   2u

#pragma pack(push, 1)
struct HxFontHeader {
    char     magic[8];     // "HXFNT1\0\0"
    uint16_t pixel_height;
    int16_t  ascent;
    int16_t  descent;
    int16_t  line_gap;
    uint16_t atlas_w;
    uint16_t atlas_h;
    uint16_t page_count;
    uint16_t reserved0;
    uint32_t glyph_count;
    uint32_t flags;
};
static_assert(sizeof(HxFontHeader) == 32, "HxFontHeader must be 32 bytes");

struct HxFontGlyph {
    uint32_t codepoint;
    uint16_t page;
    uint16_t x;
    uint16_t y;
    uint8_t  w;
    uint8_t  h;
    int8_t   xoff;
    int8_t   yoff;
    uint16_t xadvance;
    uint16_t reserved;
    uint16_t reserved2;
};
static_assert(sizeof(HxFontGlyph) == 20, "HxFontGlyph must be 20 bytes");
#pragma pack(pop)

static bool writeBmpGray24(const char *path, const uint8_t *gray, uint32_t w, uint32_t h) {
    uint32_t rowStride = ((w * 3u) + 3u) & ~3u;
    uint32_t imgSize = rowStride * h;
    uint32_t fileSize = 54u + imgSize;

    std::vector<uint8_t> bmp(fileSize, 0u);
    bmp[0] = 'B'; bmp[1] = 'M';
    std::memcpy(&bmp[2], &fileSize, 4);
    uint32_t off = 54u;
    std::memcpy(&bmp[10], &off, 4);
    uint32_t dib = 40u;
    std::memcpy(&bmp[14], &dib, 4);
    std::memcpy(&bmp[18], &w, 4);
    std::memcpy(&bmp[22], &h, 4);
    uint16_t planes = 1u, bpp = 24u;
    std::memcpy(&bmp[26], &planes, 2);
    std::memcpy(&bmp[28], &bpp, 2);
    std::memcpy(&bmp[34], &imgSize, 4);

    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t *src = gray + (h - 1u - y) * w;
        uint8_t *dst = bmp.data() + 54u + y * rowStride;
        for (uint32_t x = 0; x < w; ++x) {
            uint8_t v = src[x];
            dst[x * 3u + 0u] = v;
            dst[x * 3u + 1u] = v;
            dst[x * 3u + 2u] = v;
        }
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char *>(bmp.data()), static_cast<std::streamsize>(bmp.size()));
    return ofs.good();
}

static bool writeBmpRgb24(const char *path, const uint8_t *rgb, uint32_t w, uint32_t h) {
    uint32_t rowStride = ((w * 3u) + 3u) & ~3u;
    uint32_t imgSize = rowStride * h;
    uint32_t fileSize = 54u + imgSize;

    std::vector<uint8_t> bmp(fileSize, 0u);
    bmp[0] = 'B'; bmp[1] = 'M';
    std::memcpy(&bmp[2], &fileSize, 4);
    uint32_t off = 54u;
    std::memcpy(&bmp[10], &off, 4);
    uint32_t dib = 40u;
    std::memcpy(&bmp[14], &dib, 4);
    std::memcpy(&bmp[18], &w, 4);
    std::memcpy(&bmp[22], &h, 4);
    uint16_t planes = 1u, bpp = 24u;
    std::memcpy(&bmp[26], &planes, 2);
    std::memcpy(&bmp[28], &bpp, 2);
    std::memcpy(&bmp[34], &imgSize, 4);

    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t *src = rgb + (h - 1u - y) * w * 3u;
        uint8_t *dst = bmp.data() + 54u + y * rowStride;
        for (uint32_t x = 0; x < w; ++x) {
            dst[x * 3u + 0u] = src[x * 3u + 2u];
            dst[x * 3u + 1u] = src[x * 3u + 1u];
            dst[x * 3u + 2u] = src[x * 3u + 0u];
        }
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char *>(bmp.data()), static_cast<std::streamsize>(bmp.size()));
    return ofs.good();
}

static uint32_t utf8NextHost(const char **pp) {
    const uint8_t *p = reinterpret_cast<const uint8_t *>(*pp);
    if (!p || p[0] == 0u) return 0u;
    uint32_t b0 = p[0];
    uint32_t cp = '?';
    if (b0 < 0x80u) {
        cp = b0;
        p += 1;
    } else if ((b0 & 0xE0u) == 0xC0u && (p[1] & 0xC0u) == 0x80u) {
        cp = ((b0 & 0x1Fu) << 6) | (p[1] & 0x3Fu);
        p += 2;
    } else if ((b0 & 0xF0u) == 0xE0u && (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u) {
        cp = ((b0 & 0x0Fu) << 12) | ((uint32_t)(p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
        p += 3;
    } else if ((b0 & 0xF8u) == 0xF0u && (p[1] & 0xC0u) == 0x80u &&
               (p[2] & 0xC0u) == 0x80u && (p[3] & 0xC0u) == 0x80u) {
        cp = ((b0 & 0x07u) << 18) | ((uint32_t)(p[1] & 0x3Fu) << 12) |
             ((uint32_t)(p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
        p += 4;
    } else {
        p += 1;
    }
    *pp = reinterpret_cast<const char *>(p);
    return cp;
}

static bool renderSampleBmp(const char *path,
                            const HxFontHeader &hdr,
                            const std::vector<HxFontGlyph> &sortedGlyphs,
                            const std::vector<std::vector<uint8_t>> &pages) {
    const uint32_t W = 640u, H = 160u;
    std::vector<uint8_t> rgb(static_cast<size_t>(W) * H * 3u, 0u);
    for (uint32_t i = 0; i < W * H; ++i) {
        rgb[i * 3u + 0u] = 0x10u;
        rgb[i * 3u + 1u] = 0x18u;
        rgb[i * 3u + 2u] = 0x28u;
    }

    auto findGlyph = [&](uint32_t cp) -> const HxFontGlyph * {
        auto it = std::lower_bound(sortedGlyphs.begin(), sortedGlyphs.end(), cp,
                                   [](const HxFontGlyph &g, uint32_t v) { return g.codepoint < v; });
        if (it != sortedGlyphs.end() && it->codepoint == cp) return &(*it);
        if (cp != '?') {
            auto q = std::lower_bound(sortedGlyphs.begin(), sortedGlyphs.end(), static_cast<uint32_t>('?'),
                                      [](const HxFontGlyph &g, uint32_t v) { return g.codepoint < v; });
            if (q != sortedGlyphs.end() && q->codepoint == '?') return &(*q);
        }
        return nullptr;
    };

    auto blend = [&](int32_t px, int32_t py, uint8_t cr, uint8_t cg, uint8_t cb, uint8_t a) {
        if (px < 0 || py < 0 || px >= static_cast<int32_t>(W) || py >= static_cast<int32_t>(H) || a == 0u) return;
        uint8_t *d = rgb.data() + (static_cast<size_t>(py) * W + static_cast<size_t>(px)) * 3u;
        uint32_t inv = 255u - a;
        d[0] = static_cast<uint8_t>((cr * a + d[0] * inv) >> 8);
        d[1] = static_cast<uint8_t>((cg * a + d[1] * inv) >> 8);
        d[2] = static_cast<uint8_t>((cb * a + d[2] * inv) >> 8);
    };

    const char *lines[4] = {
        "HX-DOS-X 繁體中文字型管線展示",
        "Open-Source TrueType -> HXFNT1 Unicode Atlas",
        "實機規格：Pentium III 500MHz / GeForce2 MX",
        "日本語テスト・注音ㄅㄆㄇㄈ「點陣清晰！」"
    };

    int32_t lh = std::max(static_cast<int32_t>(hdr.pixel_height),
                          static_cast<int32_t>(hdr.ascent - hdr.descent + hdr.line_gap));
    int32_t step = std::max(lh + 6, 20);
    int32_t y = 14;
    for (int li = 0; li < 4; ++li) {
        int32_t cx = 16;
        int32_t baseline = y + hdr.ascent;
        const char *p = lines[li];
        while (uint32_t cp = utf8NextHost(&p)) {
            const HxFontGlyph *g = findGlyph(cp);
            if (!g) continue;
            if (g->w > 0 && g->h > 0 && g->page < pages.size()) {
                const auto &pg = pages[g->page];
                int32_t dx = cx + g->xoff;
                int32_t dy = baseline + g->yoff;
                // 1px black shadow + crisp white foreground
                for (uint32_t gy = 0; gy < g->h; ++gy) {
                    const uint8_t *row = pg.data() + static_cast<size_t>(g->y + gy) * hdr.atlas_w + g->x;
                    for (uint32_t gx = 0; gx < g->w; ++gx) {
                        uint8_t a = row[gx];
                        if (a == 0u) continue;
                        blend(dx + static_cast<int32_t>(gx) + 1, dy + static_cast<int32_t>(gy) + 1, 0u, 0u, 0u, a);
                    }
                }
                for (uint32_t gy = 0; gy < g->h; ++gy) {
                    const uint8_t *row = pg.data() + static_cast<size_t>(g->y + gy) * hdr.atlas_w + g->x;
                    for (uint32_t gx = 0; gx < g->w; ++gx) {
                        uint8_t a = row[gx];
                        if (a == 0u) continue;
                        blend(dx + static_cast<int32_t>(gx), dy + static_cast<int32_t>(gy), 255u, 255u, 255u, a);
                    }
                }
            }
            cx += g->xadvance;
        }
        y += step;
    }
    return writeBmpRgb24(path, rgb.data(), W, H);
}

static void addRange(std::set<uint32_t> &cps, uint32_t lo, uint32_t hi) {
    if (lo > hi) std::swap(lo, hi);
    for (uint32_t cp = lo; cp <= hi; ++cp) {
        cps.insert(cp);
        if (cp == 0xFFFFFFFFu) break;
    }
}

static bool addUtf8File(std::set<uint32_t> &cps, const char *path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        std::fprintf(stderr, "ERROR: cannot open text file: %s\n", path);
        return false;
    }
    std::string data((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    const uint8_t *p = reinterpret_cast<const uint8_t *>(data.data());
    size_t n = data.size();
    size_t i = 0;
    while (i < n) {
        uint32_t b0 = p[i];
        if (b0 < 0x80u) {
            if (b0 >= 0x20u) cps.insert(b0);
            ++i;
        } else if ((b0 & 0xE0u) == 0xC0u && i + 1 < n) {
            cps.insert(((b0 & 0x1Fu) << 6) | (p[i + 1] & 0x3Fu));
            i += 2;
        } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < n) {
            cps.insert(((b0 & 0x0Fu) << 12) | ((uint32_t)(p[i + 1] & 0x3Fu) << 6) | (p[i + 2] & 0x3Fu));
            i += 3;
        } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < n) {
            cps.insert(((b0 & 0x07u) << 18) | ((uint32_t)(p[i + 1] & 0x3Fu) << 12) |
                       ((uint32_t)(p[i + 2] & 0x3Fu) << 6) | (p[i + 3] & 0x3Fu));
            i += 4;
        } else {
            ++i;
        }
    }
    return true;
}

static void addCharsetPreset(std::set<uint32_t> &cps, const std::string &preset) {
    addRange(cps, 0x0020u, 0x007Eu); // ASCII always included
    if (preset == "cjk-basic" || preset == "cjk-full") {
        addRange(cps, 0x00A0u, 0x00FFu); // Latin-1 punct/symbols
        addRange(cps, 0x2010u, 0x2027u); // Dashes/quotes/ellipsis
        addRange(cps, 0x3000u, 0x303Fu); // CJK symbols & punctuation
        addRange(cps, 0x3040u, 0x309Fu); // Hiragana
        addRange(cps, 0x30A0u, 0x30FFu); // Katakana
        addRange(cps, 0x3105u, 0x3129u); // Bopomofo
        addRange(cps, 0xFF01u, 0xFF5Eu); // Fullwidth ASCII & punct
    }
    if (preset == "cjk-full") {
        addRange(cps, 0x4E00u, 0x9FFFu); // CJK Unified Ideographs
    }
}

static bool writeHxf(const char *outPath,
                     const HxFontHeader &hdr,
                     std::vector<HxFontGlyph> &glyphs,
                     const std::vector<std::vector<uint8_t>> &pages) {
    std::sort(glyphs.begin(), glyphs.end(), [](const HxFontGlyph &a, const HxFontGlyph &b) {
        return a.codepoint < b.codepoint;
    });
    std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        std::fprintf(stderr, "ERROR: cannot write output: %s\n", outPath);
        return false;
    }
    ofs.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
    if (!glyphs.empty()) {
        ofs.write(reinterpret_cast<const char *>(glyphs.data()),
                  static_cast<std::streamsize>(glyphs.size() * sizeof(HxFontGlyph)));
    }
    for (const auto &pg : pages) {
        ofs.write(reinterpret_cast<const char *>(pg.data()), static_cast<std::streamsize>(pg.size()));
    }
    return ofs.good();
}

// Procedural synthetic 16px test font (ASCII 0x20..0x7E + 4 distinct CJK test glyphs)
static bool makeTestFont(const char *outPath) {
    const uint16_t atlasW = 256u, atlasH = 256u;
    std::vector<uint8_t> page(static_cast<size_t>(atlasW) * atlasH, 0u);
    std::vector<HxFontGlyph> glyphs;

    uint32_t curX = 1u, curY = 1u, shelfH = 0u;
    auto packGlyph = [&](uint32_t cp, uint8_t gw, uint8_t gh, int8_t xo, int8_t yo, uint16_t adv,
                         const std::vector<uint8_t> &bmp) {
        if (curX + gw + 1u > atlasW) {
            curX = 1u;
            curY += shelfH + 1u;
            shelfH = 0u;
        }
        for (uint32_t y = 0; y < gh; ++y) {
            for (uint32_t x = 0; x < gw; ++x) {
                page[(curY + y) * atlasW + (curX + x)] = bmp[y * gw + x];
            }
        }
        HxFontGlyph g{};
        g.codepoint = cp;
        g.page = 0u;
        g.x = static_cast<uint16_t>(curX);
        g.y = static_cast<uint16_t>(curY);
        g.w = gw; g.h = gh;
        g.xoff = xo; g.yoff = yo;
        g.xadvance = adv;
        glyphs.push_back(g);
        curX += gw + 1u;
        if (gh > shelfH) shelfH = gh;
    };

    // ASCII 0x20..0x7E: crisp 8x12 outlined block/bar pattern unique per codepoint
    for (uint32_t cp = 0x20u; cp <= 0x7Eu; ++cp) {
        std::vector<uint8_t> bmp(8 * 12, 0u);
        if (cp != 0x20u) {
            uint32_t h = cp * 2654435761u;
            for (int y = 0; y < 12; ++y) {
                for (int x = 0; x < 7; ++x) {
                    bool border = (y == 0 || y == 11 || x == 0 || x == 6);
                    bool bit = (((h >> ((x + y * 3) & 31)) & 1u) != 0u);
                    if (border || (y >= 2 && y <= 9 && x >= 2 && x <= 4 && bit)) {
                        bmp[y * 8 + x] = border ? 255u : 192u;
                    }
                }
            }
        }
        packGlyph(cp, 8u, 12u, 0, -11, 9u, bmp);
    }

    // 4 distinct CJK test glyphs: 中(4E2D) 文(6587) 測(6E2C) 試(8A66)
    const uint32_t cjkCps[4] = { 0x4E2Du, 0x6587u, 0x6E2Cu, 0x8A66u };
    for (int idx = 0; idx < 4; ++idx) {
        std::vector<uint8_t> bmp(14 * 14, 0u);
        for (int y = 0; y < 14; ++y) {
            for (int x = 0; x < 14; ++x) {
                bool on = false;
                if (idx == 0) { // 中
                    on = (x == 6 || x == 7 || ((y == 3 || y == 9) && x >= 2 && x <= 11) ||
                          ((x == 2 || x == 11) && y >= 3 && y <= 9));
                } else if (idx == 1) { // 文
                    on = (y == 3 && x >= 1 && x <= 12) || (x == 6 && y <= 2) ||
                         (std::abs(x - (13 - y)) <= 0 && y >= 4) ||
                         (std::abs(x - y) <= 0 && y >= 4);
                } else if (idx == 2) { // 測
                    on = (x == 1 && (y == 2 || y == 6 || y == 11)) ||
                         ((x == 4 || x == 8) && y >= 2 && y <= 10) ||
                         ((y == 2 || y == 6 || y == 10) && x >= 4 && x <= 8) ||
                         (x == 12 && y >= 1 && y <= 12);
                } else { // 試
                    on = ((x == 1 || x == 4) && y >= 2 && y <= 11) ||
                         ((y == 2 || y == 6 || y == 11) && x >= 1 && x <= 4) ||
                         (y == 4 && x >= 6 && x <= 12) ||
                         (x == 9 && y >= 1 && y <= 12) ||
                         (y == 10 && x >= 6 && x <= 12);
                }
                if (on) bmp[y * 14 + x] = 255u;
            }
        }
        packGlyph(cjkCps[idx], 14u, 14u, 1, -12, 16u, bmp);
    }

    HxFontHeader hdr{};
    std::memcpy(hdr.magic, "HXFNT1", 6);
    hdr.pixel_height = 16u;
    hdr.ascent = 13;
    hdr.descent = -3;
    hdr.line_gap = 2;
    hdr.atlas_w = atlasW;
    hdr.atlas_h = atlasH;
    hdr.page_count = 1u;
    hdr.glyph_count = static_cast<uint32_t>(glyphs.size());
    hdr.flags = HX_FONT_FLAG_ALPHA8;

    std::vector<std::vector<uint8_t>> pages;
    pages.push_back(std::move(page));
    if (!writeHxf(outPath, hdr, glyphs, pages)) return false;
    std::printf("Generated synthetic HXFNT1 test font (%zu glyphs, 1 page) -> %s\n", glyphs.size(), outPath);
    return true;
}

int main(int argc, char **argv) {
    if (argc == 3 && std::strcmp(argv[1], "--make-test-font") == 0) {
        return makeTestFont(argv[2]) ? 0 : 1;
    }
    if (argc < 3) {
        std::fprintf(stderr,
            "Usage:\n"
            "  %s <input.ttf> <out.hxf> [--size 16] [--page-size 256]\n"
            "     [--em-scale] [--pixel-scale N]\n"
            "     [--charset ascii|cjk-basic|cjk-full] [--range HEX-HEX]...\n"
            "     [--text-file <utf8.txt>] [--mono] [--preview <out.bmp>]\n"
            "     [--sample-bmp <out.bmp>]\n"
            "  %s --make-test-font <out.hxf>\n",
            argv[0], argv[0]);
        return 1;
    }

    const char *ttfPath = argv[1];
    const char *outPath = argv[2];
    int pixelSize = 16;
    int pixelScale = 1;
    bool emScale = false;
    uint16_t pageSize = 256u;
    std::string charset = "cjk-basic";
    bool mono = false;
    const char *previewPath = nullptr;
    const char *sampleBmpPath = nullptr;
    std::set<uint32_t> codepoints;

    for (int i = 3; i < argc; ++i) {
        if (std::strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            pixelSize = std::clamp(std::atoi(argv[++i]), 8, 64);
        } else if (std::strcmp(argv[i], "--page-size") == 0 && i + 1 < argc) {
            int ps = std::atoi(argv[++i]);
            if (ps >= 128 && ps <= 1024) pageSize = static_cast<uint16_t>(ps);
        } else if (std::strcmp(argv[i], "--em-scale") == 0) {
            emScale = true;
        } else if (std::strcmp(argv[i], "--pixel-scale") == 0 && i + 1 < argc) {
            pixelScale = std::clamp(std::atoi(argv[++i]), 1, 4);
        } else if (std::strcmp(argv[i], "--charset") == 0 && i + 1 < argc) {
            charset = argv[++i];
        } else if (std::strcmp(argv[i], "--range") == 0 && i + 1 < argc) {
            unsigned int lo = 0u, hi = 0u;
            if (std::sscanf(argv[++i], "%x-%x", &lo, &hi) == 2) {
                addRange(codepoints, lo, hi);
            }
        } else if (std::strcmp(argv[i], "--text-file") == 0 && i + 1 < argc) {
            if (!addUtf8File(codepoints, argv[++i])) return 1;
        } else if (std::strcmp(argv[i], "--mono") == 0) {
            mono = true;
        } else if (std::strcmp(argv[i], "--preview") == 0 && i + 1 < argc) {
            previewPath = argv[++i];
        } else if (std::strcmp(argv[i], "--sample-bmp") == 0 && i + 1 < argc) {
            sampleBmpPath = argv[++i];
        }
    }
    addCharsetPreset(codepoints, charset);

    std::ifstream ifs(ttfPath, std::ios::binary | std::ios::ate);
    if (!ifs) {
        std::fprintf(stderr, "ERROR: cannot open TTF: %s\n", ttfPath);
        return 1;
    }
    std::streamsize fsz = ifs.tellg();
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> ttfData(static_cast<size_t>(fsz));
    if (!ifs.read(reinterpret_cast<char *>(ttfData.data()), fsz)) {
        std::fprintf(stderr, "ERROR: failed reading TTF: %s\n", ttfPath);
        return 1;
    }

    stbtt_fontinfo font{};
    if (!stbtt_InitFont(&font, ttfData.data(), stbtt_GetFontOffsetForIndex(ttfData.data(), 0))) {
        std::fprintf(stderr, "ERROR: stbtt_InitFont failed for %s\n", ttfPath);
        return 1;
    }

    float scale = emScale
        ? stbtt_ScaleForMappingEmToPixels(&font, static_cast<float>(pixelSize))
        : stbtt_ScaleForPixelHeight(&font, static_cast<float>(pixelSize));
    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&font, &ascent, &descent, &lineGap);

    std::vector<std::vector<uint8_t>> pages;
    pages.emplace_back(static_cast<size_t>(pageSize) * pageSize, 0u);
    std::vector<HxFontGlyph> glyphs;
    std::vector<uint8_t> tmpBmp;

    uint32_t curX = 1u, curY = 1u, shelfH = 0u;
    size_t missing = 0;

    for (uint32_t cp : codepoints) {
        int gi = stbtt_FindGlyphIndex(&font, static_cast<int>(cp));
        if (gi == 0 && cp != 0x20u) {
            missing++;
            continue;
        }
        int advW = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&font, gi, &advW, &lsb);
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetGlyphBitmapBox(&font, gi, scale, scale, &x0, &y0, &x1, &y1);
        int gw = x1 - x0;
        int gh = y1 - y0;

        int baseAdv = std::max(1, static_cast<int>(std::lround(advW * scale)));
        int baseXoff = x0;
        int baseYoff = y0;

        int srcX = 0, srcY = 0, srcW = gw, srcH = gh;
        bool hasBitmap = false;
        if (gw > 0 && gh > 0) {
            tmpBmp.assign(static_cast<size_t>(gw) * static_cast<size_t>(gh), 0u);
            stbtt_MakeGlyphBitmap(&font, tmpBmp.data(), gw, gh, gw, scale, scale, gi);
            if (mono) {
                int minX = gw, minY = gh, maxX = -1, maxY = -1;
                for (int py = 0; py < gh; ++py) {
                    uint8_t *row = tmpBmp.data() + static_cast<size_t>(py) * gw;
                    for (int px = 0; px < gw; ++px) {
                        uint8_t v = (row[px] >= 128u) ? 255u : 0u;
                        row[px] = v;
                        if (v) {
                            if (px < minX) minX = px;
                            if (px > maxX) maxX = px;
                            if (py < minY) minY = py;
                            if (py > maxY) maxY = py;
                        }
                    }
                }
                if (maxX >= minX && maxY >= minY) {
                    srcX = minX;
                    srcY = minY;
                    srcW = maxX - minX + 1;
                    srcH = maxY - minY + 1;
                    baseXoff += minX;
                    baseYoff += minY;
                    hasBitmap = true;
                }
            } else {
                hasBitmap = true;
            }
        }

        int outW = hasBitmap ? srcW * pixelScale : 0;
        int outH = hasBitmap ? srcH * pixelScale : 0;

        HxFontGlyph g{};
        g.codepoint = cp;
        g.xadvance = static_cast<uint16_t>(std::max(1, baseAdv * pixelScale));
        g.xoff = static_cast<int8_t>(std::clamp(baseXoff * pixelScale, -128, 127));
        g.yoff = static_cast<int8_t>(std::clamp(baseYoff * pixelScale, -128, 127));

        if (hasBitmap && outW > 0 && outH > 0 && outW <= pageSize - 2 && outH <= pageSize - 2) {
            if (curX + static_cast<uint32_t>(outW) + 1u > pageSize) {
                curX = 1u;
                curY += shelfH + 1u;
                shelfH = 0u;
            }
            if (curY + static_cast<uint32_t>(outH) + 1u > pageSize) {
                pages.emplace_back(static_cast<size_t>(pageSize) * pageSize, 0u);
                curX = 1u;
                curY = 1u;
                shelfH = 0u;
            }
            auto &pg = pages.back();
            for (int sy = 0; sy < srcH; ++sy) {
                const uint8_t *srow = tmpBmp.data() + static_cast<size_t>(srcY + sy) * gw + srcX;
                for (int sx = 0; sx < srcW; ++sx) {
                    uint8_t v = srow[sx];
                    if (v == 0u) continue;
                    for (int ry = 0; ry < pixelScale; ++ry) {
                        uint8_t *drow = pg.data() + static_cast<size_t>(curY + sy * pixelScale + ry) * pageSize +
                                        curX + sx * pixelScale;
                        for (int rx = 0; rx < pixelScale; ++rx) {
                            drow[rx] = v;
                        }
                    }
                }
            }
            g.page = static_cast<uint16_t>(pages.size() - 1u);
            g.x = static_cast<uint16_t>(curX);
            g.y = static_cast<uint16_t>(curY);
            g.w = static_cast<uint8_t>(std::min(outW, 255));
            g.h = static_cast<uint8_t>(std::min(outH, 255));
            curX += static_cast<uint32_t>(outW) + 1u;
            if (static_cast<uint32_t>(outH) > shelfH) shelfH = static_cast<uint32_t>(outH);
        }
        glyphs.push_back(g);
    }

    HxFontHeader hdr{};
    std::memcpy(hdr.magic, "HXFNT1", 6);
    hdr.pixel_height = static_cast<uint16_t>(pixelSize * pixelScale);
    hdr.ascent = static_cast<int16_t>(std::lround(ascent * scale) * pixelScale);
    hdr.descent = static_cast<int16_t>(std::lround(descent * scale) * pixelScale);
    hdr.line_gap = static_cast<int16_t>(std::lround(lineGap * scale) * pixelScale);
    hdr.atlas_w = pageSize;
    hdr.atlas_h = pageSize;
    hdr.page_count = static_cast<uint16_t>(pages.size());
    hdr.glyph_count = static_cast<uint32_t>(glyphs.size());
    hdr.flags = mono ? HX_FONT_FLAG_MONO1 : HX_FONT_FLAG_ALPHA8;

    if (!writeHxf(outPath, hdr, glyphs, pages)) return 1;
    if (previewPath && !pages.empty()) {
        writeBmpGray24(previewPath, pages[0].data(), pageSize, pageSize);
    }
    if (sampleBmpPath) {
        if (!renderSampleBmp(sampleBmpPath, hdr, glyphs, pages)) {
            std::fprintf(stderr, "ERROR: cannot write sample BMP: %s\n", sampleBmpPath);
            return 1;
        }
    }

    size_t totalBytes = sizeof(hdr) + glyphs.size() * sizeof(HxFontGlyph) +
                        pages.size() * static_cast<size_t>(pageSize) * pageSize;
    std::printf("Baked %zu glyphs (skipped %zu missing) into %zu page(s) %ux%u (%.2f MB) "
                "[em_scale=%d pixel_scale=%d px=%u ascent=%d descent=%d scale=%.6f] -> %s\n",
                glyphs.size(), missing, pages.size(), pageSize, pageSize,
                static_cast<double>(totalBytes) / (1024.0 * 1024.0),
                emScale ? 1 : 0, pixelScale, hdr.pixel_height,
                hdr.ascent, hdr.descent, scale, outPath);
    return glyphs.empty() ? 1 : 0;
}
