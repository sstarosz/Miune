// Miune — testing a UI without a window: a Canvas that records what is drawn,
// and a Scene that runs a composition on it.
//
//   #include "miune/testing/recording_canvas.hpp"
//
//   miune::test::Scene scene(miune::elementRoot(Counter));
//   scene.clickText("+1");
//   scene.frame();
//   assert(scene.canvas.findText("1"));
//
// Not part of miune.hpp: include it in tests only.
#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/node.hpp"

namespace miune { inline namespace v1 { namespace test {

// One drawing call. Only the members that the call has are set.
struct DrawCall {
    enum class Kind {
        PushClip, PopClip, FillRect, FillRoundedRect, StrokeRoundedRect, Text,
        Line, Polygon, Points, Image, Mesh
    };
    Kind kind = Kind::FillRect;
    // Of a clip, a rect or an image. Of a text: where it is drawn and the size
    // it was measured with.
    RectF rect{};
    Color color{};
    float radius = 0.f;           // rounded rects and points
    StrokeStyle stroke{};         // lines; stroke.width also of a stroked rect
    bool closed = false;          // a Line that returns to its first point
    std::string text{};
    Font font{};
    std::vector<Point> points{};  // of a line, polygon, points or mesh (vertices)
    Bitmap image{};
    float rotation = 0.f;         // of an image, in degrees
    // The canvas transform at the time. The coordinates above are the ones
    // passed in; transform.apply() and transform.bounds() give canvas ones.
    Affine2D transform{};
};

// A Canvas that draws nothing and keeps the calls, in the order they were made.
//
// Text is measured as charWidth per code point and lineHeight a line, whatever
// the font, so layouts are the same on every machine, but not as in a window.
class RecordingCanvas : public Canvas {
public:
    int charWidth = 7;
    int lineHeight = 14;
    std::vector<DrawCall> calls;

    // The calls of one kind.
    std::vector<DrawCall> of(DrawCall::Kind kind) const {
        std::vector<DrawCall> found;
        for (const DrawCall& c : calls)
            if (c.kind == kind) found.push_back(c);
        return found;
    }
    std::vector<std::string> texts() const {
        std::vector<std::string> found;
        for (const DrawCall& c : calls)
            if (c.kind == DrawCall::Kind::Text) found.push_back(c.text);
        return found;
    }
    // The text that reads exactly `text`, or nullptr. The last one drawn, which
    // is on top: that of an open popup rather than the one below it.
    const DrawCall* findText(std::string_view text) const {
        for (auto it = calls.rbegin(); it != calls.rend(); ++it)
            if (it->kind == DrawCall::Kind::Text && it->text == text) return &*it;
        return nullptr;
    }
    // Whether every pushClip() so far has had its popClip(), and no popClip()
    // came without one.
    bool clipsBalanced() const { return clipDepth_ == 0 && !clipUnderflow_; }
    void clear() {
        calls.clear();
        clipDepth_ = 0;
        clipUnderflow_ = false;
    }

    // ---- Canvas -----------------------------------------------------------
    void beginFrame() override {
        clear();
        resetTransform();
    }
    void endFrame() override {}
    Size measureText(std::string_view text, const Font&) override {
        int widest = 0;
        int chars = 0;
        int lines = 1;
        for (const char ch : text) {
            if (ch == '\n') {
                ++lines;
                chars = 0;
                continue;
            }
            chars += (static_cast<unsigned char>(ch) & 0xC0) != 0x80;   // not a UTF-8 tail
            widest = std::max(widest, chars);
        }
        return {widest * charWidth, lines * lineHeight};
    }

    void pushClip(const Rect& r) override { pushClip(RectF(r)); }
    void pushClip(const RectF& r) override {
        add(DrawCall::Kind::PushClip).rect = r;
        ++clipDepth_;
    }
    void popClip() override {
        add(DrawCall::Kind::PopClip);
        if (clipDepth_ > 0) --clipDepth_;
        else clipUnderflow_ = true;
    }
    void fillRect(const Rect& r, Color c) override { fillRect(RectF(r), c); }
    void fillRect(const RectF& r, Color c) override {
        DrawCall& d = add(DrawCall::Kind::FillRect, c);
        d.rect = r;
    }
    void fillRoundedRect(const Rect& r, float radius, Color c) override {
        fillRoundedRect(RectF(r), radius, c);
    }
    void fillRoundedRect(const RectF& r, float radius, Color c) override {
        DrawCall& d = add(DrawCall::Kind::FillRoundedRect, c);
        d.rect = r;
        d.radius = radius;
    }
    void strokeRoundedRect(const Rect& r, float radius, float strokeWidth, Color c) override {
        strokeRoundedRect(RectF(r), radius, strokeWidth, c);
    }
    void strokeRoundedRect(const RectF& r, float radius, float strokeWidth, Color c) override {
        DrawCall& d = add(DrawCall::Kind::StrokeRoundedRect, c);
        d.rect = r;
        d.radius = radius;
        d.stroke.width = strokeWidth;
    }
    void drawText(std::string_view text, const Font& font, Color c, int x, int y) override {
        drawText(text, font, c, Point{static_cast<float>(x), static_cast<float>(y)});
    }
    void drawText(std::string_view text, const Font& font, Color c, Point at) override {
        const Size size = measureText(text, font);
        DrawCall& d = add(DrawCall::Kind::Text, c);
        d.rect = {at.x, at.y, size.w, size.h};
        d.text = text;
        d.font = font;
    }
    void drawImage(const Bitmap& img, const Rect& dest, float rotationDegrees, float pivotX,
                   float pivotY) override {
        drawImage(img, RectF(dest), rotationDegrees, pivotX, pivotY);
    }
    void drawImage(const Bitmap& img, const RectF& dest, float rotationDegrees, float,
                   float) override {
        DrawCall& d = add(DrawCall::Kind::Image);
        d.rect = dest;
        d.image = img;
        d.rotation = rotationDegrees;
    }
    void drawPolyline(const std::vector<Point>& pts, Color c, float width) override {
        StrokeStyle style;
        style.width = width;
        drawPolyline(pts, c, style);
    }
    void drawPolyline(const std::vector<Point>& pts, Color c, const StrokeStyle& style) override {
        line(pts, c, style, false);
    }
    void strokePolygon(const std::vector<Point>& pts, Color c,
                       const StrokeStyle& style) override {
        line(pts, c, style, true);
    }
    void drawPoints(const std::vector<Point>& pts, Color c, float radius) override {
        DrawCall& d = add(DrawCall::Kind::Points, c);
        d.points = pts;
        d.radius = radius;
    }
    void fillPolygon(const std::vector<Point>& pts, Color c) override {
        add(DrawCall::Kind::Polygon, c).points = pts;
    }
    void drawMesh(const Mesh& mesh, Color c) override {
        add(DrawCall::Kind::Mesh, c).points = mesh.vertices();
    }

private:
    int clipDepth_ = 0;
    bool clipUnderflow_ = false;

    DrawCall& add(DrawCall::Kind kind, Color c = {}) {
        DrawCall& d = calls.emplace_back();
        d.kind = kind;
        d.color = c;
        d.transform = transform();
        return d;
    }
    void line(const std::vector<Point>& pts, Color c, const StrokeStyle& style, bool closed) {
        DrawCall& d = add(DrawCall::Kind::Line, c);
        d.points = pts;
        d.stroke = style;
        d.closed = closed;
    }
};

// A composition without a window. It does what a host does: frame() runs one
// frame, and input goes to `composer`, or through the click helpers. As in a
// window, call frame() after input to see what it changed.
//
// The first frame is run by the constructor.
class Scene {
public:
    RecordingCanvas canvas;            // what the last drawn frame looks like
    std::vector<std::string> errors;   // what the Composer reported
    Composer composer;

    explicit Scene(Composer::RootFn root, int width = 800, int height = 600)
        : composer(std::move(root)) {
        composer.setErrorHandler([this](const std::string& e) { errors.push_back(e); });
        composer.setMeasureCanvas(&canvas);
        composer.setViewport(width, height);
        frame();
    }
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    // ---- frames -----------------------------------------------------------
    // Runs posted work and due coroutines, recomposes, and draws. Returns false
    // when there was nothing to repaint; `canvas` then keeps the frame before.
    bool frame() {
        composer.runPosted();
        composer.runCoroutines(timeMs_);
        if (!composer.update()) return false;
        canvas.beginFrame();
        composer.draw(canvas);
        canvas.endFrame();
        return true;
    }
    // One frame, `ms` later: for coroutines that wait with delay().
    bool advance(long long ms) {
        timeMs_ += ms;
        return frame();
    }

    // ---- input ------------------------------------------------------------
    // A left click at a point, in DIPs.
    void click(int x, int y) {
        composer.handleMouseMove(x, y);
        composer.handleMouseDown(x, y);
        composer.handleMouseUp(x, y);
    }
    // In the middle of a node.
    void click(const Node& node) {
        click(node.bounds.x + node.bounds.w / 2, node.bounds.y + node.bounds.h / 2);
    }
    // In the middle of the text that reads `text` (see findText), such as the
    // label of a button. False, and no click, when the last frame has none.
    bool clickText(std::string_view text) {
        const DrawCall* d = canvas.findText(text);
        if (!d) return false;
        const Point p = d->transform.apply(
            {d->rect.x + d->rect.w / 2.f, d->rect.y + d->rect.h / 2.f});
        click(static_cast<int>(p.x), static_cast<int>(p.y));
        return true;
    }

    // ---- nodes ------------------------------------------------------------
    // All nodes of the tree, each before its children, in draw order. A node
    // has its `kind`, its `key` (Modifier::key) and its `bounds`. The pointers
    // hold until the next frame.
    std::vector<const Node*> nodes() const {
        std::vector<const Node*> found;
        if (const Group* root = composer.rootGroup()) collect(*root, found);
        return found;
    }
    std::vector<const Node*> nodes(NodeKind kind) const {
        std::vector<const Node*> found;
        for (const Node* n : nodes())
            if (n->kind == kind) found.push_back(n);
        return found;
    }
    // The first node with this key, or nullptr.
    const Node* node(std::string_view key) const {
        for (const Node* n : nodes())
            if (n->key == key) return n;
        return nullptr;
    }

private:
    long long timeMs_ = 0;

    static void collect(const Group& g, std::vector<const Node*>& out) {
        for (const SlotEntry& e : g.children) {
            if (const Node* n = entryNode(e)) {
                out.push_back(n);
                if (n->contentGroup) collect(*n->contentGroup, out);
            } else if (e.group) {
                collect(*e.group, out);
            }
        }
    }
};

} // namespace test
} // namespace v1
} // namespace miune
