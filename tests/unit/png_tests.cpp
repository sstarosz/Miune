// Miune — tests for the PNG decoder (decodePng, loadPng) and the Image element.

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/png.hpp"
#include "miune/core/state.hpp"
#include "miune/core/widgets.hpp"
#include "png_fixtures.hpp"

using namespace miune;

namespace {

struct Runner {
    int passed = 0;
    int failed = 0;
    void check(bool ok, const char* expr, const char* file, int line) {
        if (ok) {
            ++passed;
        } else {
            ++failed;
            std::printf("  FAIL %s:%d  %s\n", file, line, expr);
        }
    }
};
static Runner g_runner;
#define CHECK(cond) g_runner.check(!!(cond), #cond, __FILE__, __LINE__)

using Bytes = std::vector<std::uint8_t>;

// ---- the pixels the fixtures hold (see make_png_fixtures.py) --------------

std::uint32_t sampleValue(int x, int y, int c, int depth) {
    if (depth == 16) return static_cast<std::uint32_t>(x * 4099 + y * 9311 + c * 5303 + 777) % 65536;
    return static_cast<std::uint32_t>(x * 37 + y * 91 + c * 53 + 11) % (1u << depth);
}
std::uint32_t paletteSize(int depth) {
    return depth == 1 ? 2 : depth == 2 ? 3 : depth == 4 ? 11 : 200;
}
std::uint8_t to8(std::uint32_t v, int depth) {
    if (depth == 16) return static_cast<std::uint8_t>(v >> 8);
    return static_cast<std::uint8_t>(v * 255 / ((1u << depth) - 1));
}

std::array<std::uint8_t, 4> expectedPixel(const PngFixture& f, int x, int y) {
    const int d = f.depth;
    auto sv = [&](int c) { return sampleValue(x, y, c, d); };
    switch (f.colorType) {
        case 0: {
            const std::uint8_t g = to8(sv(0), d);
            const bool clear = f.trns && sv(0) == sampleValue(0, 0, 0, d);
            return {g, g, g, static_cast<std::uint8_t>(clear ? 0 : 255)};
        }
        case 2: {
            const bool clear = f.trns && sv(0) == sampleValue(0, 0, 0, d) &&
                               sv(1) == sampleValue(0, 0, 1, d) && sv(2) == sampleValue(0, 0, 2, d);
            return {to8(sv(0), d), to8(sv(1), d), to8(sv(2), d),
                    static_cast<std::uint8_t>(clear ? 0 : 255)};
        }
        case 3: {
            const std::uint32_t i = sv(0) % paletteSize(d);
            const std::uint32_t alphas = std::min<std::uint32_t>(paletteSize(d), 5);
            return {static_cast<std::uint8_t>(i * 29 % 256), static_cast<std::uint8_t>(i * 71 % 256),
                    static_cast<std::uint8_t>(i * 113 % 256),
                    static_cast<std::uint8_t>(f.trns && i < alphas ? i * 50 % 256 : 255)};
        }
        case 4: {
            const std::uint8_t g = to8(sv(0), d);
            return {g, g, g, to8(sv(1), d)};
        }
        default:
            return {to8(sv(0), d), to8(sv(1), d), to8(sv(2), d), to8(sv(3), d)};
    }
}

const PngFixture& fixture(const char* name) {
    for (const PngFixture& f : pngFixtures())
        if (std::string(f.name) == name) return f;
    std::printf("no fixture %s\n", name);
    std::abort();
}

// ---- editing PNG files chunk by chunk -------------------------------------

struct Chunk {
    std::string type;
    Bytes data;
};

std::vector<Chunk> chunksOf(const Bytes& png) {
    std::vector<Chunk> out;
    std::size_t pos = 8;
    while (pos + 12 <= png.size()) {
        const std::uint32_t len = detail::png::be32(&png[pos]);
        Chunk c;
        c.type.assign(reinterpret_cast<const char*>(&png[pos + 4]), 4);
        c.data.assign(png.begin() + static_cast<std::ptrdiff_t>(pos + 8),
                      png.begin() + static_cast<std::ptrdiff_t>(pos + 8 + len));
        out.push_back(std::move(c));
        pos += len + 12;
    }
    return out;
}

void put32(Bytes& b, std::uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) b.push_back(static_cast<std::uint8_t>(v >> s));
}

Bytes pngOf(const std::vector<Chunk>& chunks) {
    Bytes b = {137, 80, 78, 71, 13, 10, 26, 10};
    for (const Chunk& c : chunks) {
        put32(b, static_cast<std::uint32_t>(c.data.size()));
        const std::size_t at = b.size();
        b.insert(b.end(), c.type.begin(), c.type.end());
        b.insert(b.end(), c.data.begin(), c.data.end());
        put32(b, detail::png::crc32(&b[at], c.data.size() + 4));
    }
    return b;
}

Chunk* find(std::vector<Chunk>& chunks, const char* type) {
    for (Chunk& c : chunks)
        if (c.type == type) return &c;
    return nullptr;
}

std::uint32_t adler32(const std::uint8_t* p, std::size_t n) {
    std::uint32_t a = 1, b = 0;
    for (std::size_t i = 0; i < n; ++i) {
        a = (a + p[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

// The raw (filtered) rows inside a one-block stored IDAT, editable; call
// fixAdler after an edit.
std::uint8_t* storedRaw(Chunk& idat) { return idat.data.data() + 2 + 5; }
void fixAdler(Chunk& idat) {
    const std::size_t rawLen = idat.data.size() - 2 - 5 - 4;
    const std::uint32_t a = adler32(storedRaw(idat), rawLen);
    for (int k = 0; k < 4; ++k)
        idat.data[idat.data.size() - 4 + static_cast<std::size_t>(k)] =
            static_cast<std::uint8_t>(a >> (24 - 8 * k));
}

std::string failure(const Bytes& png) {
    std::string error;
    const auto b = decodePng(png, &error);
    return b ? "decoded" : error;
}

// ---- tests ----------------------------------------------------------------

void test_fixtures() {
    int bad = 0;
    for (const PngFixture& f : pngFixtures()) {
        std::string error;
        const auto b = decodePng(f.bytes, &error);
        if (!b) {
            std::printf("  %s: %s\n", f.name, error.c_str());
            ++bad;
            continue;
        }
        bool same = b->width() == f.w && b->height() == f.h;
        for (int y = 0; same && y < f.h; ++y) {
            for (int x = 0; same && x < f.w; ++x) {
                const auto want = expectedPixel(f, x, y);
                const std::uint8_t* got = &b->rgba()[(static_cast<std::size_t>(y) * f.w + x) * 4];
                for (int k = 0; k < 4; ++k) {
                    if (got[k] != want[static_cast<std::size_t>(k)]) {
                        std::printf("  %s: pixel %d,%d channel %d is %d, not %d\n", f.name, x, y, k,
                                    got[k], want[static_cast<std::size_t>(k)]);
                        same = false;
                        break;
                    }
                }
            }
        }
        if (!same) ++bad;
    }
    CHECK(bad == 0);
    CHECK(pngFixtures().size() >= 50);
    std::printf("ok: %zu fixtures decode to the right pixels\n", pngFixtures().size());
}

void test_transparency_is_used() {
    // The fixtures must actually contain clear pixels, or test_fixtures would
    // not see tRNS at work.
    for (const char* name : {"ct0_d8_trns", "ct2_d16_trns", "ct3_d4_trns"}) {
        const auto b = decodePng(fixture(name).bytes);
        CHECK(b && b->rgba()[3] != 255);
    }
    std::printf("ok: transparency\n");
}

void test_not_png() {
    CHECK(failure({}) == "not a PNG file");
    CHECK(failure({1, 2, 3}) == "not a PNG file");
    Bytes jpeg = {0xFF, 0xD8, 0xFF, 0xE0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(failure(jpeg) == "not a PNG file");
    std::printf("ok: not a PNG file\n");
}

void test_every_truncation_fails() {
    const Bytes& full = fixture("ct3_d4_i1").bytes;
    int decoded = 0;
    for (std::size_t n = 0; n < full.size(); ++n) {
        const Bytes part(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(n));
        decoded += decodePng(part).has_value();
    }
    CHECK(decoded == 0);
    std::printf("ok: every truncated file fails\n");
}

void test_header_checks() {
    const Bytes& base = fixture("ct6_d8_i0").bytes;
    auto withHeader = [&](auto edit) {
        auto chunks = chunksOf(base);
        edit(find(chunks, "IHDR")->data);
        return failure(pngOf(chunks));
    };
    CHECK(withHeader([](Bytes& h) { h[8] = 4; }) == "the PNG file has an unknown pixel format");
    CHECK(withHeader([](Bytes& h) { h[9] = 5; }) == "the PNG file has an unknown pixel format");
    CHECK(withHeader([](Bytes& h) { h[9] = 3; h[8] = 16; }) ==
          "the PNG file has an unknown pixel format");
    CHECK(withHeader([](Bytes& h) { h[10] = 1; }) == "the PNG file uses an unknown method");
    CHECK(withHeader([](Bytes& h) { h[12] = 2; }) == "the PNG file uses an unknown method");
    CHECK(withHeader([](Bytes& h) { h[3] = 0; }) == "the PNG image is empty");
    // 65537 wide, and 8192 x 8193: too large, before anything is allocated.
    CHECK(withHeader([](Bytes& h) { h[0] = 0; h[1] = 1; h[2] = 0; h[3] = 1; }) ==
          "the PNG image is too large");
    CHECK(withHeader([](Bytes& h) {
              h[0] = 0; h[1] = 0; h[2] = 0x20; h[3] = 0;
              h[4] = 0; h[5] = 0; h[6] = 0x20; h[7] = 1;
          }) == "the PNG image is too large");
    // The largest size allowed, with the small data of a 13 x 7 image.
    CHECK(withHeader([](Bytes& h) {
              h[0] = 0; h[1] = 0; h[2] = 0x20; h[3] = 0;
              h[4] = 0; h[5] = 0; h[6] = 0x20; h[7] = 0;
          }) == "the image data is shorter than its size");
    // A smaller size than the data holds.
    CHECK(withHeader([](Bytes& h) { h[3] = 12; }) == "the image data is longer than its size");
    CHECK(withHeader([](Bytes& h) { h.pop_back(); }) == "the PNG header is damaged");

    auto chunks = chunksOf(base);
    chunks.insert(chunks.begin() + 1, chunks.front());
    CHECK(failure(pngOf(chunks)) == "the PNG file has two headers");
    chunks = chunksOf(base);
    std::swap(chunks[0], chunks[1]);
    CHECK(failure(pngOf(chunks)) == "the PNG file has no header");
    std::printf("ok: header checks\n");
}

void test_chunk_checks() {
    // An unknown chunk: optional ones are skipped, critical ones are not.
    auto chunks = chunksOf(fixture("ct6_d8_i0").bytes);
    chunks.insert(chunks.begin() + 1, Chunk{"abCd", {1, 2, 3}});
    CHECK(failure(pngOf(chunks)) == "decoded");
    chunks.insert(chunks.begin() + 1, Chunk{"ABCD", {1, 2, 3}});
    CHECK(failure(pngOf(chunks)) == "the PNG file has a chunk this decoder cannot read");

    // Image data in parts must not be interrupted.
    chunks = chunksOf(fixture("split_idat").bytes);
    CHECK(failure(pngOf(chunks)) == "decoded");
    for (std::size_t i = 0; i < chunks.size(); ++i) {
        if (chunks[i].type == "IDAT") {
            chunks.insert(chunks.begin() + static_cast<std::ptrdiff_t>(i + 1), Chunk{"tEXt", {'a', 0, 'b'}});
            break;
        }
    }
    CHECK(failure(pngOf(chunks)) == "the PNG image data is split");

    chunks = chunksOf(fixture("ct6_d8_i0").bytes);
    std::erase_if(chunks, [](const Chunk& c) { return c.type == "IDAT"; });
    CHECK(failure(pngOf(chunks)) == "the PNG file has no image data");
    chunks = chunksOf(fixture("ct6_d8_i0").bytes);
    std::erase_if(chunks, [](const Chunk& c) { return c.type == "IEND"; });
    CHECK(failure(pngOf(chunks)) == "the PNG file ends early");

    // Palettes.
    chunks = chunksOf(fixture("ct3_d8_i0").bytes);
    std::erase_if(chunks, [](const Chunk& c) { return c.type == "PLTE"; });
    CHECK(failure(pngOf(chunks)) == "the PNG palette is missing");
    chunks = chunksOf(fixture("ct3_d8_i0").bytes);
    find(chunks, "PLTE")->data.push_back(0);
    CHECK(failure(pngOf(chunks)) == "the PNG palette is damaged");
    chunks = chunksOf(fixture("ct3_d1_trns").bytes);   // 2 colors, more alphas
    find(chunks, "tRNS")->data.assign(3, 0);
    CHECK(failure(pngOf(chunks)) == "the PNG transparency is damaged");
    chunks = chunksOf(fixture("ct0_d8_trns").bytes);
    find(chunks, "tRNS")->data.push_back(0);
    CHECK(failure(pngOf(chunks)) == "the PNG transparency is damaged");
    std::printf("ok: chunk checks\n");
}

void test_checksums() {
    // As on Windows: a wrong chunk checksum is tolerated, and an optional
    // chunk with one is skipped. The zlib checksum may be missing, but not
    // wrong.
    Bytes png = fixture("ct0_d8_trns").bytes;
    auto chunks = chunksOf(png);
    std::size_t pos = 8;
    for (const Chunk& c : chunks) {
        const std::size_t crcAt = pos + 8 + c.data.size();
        if (c.type == "IDAT" || c.type == "tRNS") png[crcAt] ^= 0x55;
        pos = crcAt + 4;
    }
    const auto b = decodePng(png);
    CHECK(b.has_value());
    CHECK(b && b->rgba()[3] == 255);   // the transparency was dropped

    chunks = chunksOf(fixture("stored").bytes);
    Chunk& idat = *find(chunks, "IDAT");
    idat.data.back() ^= 1;
    CHECK(failure(pngOf(chunks)) == "the image data has a bad checksum");
    idat.data.resize(idat.data.size() - 4);
    CHECK(failure(pngOf(chunks)) == "decoded");
    std::printf("ok: checksums\n");
}

void test_raw_data_checks() {
    auto edited = [](const char* name, auto edit) {
        auto chunks = chunksOf(fixture(name).bytes);
        Chunk& idat = *find(chunks, "IDAT");
        edit(storedRaw(idat));
        fixAdler(idat);
        return failure(pngOf(chunks));
    };
    CHECK(edited("stored", [](std::uint8_t*) {}) == "decoded");
    CHECK(edited("stored", [](std::uint8_t* raw) { raw[0] = 5; }) ==
          "the PNG image data has a bad filter");
    // 200 colors in the palette; index 250 is not one of them.
    CHECK(edited("stored_palette", [](std::uint8_t* raw) { raw[0] = 0; raw[3] = 250; }) ==
          "the PNG image uses a color its palette lacks");
    std::printf("ok: raw data checks\n");
}

void test_inflate_checks() {
    using detail::png::inflateZlib;
    Bytes out;
    auto inflate = [&](Bytes z, std::size_t expected) {
        const char* e = inflateZlib(z.data(), z.size(), expected, out);
        return std::string(e ? e : "ok");
    };
    // An empty stored block, then the checksum of nothing.
    CHECK(inflate({0x78, 0x01, 0x01, 0x00, 0x00, 0xFF, 0xFF, 0, 0, 0, 1}, 0) == "ok");
    CHECK(inflate({0x78, 0x01, 0x01, 0x00, 0x00, 0xFF, 0xFF}, 0) == "ok");
    CHECK(inflate({0x78, 0x01, 0x01, 0x00, 0x00, 0xFF, 0xFF, 0, 0, 0, 1}, 1) ==
          "the image data is shorter than its size");
    CHECK(inflate({0x78, 0x01, 0x01, 0x00, 0x00, 0xFE, 0xFF, 0, 0, 0, 1}, 0) ==
          "the compressed data has a bad stored block");
    CHECK(inflate({0x79, 0x01, 0x01, 0, 0, 0xFF, 0xFF}, 0) == "the compressed data has a bad zlib header");
    CHECK(inflate({0x78, 0x20, 0x01, 0, 0, 0xFF, 0xFF}, 0) ==
          "the compressed data needs a preset dictionary");
    CHECK(inflate({0x78, 0x01, 0x07, 0, 0, 0, 0, 0}, 0) == "the compressed data has a bad block type");
    // A fixed block whose first code is a distance back past the start.
    // (Code 257 = length 3 is 0000001; distance code 0 is 00000.)
    CHECK(inflate({0x78, 0x01, 0x03, 0x02, 0x00, 0, 0, 0, 0, 0}, 3) ==
          "the compressed data reaches before its start");
    std::printf("ok: inflate checks\n");
}

void test_fuzz() {
    // Damaged files must fail cleanly (run under ASan in CI).
    std::mt19937 rng(1234);
    const auto& all = pngFixtures();
    int decoded = 0;
    for (int it = 0; it < 30000; ++it) {
        Bytes b = all[rng() % all.size()].bytes;
        const int edits = 1 + static_cast<int>(rng() % 4);
        for (int k = 0; k < edits && !b.empty(); ++k) {
            const std::size_t at = rng() % b.size();
            switch (rng() % 5) {
                case 0: b[at] ^= static_cast<std::uint8_t>(1u << (rng() % 8)); break;
                case 1: b[at] = static_cast<std::uint8_t>(rng()); break;
                case 2: b.resize(at); break;
                case 3: b.insert(b.begin() + static_cast<std::ptrdiff_t>(at), static_cast<std::uint8_t>(rng())); break;
                default: b.erase(b.begin() + static_cast<std::ptrdiff_t>(at)); break;
            }
        }
        std::string error;
        const auto bmp = decodePng(b, &error);
        if (bmp) {
            ++decoded;
            CHECK(bmp->rgba().size() == static_cast<std::size_t>(bmp->width()) * bmp->height() * 4);
        } else {
            CHECK(!error.empty());   // a failure always says why
        }
    }
    // Random zlib streams: dynamic headers with any code lengths.
    Bytes out;
    for (int it = 0; it < 30000; ++it) {
        Bytes z = {0x78, 0x9C};
        const std::size_t n = 1 + rng() % 200;
        for (std::size_t k = 0; k < n; ++k) z.push_back(static_cast<std::uint8_t>(rng()));
        if (rng() % 2) z[2] = static_cast<std::uint8_t>((z[2] & ~6u) | 4u);   // a dynamic block
        detail::png::inflateZlib(z.data(), z.size(), rng() % 5000, out);
    }
    CHECK(decoded > 0);   // some edits are harmless (in a skipped chunk)
    std::printf("ok: fuzzing (%d of 30000 damaged files still decoded)\n", decoded);
}

void test_load_file() {
    const auto dir = std::filesystem::temp_directory_path();
    const auto path = dir / "miune_png_test.png";
    {
        std::ofstream f(path, std::ios::binary);
        const Bytes& b = fixture("large_rgba").bytes;
        f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    }
    std::string error;
    const auto b = loadPng(path, &error);
    CHECK(b && b->width() == 61 && b->height() == 47);
    std::filesystem::remove(path);
    CHECK(!loadPng(path, &error));
    CHECK(error == "the file cannot be opened");
    std::printf("ok: loadPng\n");
}

void test_encode() {
    // Every byte value, in a bitmap bigger than one stored deflate block.
    std::vector<std::uint8_t> rgba(std::size_t{150} * 130 * 4);
    for (std::size_t i = 0; i < rgba.size(); ++i) rgba[i] = static_cast<std::uint8_t>(i * 7 + i / 600);
    const Bitmap b(150, 130, rgba);
    std::string error;
    const auto back = decodePng(encodePng(b), &error);
    CHECK(error.empty());
    CHECK(back && back->width() == 150 && back->height() == 130 && back->rgba() == rgba);

    const auto one = decodePng(encodePng(Bitmap(1, 1, {1, 2, 3, 4})));
    CHECK(one && one->rgba() == (std::vector<std::uint8_t>{1, 2, 3, 4}));
    CHECK(encodePng(Bitmap{}).empty());

    const auto path = std::filesystem::temp_directory_path() / "miune_png_save_test.png";
    CHECK(savePng(b, path, &error));
    const auto loaded = loadPng(path);
    CHECK(loaded && loaded->rgba() == rgba);
    std::filesystem::remove(path);
    CHECK(!savePng(Bitmap{}, path, &error));
    CHECK(error == "the bitmap is empty");
    CHECK(!savePng(b, std::filesystem::temp_directory_path() / "no such folder" / "x.png", &error));
    CHECK(error == "the file cannot be created");
    std::printf("ok: encodePng and savePng\n");
}

void test_bitmap_shares_pixels() {
    Bitmap a(1, 1, {1, 2, 3, 4});
    const Bitmap b = a;
    CHECK(&std::as_const(a).rgba() == &b.rgba());   // shared
    a.rgba()[0] = 9;                                 // copied first
    CHECK(b.rgba()[0] == 1 && std::as_const(a).rgba()[0] == 9);
    CHECK(a.contentId() != b.contentId());
    Bitmap empty;
    CHECK(empty.empty() && empty.rgba().empty());
    empty.rgba();   // an edit of nothing does not crash
    std::printf("ok: bitmaps share their pixels\n");
}

// ---- the Image element ----------------------------------------------------

struct ImageCanvas : Canvas {
    struct Draw {
        std::uint64_t id;
        RectF dest;
        bool clipped;
    };
    std::vector<Draw> draws;
    std::vector<Rect> clips;
    void beginFrame() override {}
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        return Size{static_cast<int>(text.size()) * 7, 14};
    }
    void pushClip(const Rect& r) override { clips.push_back(r); }
    void popClip() override { clips.pop_back(); }
    void fillRect(const Rect&, Color) override {}
    void fillRoundedRect(const Rect&, float, Color) override {}
    void strokeRoundedRect(const Rect&, float, float, Color) override {}
    void drawText(std::string_view, const Font&, Color, int, int) override {}
    void drawImage(const Bitmap& b, const RectF& dest, float, float, float) override {
        draws.push_back({b.contentId(), dest, !clips.empty()});
    }
};

Bitmap solid(int w, int h) {
    return Bitmap(w, h, Bytes(static_cast<std::size_t>(w) * h * 4, 200));
}

struct ImageScene {
    ImageCanvas cv;
    Composer comp;
    explicit ImageScene(Composer::RootFn root, int w = 300, int h = 200) : comp(std::move(root)) {
        comp.setMeasureCanvas(&cv);
        comp.setViewport(w, h);
        comp.update();
        draw();
    }
    void draw() {
        cv.draws.clear();
        comp.draw(cv);
    }
    Rect bounds() const { return image()->bounds; }
    Node* image() const { return findImage(comp.rootNode()); }
    static Node* findImage(Node* n) {
        if (!n) return nullptr;
        if (n->kind == NodeKind::Image) return n;
        return n->contentGroup ? findImage(*n->contentGroup) : nullptr;
    }
    static Node* findImage(Group& g) {
        for (auto& e : g.children) {
            Node* found = e.kind == SlotEntry::Kind::Node ? findImage(e.node.get())
                          : e.group                       ? findImage(*e.group)
                                                          : nullptr;
            if (found) return found;
        }
        return nullptr;
    }
};

bool near(const RectF& a, const RectF& b) {
    auto eq = [](float x, float y) { return std::abs(x - y) < 0.01f; };
    return eq(a.x, b.x) && eq(a.y, b.y) && eq(a.w, b.w) && eq(a.h, b.h);
}

void test_image_size() {
    const Bitmap b = solid(40, 20);
    {
        ImageScene s(elementRoot([b]() -> Element { return Image(b); }));
        CHECK(s.bounds().w == 40 && s.bounds().h == 20);   // a pixel per DIP
        CHECK(s.cv.draws.size() == 1 && near(s.cv.draws[0].dest, RectF(0, 0, 40, 20)));
        CHECK(!s.cv.draws[0].clipped);
    }
    {   // Too wide for its place: smaller, the same shape.
        ImageScene s(elementRoot([b]() -> Element { return Column(Image(b)); }), 30, 200);
        CHECK(s.bounds().w == 30 && s.bounds().h == 15);
    }
    {   // Padding goes around it.
        ImageScene s(elementRoot([b]() -> Element { return Image(b, Modifier{}.padding(5)); }));
        CHECK(s.bounds().w == 50 && s.bounds().h == 30);
        CHECK(near(s.cv.draws[0].dest, RectF(5, 5, 40, 20)));
    }
    {   // An empty bitmap takes no room and draws nothing.
        ImageScene s(elementRoot([]() -> Element { return Image(Bitmap{}); }));
        CHECK(s.image() && s.bounds().w == 0 && s.bounds().h == 0 && s.cv.draws.empty());
    }
    std::printf("ok: image size\n");
}

void test_content_scale() {
    const Bitmap b = solid(40, 20);
    auto drawn = [&](ContentScale scale) {
        ImageScene s(elementRoot([b, scale]() -> Element {
            return Image(b, Modifier{}.size(30, 30), scale);
        }));
        return s.cv.draws.at(0);
    };
    const auto fit = drawn(ContentScale::Fit);
    CHECK(near(fit.dest, RectF(0, 7.5f, 30, 15)) && !fit.clipped);
    const auto crop = drawn(ContentScale::Crop);
    CHECK(near(crop.dest, RectF(-15, 0, 60, 30)) && crop.clipped);
    const auto fill = drawn(ContentScale::FillBounds);
    CHECK(near(fill.dest, RectF(0, 0, 30, 30)) && !fill.clipped);
    const auto none = drawn(ContentScale::None);
    CHECK(near(none.dest, RectF(-5, 5, 40, 20)) && none.clipped);
    std::printf("ok: content scale\n");
}

void test_image_recomposes() {
    const Bitmap a = solid(10, 10), b = solid(20, 10);
    State<bool> second = mutableStateOf(false);
    ImageScene s(elementRoot([a, b, second]() -> Element {
        return Image(second.value() ? b : a);
    }));
    CHECK(s.cv.draws.at(0).id == a.contentId());
    second = true;
    CHECK(s.comp.update());
    s.draw();
    CHECK(s.cv.draws.at(0).id == b.contentId() && s.bounds().w == 20);
    std::printf("ok: a new bitmap is drawn\n");
}

void test_classic_api() {
    const Bitmap b = solid(8, 4);
    ImageScene s([b](ComposeScope& c) { Image(c, b, Modifier{}.size(16, 16), ContentScale::FillBounds); });
    CHECK(s.cv.draws.size() == 1 && near(s.cv.draws[0].dest, RectF(0, 0, 16, 16)));
    std::printf("ok: classic API\n");
}

} // namespace

int main() {
    test_fixtures();
    test_transparency_is_used();
    test_not_png();
    test_every_truncation_fails();
    test_header_checks();
    test_chunk_checks();
    test_checksums();
    test_raw_data_checks();
    test_inflate_checks();
    test_fuzz();
    test_load_file();
    test_encode();
    test_bitmap_shares_pixels();
    test_image_size();
    test_content_scale();
    test_image_recomposes();
    test_classic_api();
    std::printf("PNG tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
