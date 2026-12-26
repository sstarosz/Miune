// Miune — text for the Vulkan backend on Linux. See text_engine.hpp.
//
//   - fonts:   fontconfig picks the font for a family and weight, and further
//              fonts for characters that one lacks;
//   - layout:  HarfBuzz shapes, with unhinted advances, so text keeps its
//              natural spacing at every size;
//   - raster:  FreeType, one glyph at a time, at 4 horizontal subpixel offsets.
//              Smoothing and hinting follow the user's fontconfig settings.
//
// Text of one direction is laid out in full. In mixed text whole runs are
// ordered by the direction of the first letter; there is no complete Unicode
// bidirectional algorithm.
#include "text_cache.hpp"
#include "text_engine.hpp"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_LCD_FILTER_H
#include FT_MULTIPLE_MASTERS_H
#include FT_OUTLINE_H
#include <hb-ft.h>
#include <hb.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace miune {
inline namespace v1 {
namespace detail {

namespace {

template <auto Destroy> struct Destroyer {
    template <typename Object> void operator()(Object* object) const { Destroy(object); }
};
using ConfigPtr = std::unique_ptr<FcConfig, Destroyer<FcConfigDestroy>>;
using PatternPtr = std::unique_ptr<FcPattern, Destroyer<FcPatternDestroy>>;
using FontSetPtr = std::unique_ptr<FcFontSet, Destroyer<FcFontSetDestroy>>;
using LibraryPtr = std::unique_ptr<FT_LibraryRec_, Destroyer<FT_Done_FreeType>>;
using FacePtr = std::unique_ptr<FT_FaceRec_, Destroyer<FT_Done_Face>>;
using ShaperPtr = std::unique_ptr<hb_font_t, Destroyer<hb_font_destroy>>;
using BufferPtr = std::unique_ptr<hb_buffer_t, Destroyer<hb_buffer_destroy>>;

// Glyph cache key layout (58 bits used):
//   [57..44] face id (14 bits)   [43..28] glyph index (16 bits)
//   [27..2]  em size in 1/64 px (26 bits)   [1..0] subpixel x step
constexpr int kSubpixelSteps = 4;
constexpr std::uint32_t kFaceMask = 0x3FFF;
constexpr std::uint32_t kGlyphMask = 0xFFFF;
constexpr std::uint32_t kSizeMask = (1u << 26) - 1;

constexpr std::uint64_t makeKey(std::uint32_t face, std::uint32_t glyph, std::uint32_t size,
                                std::uint32_t step) {
    return (static_cast<std::uint64_t>(face & kFaceMask) << 44) |
           (static_cast<std::uint64_t>(glyph & kGlyphMask) << 28) |
           (static_cast<std::uint64_t>(size & kSizeMask) << 2) | step;
}

// HarfBuzz positions are whole numbers: this many to a font unit of size 1.
constexpr float kShapeUnits = 1024.f;

// The font Miune uses by default is a Windows one; elsewhere it stands for the
// desktop's own.
constexpr std::string_view kWindowsUiFont = "Segoe UI";
constexpr const char* kDesktopFont = "sans-serif";

struct Face {
    FacePtr outlines;
    ShaperPtr shaper;   // scaled to kShapeUnits an em
    float ascent = 0;   // of a font of size 1
    float lineHeight = 0;
    int loadFlags = FT_LOAD_TARGET_LIGHT;
};

// A font as the app names it: the faces to try for a character, best first.
struct FontChoice {
    FontSetPtr candidates;
    PatternPtr request;
    std::vector<int> faceIds;   // by candidate: a face id, or one of these
    static constexpr int kNotLoaded = -1;
    static constexpr int kUnusable = -2;
};

struct Run {
    int face = 0;
    hb_script_t script = HB_SCRIPT_COMMON;
    std::size_t begin = 0;   // bytes of the line
    std::size_t end = 0;
};

struct ShapedGlyph {
    int face = 0;
    std::uint32_t glyph = 0;
    float x = 0;   // DIPs from the line's start and baseline
    float y = 0;
};

struct Line {
    std::vector<ShapedGlyph> glyphs;
    float width = 0;
    float ascent = 0;
    float height = 0;
};

struct Character {
    char32_t code = 0;
    std::size_t length = 1;
};

// The character at `at`; U+FFFD for bytes that are not UTF-8.
Character characterAt(std::string_view text, std::size_t at) {
    constexpr char32_t kReplacement = 0xFFFD;
    const auto lead = static_cast<std::uint8_t>(text[at]);
    if (lead < 0x80) return {lead, 1};
    const std::size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 0;
    if (length == 0 || lead >= 0xF8 || at + length > text.size()) return {kReplacement, 1};
    char32_t code = lead & (0x7Fu >> length);
    for (std::size_t i = 1; i < length; ++i) {
        const auto next = static_cast<std::uint8_t>(text[at + i]);
        if ((next & 0xC0) != 0x80) return {kReplacement, 1};
        code = (code << 6) | (next & 0x3Fu);
    }
    return {code, length};
}

bool isControl(char32_t code) { return code < 0x20 || code == 0x7F; }

// Stays in the font of the character before it: marks, joiners, variation
// selectors and spaces.
bool followsPrevious(char32_t code) {
    switch (hb_unicode_general_category(hb_unicode_funcs_get_default(), code)) {
    case HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_FORMAT:
    case HB_UNICODE_GENERAL_CATEGORY_SPACE_SEPARATOR: return true;
    default: return false;
    }
}

bool isNeutral(hb_script_t script) {
    return script == HB_SCRIPT_COMMON || script == HB_SCRIPT_INHERITED ||
           script == HB_SCRIPT_UNKNOWN;
}

bool isRightToLeft(hb_script_t script) {
    return hb_script_get_horizontal_direction(script) == HB_DIRECTION_RTL;
}

int intOf(const FcPattern* pattern, const char* property, int fallback) {
    int value = fallback;
    return FcPatternGetInteger(pattern, property, 0, &value) == FcResultMatch ? value : fallback;
}

bool boolOf(const FcPattern* pattern, const char* property, bool fallback) {
    FcBool value = fallback ? FcTrue : FcFalse;
    return FcPatternGetBool(pattern, property, 0, &value) == FcResultMatch ? value != FcFalse
                                                                           : fallback;
}

int loadFlagsOf(const FcPattern* pattern) {
    if (!boolOf(pattern, FC_HINTING, true)) return FT_LOAD_NO_HINTING;
    // Only light hinting keeps the horizontal shape, which subpixel positions
    // need.
    return intOf(pattern, FC_HINT_STYLE, FC_HINT_SLIGHT) == FC_HINT_NONE ? FT_LOAD_NO_HINTING
                                                                         : FT_LOAD_TARGET_LIGHT;
}

} // namespace

struct TextEngine::Impl {
    ConfigPtr config;
    LibraryPtr library; // before the faces, which it owns
    std::vector<Face> faces;
    std::unordered_map<std::string, int> faceByFile; // "file#index#variations"
    std::unordered_map<std::string, FontChoice> choices;
    BufferPtr buffer;
    TextCache<std::vector<Line>> shaped;
    float dpiScale = 1.f;
    TextRenderParams params;
    bool systemSubpixel = false; // the user's smoothing uses the R, G, B stripes
    bool blueFirst = false;      // the stripes are B, G, R

    FontChoice& choiceFor(const Font& font);
    int faceOf(FontChoice& choice, std::size_t candidate);
    int loadFace(const FcPattern* font);
    int faceFor(FontChoice& choice, char32_t code);
    std::vector<Run> itemize(FontChoice& choice, std::string_view line);
    Line shapeLine(FontChoice& choice, std::string_view line, float size);
    std::vector<Line> shape(std::string_view text, const Font& font);
    const std::vector<Line>& linesOf(std::string_view text, const Font& font) {
        return shaped.at(text, font, [&] { return shape(text, font); });
    }
};

FontChoice& TextEngine::Impl::choiceFor(const Font& font) {
    std::string key = font.family + '#' + std::to_string(static_cast<int>(font.weight));
    if (const auto known = choices.find(key); known != choices.end()) return known->second;

    FontChoice choice;
    choice.request.reset(FcPatternCreate());
    const char* family = font.family == kWindowsUiFont ? kDesktopFont : font.family.c_str();
    FcPatternAddString(choice.request.get(), FC_FAMILY,
                       reinterpret_cast<const FcChar8*>(family));
    FcPatternAddInteger(choice.request.get(), FC_WEIGHT,
                        FcWeightFromOpenType(static_cast<int>(font.weight)));
    FcPatternAddBool(choice.request.get(), FC_SCALABLE, FcTrue);
    FcConfigSubstitute(config.get(), choice.request.get(), FcMatchPattern);
    FcDefaultSubstitute(choice.request.get());
    FcResult result = FcResultNoMatch;
    choice.candidates.reset(
        FcFontSort(config.get(), choice.request.get(), FcTrue, nullptr, &result));
    if (choice.candidates)
        choice.faceIds.assign(static_cast<std::size_t>(choice.candidates->nfont),
                              FontChoice::kNotLoaded);
    return choices.emplace(std::move(key), std::move(choice)).first->second;
}

int TextEngine::Impl::faceOf(FontChoice& choice, std::size_t candidate) {
    int& id = choice.faceIds[candidate];
    if (id == FontChoice::kNotLoaded) {
        const PatternPtr font(FcFontRenderPrepare(config.get(), choice.request.get(),
                                                  choice.candidates->fonts[candidate]));
        // Glyphs are drawn in one color, which a color font has no shapes for.
        id = font && !boolOf(font.get(), FC_COLOR, false) ? loadFace(font.get())
                                                          : FontChoice::kUnusable;
    }
    return id;
}

int TextEngine::Impl::loadFace(const FcPattern* font) {
    FcChar8* file = nullptr;
    if (FcPatternGetString(font, FC_FILE, 0, &file) != FcResultMatch) return FontChoice::kUnusable;
    const int index = intOf(font, FC_INDEX, 0);
    FcChar8* variations = nullptr;
    if (FcPatternGetString(font, FC_FONT_VARIATIONS, 0, &variations) != FcResultMatch)
        variations = nullptr;
    const std::string path = reinterpret_cast<const char*>(file);
    const std::string axes = variations ? reinterpret_cast<const char*>(variations) : "";
    const std::string key = path + '#' + std::to_string(index) + '#' + axes;
    if (const auto known = faceByFile.find(key); known != faceByFile.end()) return known->second;

    int& id = faceByFile.emplace(key, FontChoice::kUnusable).first->second;
    if (faces.size() > kFaceMask) return id;
    FT_Face opened = nullptr;
    if (FT_New_Face(library.get(), path.c_str(), index, &opened) != 0) return id;
    Face face;
    face.outlines.reset(opened);
    if (!FT_IS_SCALABLE(opened)) return id;

    if (!axes.empty() && FT_HAS_MULTIPLE_MASTERS(opened)) {
        FT_MM_Var* info = nullptr;
        if (FT_Get_MM_Var(opened, &info) == 0) {
            std::vector<FT_Fixed> design(info->num_axis);
            FT_Get_Var_Design_Coordinates(opened, info->num_axis, design.data());
            for (std::size_t from = 0; from < axes.size();) {
                const std::size_t to = std::min(axes.find(',', from), axes.size());
                hb_variation_t wanted{};
                if (hb_variation_from_string(axes.data() + from, static_cast<int>(to - from),
                                             &wanted)) {
                    for (FT_UInt axis = 0; axis < info->num_axis; ++axis) {
                        if (info->axis[axis].tag == wanted.tag)
                            design[axis] = std::lround(wanted.value * 65536.f);
                    }
                }
                from = to + 1;
            }
            FT_Set_Var_Design_Coordinates(opened, info->num_axis, design.data());
            FT_Done_MM_Var(library.get(), info);
        }
    }

    // FreeType's font at one em of kShapeUnits, without hinting: HarfBuzz takes
    // the variations from it, and the positions are those of any size.
    FT_Set_Char_Size(opened, 0, static_cast<FT_F26Dot6>(kShapeUnits), 0, 0);
    face.shaper.reset(hb_ft_font_create_referenced(opened));
    // A copy that reads the font tables itself, so that sizing the face for
    // drawing does not change it.
    const auto scale = static_cast<int>(kShapeUnits);
    hb_font_t* shaper = hb_font_create(hb_font_get_face(face.shaper.get()));
    unsigned int coordCount = 0;
    const int* coords = hb_font_get_var_coords_normalized(face.shaper.get(), &coordCount);
    hb_font_set_var_coords_normalized(shaper, coords, coordCount);
    hb_font_set_scale(shaper, scale, scale);
    face.shaper.reset(shaper);

    hb_font_extents_t extents{};
    hb_font_get_h_extents(shaper, &extents);
    face.ascent = static_cast<float>(extents.ascender) / kShapeUnits;
    face.lineHeight =
        static_cast<float>(extents.ascender - extents.descender + extents.line_gap) / kShapeUnits;
    face.loadFlags = loadFlagsOf(font);
    id = static_cast<int>(faces.size());
    faces.push_back(std::move(face));
    return id;
}

// The best face that has the character; the best of all when none has. -1
// without any font.
int TextEngine::Impl::faceFor(FontChoice& choice, char32_t code) {
    int first = -1;
    for (std::size_t i = 0; i < choice.faceIds.size(); ++i) {
        FcCharSet* covered = nullptr;
        const bool has = FcPatternGetCharSet(choice.candidates->fonts[i], FC_CHARSET, 0,
                                             &covered) == FcResultMatch &&
                         FcCharSetHasChar(covered, code) != FcFalse;
        if (!has && first >= 0) continue;
        const int face = faceOf(choice, i);
        if (face < 0) continue;
        if (has) return face;
        first = face;
    }
    return first;
}

// Cuts a line where the font or the script changes.
std::vector<Run> TextEngine::Impl::itemize(FontChoice& choice, std::string_view line) {
    std::vector<Run> runs;
    for (std::size_t at = 0; at < line.size();) {
        const Character c = characterAt(line, at);
        const hb_script_t script =
            hb_unicode_script(hb_unicode_funcs_get_default(), c.code);
        hb_codepoint_t glyph = 0;
        const bool stays =
            !runs.empty() && followsPrevious(c.code) &&
            hb_font_get_nominal_glyph(
                faces[static_cast<std::size_t>(runs.back().face)].shaper.get(), c.code, &glyph);
        const int face = stays ? runs.back().face : faceFor(choice, c.code);
        if (face < 0) return {};
        const bool sameScript = !runs.empty() && (isNeutral(script) ||
                                                  isNeutral(runs.back().script) ||
                                                  script == runs.back().script);
        if (sameScript && face == runs.back().face) {
            if (isNeutral(runs.back().script)) runs.back().script = script;
        } else {
            runs.push_back({.face = face, .script = script, .begin = at});
        }
        at += c.length;
        runs.back().end = at;
    }
    return runs;
}

Line TextEngine::Impl::shapeLine(FontChoice& choice, std::string_view line, float size) {
    Line shaped;
    const auto grow = [&](int face) {
        const Face& metrics = faces[static_cast<std::size_t>(face)];
        shaped.ascent = std::max(shaped.ascent, metrics.ascent * size);
        shaped.height = std::max(shaped.height, metrics.lineHeight * size);
    };
    if (const int main = faceFor(choice, U' '); main >= 0) grow(main);

    std::vector<Run> runs = itemize(choice, line);
    const auto lettered = std::ranges::find_if(
        runs, [](const Run& run) { return !isNeutral(run.script); });
    if (lettered != runs.end() && isRightToLeft(lettered->script)) std::ranges::reverse(runs);

    const float scale = size / kShapeUnits;
    for (const Run& run : runs) {
        grow(run.face);
        hb_buffer_t* glyphs = buffer.get();
        hb_buffer_clear_contents(glyphs);
        hb_buffer_add_utf8(glyphs, line.data(), static_cast<int>(line.size()),
                           static_cast<unsigned int>(run.begin),
                           static_cast<int>(run.end - run.begin));
        hb_buffer_set_script(glyphs, isNeutral(run.script) ? HB_SCRIPT_LATIN : run.script);
        hb_buffer_set_direction(glyphs, isRightToLeft(run.script) ? HB_DIRECTION_RTL
                                                                  : HB_DIRECTION_LTR);
        hb_buffer_guess_segment_properties(glyphs); // the language
        hb_shape(faces[static_cast<std::size_t>(run.face)].shaper.get(), glyphs, nullptr, 0);
        unsigned int count = 0;
        const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(glyphs, &count);
        const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(glyphs, &count);
        for (unsigned int i = 0; i < count; ++i) {
            shaped.glyphs.push_back(
                {.face = run.face,
                 .glyph = infos[i].codepoint,
                 .x = shaped.width + static_cast<float>(positions[i].x_offset) * scale,
                 .y = -static_cast<float>(positions[i].y_offset) * scale});
            shaped.width += static_cast<float>(positions[i].x_advance) * scale;
        }
    }
    return shaped;
}

std::vector<Line> TextEngine::Impl::shape(std::string_view text, const Font& font) {
    FontChoice& choice = choiceFor(font);
    std::vector<Line> lines;
    for (std::size_t from = 0; from <= text.size();) {
        const std::size_t to = std::min(text.find('\n', from), text.size());
        std::string line(text.substr(from, to - from));
        std::erase(line, '\r');
        std::ranges::replace_if(
            line, [](char c) { return isControl(static_cast<std::uint8_t>(c)); }, ' ');
        lines.push_back(shapeLine(choice, line, font.size));
        from = to + 1;
    }
    return lines;
}

TextEngine::TextEngine() : impl_(new Impl()) {}
TextEngine::~TextEngine() = default;

bool TextEngine::init() {
    if (ok()) return true;
    impl_->config.reset(FcInitLoadConfigAndFonts());
    FT_Library library = nullptr;
    if (!impl_->config || FT_Init_FreeType(&library) != 0) return false;
    impl_->library.reset(library);
    // Without effect in a FreeType that spaces the stripes itself.
    FT_Library_SetLcdFilter(library, FT_LCD_FILTER_LIGHT);
    impl_->buffer.reset(hb_buffer_create());

    const PatternPtr request(FcPatternCreate());
    FcConfigSubstitute(impl_->config.get(), request.get(), FcMatchPattern);
    FcDefaultSubstitute(request.get());
    FcResult result = FcResultNoMatch;
    const PatternPtr font(FcFontMatch(impl_->config.get(), request.get(), &result));
    if (font) {
        const int stripes = intOf(font.get(), FC_RGBA, FC_RGBA_NONE);
        impl_->systemSubpixel = boolOf(font.get(), FC_ANTIALIAS, true) &&
                                (stripes == FC_RGBA_RGB || stripes == FC_RGBA_BGR);
        impl_->blueFirst = stripes == FC_RGBA_BGR;
    }
    // Windows' own defaults, so text is about as dark there as here.
    impl_->params = {.gamma = 1.8f, .grayscaleContrast = 1.f, .clearTypeContrast = 0.5f};
    return true;
}

bool TextEngine::ok() const { return impl_->library && impl_->buffer; }

void TextEngine::setDpiScale(float scale) { impl_->dpiScale = std::max(0.25f, scale); }

void TextEngine::setClearTypeAllowed(bool allowed) {
    impl_->params.clearType = allowed && impl_->systemSubpixel;
}

const TextRenderParams& TextEngine::params() const { return impl_->params; }

Size TextEngine::measure(std::string_view text, const Font& font) {
    if (!ok() || text.empty()) return {};
    float width = 0;
    float height = 0;
    for (const Line& line : impl_->linesOf(text, font)) {
        width = std::max(width, line.width);
        height += line.height;
    }
    return {static_cast<int>(std::ceil(width)), static_cast<int>(std::ceil(height))};
}

bool TextEngine::layout(std::string_view text, const Font& font, Point at, float scale,
                        Point offset, std::vector<PlacedGlyph>& out) {
    if (!ok() || text.empty()) return false;
    const float pixels = scale * impl_->dpiScale; // for a DIP
    const auto size = static_cast<std::uint32_t>(
        std::clamp(std::lround(font.size * pixels * 64.f), 1L, static_cast<long>(kSizeMask)));
    float top = at.y;
    for (const Line& line : impl_->linesOf(text, font)) {
        for (const ShapedGlyph& glyph : line.glyphs) {
            const float x = (at.x + glyph.x) * pixels + offset.x * impl_->dpiScale;
            const float y = (top + line.ascent + glyph.y) * pixels + offset.y * impl_->dpiScale;
            const long steps = std::lround(x * kSubpixelSteps);
            const long pixel = static_cast<long>(
                std::floor(static_cast<float>(steps) / kSubpixelSteps));
            out.push_back({.key = makeKey(static_cast<std::uint32_t>(glyph.face), glyph.glyph,
                                          size,
                                          static_cast<std::uint32_t>(steps -
                                                                     pixel * kSubpixelSteps)),
                           .x = static_cast<int>(pixel),
                           .y = static_cast<int>(std::lround(y))});
        }
        top += line.height;
    }
    return true;
}

bool TextEngine::rasterize(std::uint64_t key, GlyphBitmap& out) {
    out = {};
    const auto id = static_cast<std::size_t>((key >> 44) & kFaceMask);
    if (!ok() || id >= impl_->faces.size()) return false;
    const Face& source = impl_->faces[id];
    FT_Face face = source.outlines.get();
    if (FT_Set_Char_Size(face, 0, static_cast<FT_F26Dot6>((key >> 2) & kSizeMask), 0, 0) != 0)
        return false;
    if (FT_Load_Glyph(face, static_cast<FT_UInt>((key >> 28) & kGlyphMask),
                      FT_LOAD_NO_BITMAP | source.loadFlags) != 0)
        return false;
    FT_GlyphSlot slot = face->glyph;
    if (slot->format != FT_GLYPH_FORMAT_OUTLINE) return false;
    FT_Outline_Translate(&slot->outline, static_cast<FT_Pos>((key & 3u) * 64 / kSubpixelSteps),
                         0);
    const bool subpixel = impl_->params.clearType;
    if (FT_Render_Glyph(slot, subpixel ? FT_RENDER_MODE_LCD : FT_RENDER_MODE_NORMAL) != 0)
        return false;

    const FT_Bitmap& ink = slot->bitmap;
    const unsigned int samples = subpixel ? 3 : 1; // of a pixel
    if (ink.width < samples || ink.rows == 0) return true; // no ink, such as a space
    out.left = slot->bitmap_left;
    out.top = -slot->bitmap_top;
    out.width = static_cast<int>(ink.width / samples);
    out.height = static_cast<int>(ink.rows);
    out.clearType = subpixel;
    out.rgba.reserve(static_cast<std::size_t>(out.width) * ink.rows * 4);
    for (unsigned int y = 0; y < ink.rows; ++y) {
        const std::uint8_t* row = ink.buffer + static_cast<std::ptrdiff_t>(y) * ink.pitch;
        for (int x = 0; x < out.width; ++x, row += samples) {
            std::uint8_t red = row[0];
            const std::uint8_t green = row[samples / 2];
            std::uint8_t blue = row[samples - 1];
            if (impl_->blueFirst) std::swap(red, blue);
            out.rgba.insert(out.rgba.end(), {red, green, blue, std::max({red, green, blue})});
        }
    }
    return true;
}

} // namespace detail
} // namespace v1
} // namespace miune
