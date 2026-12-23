// Miune — the text engine of the Vulkan canvas on a platform without one: no
// text is drawn, and VulkanCanvas::measureText falls back to an estimate.
#include "text_engine.hpp"

namespace miune {
inline namespace v1 {
namespace detail {

struct TextEngine::Impl {
    TextRenderParams params;
};

TextEngine::TextEngine() : impl_(new Impl()) {}
TextEngine::~TextEngine() = default;

bool TextEngine::init() {
    return false;
}
bool TextEngine::ok() const {
    return false;
}
void TextEngine::setDpiScale(float) {}
void TextEngine::setClearTypeAllowed(bool) {}
const TextRenderParams& TextEngine::params() const {
    return impl_->params;
}
Size TextEngine::measure(std::string_view, const Font&) {
    return {};
}
bool TextEngine::layout(std::string_view, const Font&, Point, float, Point,
                        std::vector<PlacedGlyph>&) {
    return false;
}
bool TextEngine::rasterize(std::uint64_t, GlyphBitmap&) {
    return false;
}

} // namespace detail
} // namespace v1
} // namespace miune
