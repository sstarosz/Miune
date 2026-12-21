// Miune — Mesh: filled shapes as triangles, made once and drawn many times.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include "miune/core/geometry.hpp"

namespace miune { inline namespace v1 {

namespace detail {

// Splits polygons into triangles by ear clipping: cut off corners that contain
// no other point until nothing is left. Holes are first joined to their
// surrounding ring by a bridge, and a z-order curve finds nearby points fast.
// Adapted from Mapbox earcut (ISC license, https://github.com/mapbox/earcut,
// Copyright (c) 2016, Mapbox).
class Triangulator {
public:
    // All points of the rings, and what to append the triangles to. Indices
    // count the points through all rings, in order.
    Triangulator(const std::vector<Point>& points, std::vector<std::uint32_t>& out)
        : points_(points), out_(out) {}

    struct Span {
        std::size_t begin = 0, end = 0;   // into points
    };

    void run(Span outer, const std::vector<Span>& holes) {
        used_ = 0;
        Node* ring = makeRing(outer, true);
        if (!ring || ring->next == ring->prev) return;
        std::size_t total = outer.end - outer.begin;
        if (!holes.empty()) ring = joinHoles(holes, ring);
        for (const Span& h : holes) total += h.end - h.begin;

        hashed_ = total > 40;   // below, looking at every point is faster
        if (hashed_) {
            minX_ = minY_ = std::numeric_limits<double>::infinity();
            double maxX = -minX_, maxY = -minY_;
            for (std::size_t i = outer.begin; i < outer.end; ++i) {
                minX_ = std::min<double>(minX_, points_[i].x);
                minY_ = std::min<double>(minY_, points_[i].y);
                maxX = std::max<double>(maxX, points_[i].x);
                maxY = std::max<double>(maxY, points_[i].y);
            }
            const double size = std::max(maxX - minX_, maxY - minY_);
            toGrid_ = size > 0.0 ? 32767.0 / size : 0.0;
        }
        clip(ring, 0);
    }

private:
    struct Node {
        std::uint32_t i = 0;
        double x = 0.0, y = 0.0;
        Node *prev = nullptr, *next = nullptr;
        std::uint32_t z = 0;
        Node *prevZ = nullptr, *nextZ = nullptr;
        bool steiner = false;
    };

    const std::vector<Point>& points_;
    std::vector<std::uint32_t>& out_;
    // Nodes in large blocks: they keep their address, and walking along a ring
    // reads memory in order.
    static constexpr std::size_t kBlock = 1024;
    std::vector<std::unique_ptr<Node[]>> blocks_;
    std::size_t used_ = 0;
    std::vector<Node*> order_;
    bool hashed_ = false;
    double minX_ = 0.0, minY_ = 0.0, toGrid_ = 0.0;

    Node* newNode(std::uint32_t i, double x, double y) {
        if (used_ == blocks_.size() * kBlock) blocks_.push_back(std::make_unique<Node[]>(kBlock));
        Node* p = &blocks_[used_ / kBlock][used_ % kBlock];
        ++used_;
        *p = Node{};
        p->i = i;
        p->x = x;
        p->y = y;
        return p;
    }

    // ---- ring building ---------------------------------------------------
    Node* insert(std::uint32_t i, Node* last) {
        Node* p = newNode(i, points_[i].x, points_[i].y);
        if (!last) {
            p->prev = p->next = p;
        } else {
            p->next = last->next;
            p->prev = last;
            last->next->prev = p;
            last->next = p;
        }
        return p;
    }
    static void remove(Node* p) {
        p->next->prev = p->prev;
        p->prev->next = p->next;
        if (p->prevZ) p->prevZ->nextZ = p->nextZ;
        if (p->nextZ) p->nextZ->prevZ = p->prevZ;
    }
    Node* makeRing(Span s, bool clockwise) {
        double sum = 0.0;
        for (std::size_t i = s.begin, j = s.end - 1; i < s.end; j = i++) {
            sum += (static_cast<double>(points_[j].x) - points_[i].x) *
                   (static_cast<double>(points_[i].y) + points_[j].y);
        }
        Node* last = nullptr;
        if (clockwise == (sum > 0.0)) {
            for (std::size_t i = s.begin; i < s.end; ++i)
                last = insert(static_cast<std::uint32_t>(i), last);
        } else {
            for (std::size_t i = s.end; i-- > s.begin;)
                last = insert(static_cast<std::uint32_t>(i), last);
        }
        if (last && equal(last, last->next)) {   // a closed ring repeats its start
            remove(last);
            last = last->next;
        }
        return last;
    }

    // ---- predicates ------------------------------------------------------
    static double area(const Node* p, const Node* q, const Node* r) {
        return (q->y - p->y) * (r->x - q->x) - (q->x - p->x) * (r->y - q->y);
    }
    static bool equal(const Node* a, const Node* b) { return a->x == b->x && a->y == b->y; }
    static int sign(double v) { return v > 0.0 ? 1 : v < 0.0 ? -1 : 0; }
    static bool inTriangle(double ax, double ay, double bx, double by, double cx, double cy,
                           double px, double py) {
        return (cx - px) * (ay - py) >= (ax - px) * (cy - py) &&
               (ax - px) * (by - py) >= (bx - px) * (ay - py) &&
               (bx - px) * (cy - py) >= (cx - px) * (by - py);
    }
    // q, known to be on the line through p and r, lies between them.
    static bool onSegment(const Node* p, const Node* q, const Node* r) {
        return q->x <= std::max(p->x, r->x) && q->x >= std::min(p->x, r->x) &&
               q->y <= std::max(p->y, r->y) && q->y >= std::min(p->y, r->y);
    }
    static bool intersect(const Node* p1, const Node* q1, const Node* p2, const Node* q2) {
        const int o1 = sign(area(p1, q1, p2)), o2 = sign(area(p1, q1, q2));
        const int o3 = sign(area(p2, q2, p1)), o4 = sign(area(p2, q2, q1));
        return (o1 != o2 && o3 != o4) || (o1 == 0 && onSegment(p1, p2, q1)) ||
               (o2 == 0 && onSegment(p1, q2, q1)) || (o3 == 0 && onSegment(p2, p1, q2)) ||
               (o4 == 0 && onSegment(p2, q1, q2));
    }
    static bool locallyInside(const Node* a, const Node* b) {
        return area(a->prev, a, a->next) < 0.0
                   ? area(a, b, a->next) >= 0.0 && area(a, a->prev, b) >= 0.0
                   : area(a, b, a->prev) < 0.0 || area(a, a->next, b) < 0.0;
    }
    static bool middleInside(const Node* a, const Node* b) {
        const Node* p = a;
        bool inside = false;
        const double px = (a->x + b->x) / 2.0, py = (a->y + b->y) / 2.0;
        do {
            if ((p->y > py) != (p->next->y > py) && p->next->y != p->y &&
                px < (p->next->x - p->x) * (py - p->y) / (p->next->y - p->y) + p->x)
                inside = !inside;
            p = p->next;
        } while (p != a);
        return inside;
    }
    static bool crossesRing(const Node* a, const Node* b) {
        const Node* p = a;
        do {
            if (p->i != a->i && p->next->i != a->i && p->i != b->i && p->next->i != b->i &&
                intersect(p, p->next, a, b))
                return true;
            p = p->next;
        } while (p != a);
        return false;
    }
    static bool validDiagonal(const Node* a, const Node* b) {
        if (a->next->i == b->i || a->prev->i == b->i || crossesRing(a, b)) return false;
        if (locallyInside(a, b) && locallyInside(b, a) && middleInside(a, b) &&
            (area(a->prev, a, b->prev) != 0.0 || area(a, b->prev, b) != 0.0))
            return true;
        return equal(a, b) && area(a->prev, a, a->next) > 0.0 &&
               area(b->prev, b, b->next) > 0.0;
    }

    // Links a and b. When they were one ring this makes two of it, otherwise
    // it joins both into one. Returns b's copy in the other ring.
    Node* splitRing(Node* a, Node* b) {
        Node* a2 = newNode(a->i, a->x, a->y);
        Node* b2 = newNode(b->i, b->x, b->y);
        Node *an = a->next, *bp = b->prev;
        a->next = b, b->prev = a;
        a2->next = an, an->prev = a2;
        b2->next = a2, a2->prev = b2;
        bp->next = b2, b2->prev = bp;
        return b2;
    }

    // Drops repeated points and points on a straight line.
    Node* filter(Node* start, Node* end = nullptr) {
        if (!start) return start;
        if (!end) end = start;
        Node* p = start;
        bool again;
        do {
            again = false;
            if (!p->steiner && (equal(p, p->next) || area(p->prev, p, p->next) == 0.0)) {
                remove(p);
                p = end = p->prev;
                if (p == p->next) break;
                again = true;
            } else {
                p = p->next;
            }
        } while (again || p != end);
        return end;
    }

    // ---- holes -----------------------------------------------------------
    Node* joinHoles(const std::vector<Span>& holes, Node* outer) {
        std::vector<Node*> queue;
        for (const Span& h : holes) {
            Node* ring = makeRing(h, false);
            if (!ring) continue;
            if (ring == ring->next) ring->steiner = true;
            Node *p = ring, *left = ring;
            do {
                if (p->x < left->x || (p->x == left->x && p->y < left->y)) left = p;
                p = p->next;
            } while (p != ring);
            queue.push_back(left);
        }
        std::sort(queue.begin(), queue.end(), [](const Node* a, const Node* b) {
            return a->x != b->x ? a->x < b->x : a->y < b->y;
        });
        for (Node* hole : queue) {
            Node* bridge = findBridge(hole, outer);
            if (!bridge) continue;   // outside of the ring: nothing to cut out
            Node* other = splitRing(bridge, hole);
            filter(other, other->next);
            outer = filter(bridge, bridge->next);
        }
        return outer;
    }
    // A point of the outer ring that sees the hole's leftmost point.
    static Node* findBridge(const Node* hole, Node* outer) {
        Node* p = outer;
        const double hx = hole->x, hy = hole->y;
        double qx = -std::numeric_limits<double>::infinity();
        Node* m = nullptr;
        if (equal(hole, p)) return p;
        do {   // the edge the hole's point hits first, going left
            if (equal(hole, p->next)) return p->next;
            if (hy <= p->y && hy >= p->next->y && p->next->y != p->y) {
                const double x =
                    p->x + (hy - p->y) * (p->next->x - p->x) / (p->next->y - p->y);
                if (x <= hx && x > qx) {
                    qx = x;
                    m = p->x < p->next->x ? p : p->next;
                    if (x == hx) return m;
                }
            }
            p = p->next;
        } while (p != outer);
        if (!m) return nullptr;

        // Points inside the triangle of hole, hit and m would block the view of
        // m; then the one at the smallest angle to the ray is the bridge.
        Node* const stop = m;
        const double mx = m->x, my = m->y;
        const double yMin = std::min(hy, my), yMax = std::max(hy, my);
        double tanMin = std::numeric_limits<double>::infinity();
        p = m;
        do {
            if (p->y >= yMin && p->y <= yMax && hx > p->x && p->x >= mx &&
                inTriangle(hy < my ? hx : qx, hy, mx, my, hy < my ? qx : hx, hy, p->x, p->y)) {
                const double tan = std::abs(hy - p->y) / (hx - p->x);
                if (locallyInside(p, hole) &&
                    (tan < tanMin ||
                     (tan == tanMin &&
                      (p->x > m->x || (p->x == m->x && area(m->prev, m, p->prev) < 0.0 &&
                                       area(p->next, m, m->next) < 0.0))))) {
                    m = p;
                    tanMin = tan;
                }
            }
            p = p->next;
        } while (p != stop);
        return m;
    }

    // ---- clipping --------------------------------------------------------
    void emit(const Node* a, const Node* b, const Node* c) {
        out_.insert(out_.end(), {a->i, b->i, c->i});
    }

    void clip(Node* ear, int pass) {
        if (!ear) return;
        if (pass == 0 && hashed_) indexCurve(ear);
        Node* stop = ear;
        while (ear->prev != ear->next) {
            Node *prev = ear->prev, *next = ear->next;
            if (hashed_ ? isEarHashed(ear) : isEar(ear)) {
                emit(prev, ear, next);
                remove(ear);
                ear = next->next;   // skipping one makes fewer slivers
                stop = next->next;
                continue;
            }
            ear = next;
            if (ear != stop) continue;
            // No ears left: tidy up, then cut small crossings, then split.
            if (pass == 0) {
                clip(filter(ear), 1);
            } else if (pass == 1) {
                clip(cutCrossings(filter(ear)), 2);
            } else {
                split(ear);
            }
            break;
        }
    }

    static bool blocks(const Node* p, const Node* a, const Node* b, const Node* c) {
        return !(a->x == p->x && a->y == p->y) &&
               inTriangle(a->x, a->y, b->x, b->y, c->x, c->y, p->x, p->y) &&
               area(p->prev, p, p->next) >= 0.0;
    }
    static bool isEar(const Node* ear) {
        const Node *a = ear->prev, *b = ear, *c = ear->next;
        if (area(a, b, c) >= 0.0) return false;   // a reflex corner
        for (const Node* p = c->next; p != a; p = p->next)
            if (blocks(p, a, b, c)) return false;
        return true;
    }
    bool isEarHashed(const Node* ear) const {
        const Node *a = ear->prev, *b = ear, *c = ear->next;
        if (area(a, b, c) >= 0.0) return false;
        const double x0 = std::min({a->x, b->x, c->x}), x1 = std::max({a->x, b->x, c->x});
        const double y0 = std::min({a->y, b->y, c->y}), y1 = std::max({a->y, b->y, c->y});
        const std::uint32_t minZ = zOrder(x0, y0), maxZ = zOrder(x1, y1);
        auto hit = [&](const Node* p) {
            return p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 && p != a && p != c &&
                   blocks(p, a, b, c);
        };
        for (const Node* p = ear->prevZ; p && p->z >= minZ; p = p->prevZ)
            if (hit(p)) return false;
        for (const Node* n = ear->nextZ; n && n->z <= maxZ; n = n->nextZ)
            if (hit(n)) return false;
        return true;
    }

    Node* cutCrossings(Node* start) {
        if (!start) return start;
        Node* p = start;
        do {
            Node *a = p->prev, *b = p->next->next;
            if (!equal(a, b) && intersect(a, p, p->next, b) && locallyInside(a, b) &&
                locallyInside(b, a)) {
                emit(a, p, b);
                remove(p);
                remove(p->next);
                p = start = b;
            }
            p = p->next;
        } while (p != start);
        return filter(p);
    }

    void split(Node* start) {
        Node* a = start;
        do {
            for (Node* b = a->next->next; b != a->prev; b = b->next) {
                if (a->i == b->i || !validDiagonal(a, b)) continue;
                Node* c = splitRing(a, b);
                a = filter(a, a->next);
                c = filter(c, c->next);
                clip(a, 0);
                clip(c, 0);
                return;
            }
            a = a->next;
        } while (a != start);
    }

    // ---- z-order ---------------------------------------------------------
    std::uint32_t zOrder(double px, double py) const {
        auto spread = [](double v) {
            auto n = static_cast<std::uint32_t>(std::clamp(v, 0.0, 32767.0));
            n = (n | (n << 8)) & 0x00FF00FFu;
            n = (n | (n << 4)) & 0x0F0F0F0Fu;
            n = (n | (n << 2)) & 0x33333333u;
            return (n | (n << 1)) & 0x55555555u;
        };
        return spread((px - minX_) * toGrid_) | (spread((py - minY_) * toGrid_) << 1);
    }
    void indexCurve(Node* start) {
        order_.clear();
        Node* p = start;
        do {
            p->z = zOrder(p->x, p->y);
            order_.push_back(p);
            p = p->next;
        } while (p != start);
        std::stable_sort(order_.begin(), order_.end(),
                         [](const Node* a, const Node* b) { return a->z < b->z; });
        for (std::size_t i = 0; i < order_.size(); ++i) {
            order_[i]->prevZ = i > 0 ? order_[i - 1] : nullptr;
            order_[i]->nextZ = i + 1 < order_.size() ? order_[i + 1] : nullptr;
        }
    }
};

// Where p is: 1 inside the ring, -1 outside, 0 on its line.
inline int sideOfRing(Point p, const std::vector<Point>& ring) {
    bool inside = false;
    for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        const double ax = ring[j].x, ay = ring[j].y, bx = ring[i].x, by = ring[i].y;
        const double cross = (bx - ax) * (p.y - ay) - (by - ay) * (p.x - ax);
        if (cross == 0.0 && p.x >= std::min(ax, bx) && p.x <= std::max(ax, bx) &&
            p.y >= std::min(ay, by) && p.y <= std::max(ay, by))
            return 0;
        if ((ay > p.y) != (by > p.y) && (cross > 0.0) == (by > ay)) inside = !inside;
    }
    return inside ? 1 : -1;
}

} // namespace detail

// Triangles to fill, in the app's own coordinates: a coastline, a depth area, a
// heat map. Making one takes a while for a large shape; drawing it again does
// not, because the GPU keeps its copy for as long as the app keeps the Mesh.
// So build it once (with storeResultOf, or on another thread), and draw it each
// frame through a transform. Copies are cheap and share the same triangles.
class Mesh {
public:
    Mesh() = default;
    // Every three indices are one triangle, of either direction. Triangles that
    // name a vertex that is not there are left out. They should not overlap: a
    // translucent color may show twice where they do.
    Mesh(std::vector<Point> vertices, std::vector<std::uint32_t> indices) {
        std::size_t n = 0;
        for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
            if (std::max({indices[i], indices[i + 1], indices[i + 2]}) >= vertices.size())
                continue;
            for (std::size_t k = 0; k < 3; ++k) indices[n++] = indices[i + k];
        }
        indices.resize(n);
        for (const Point& p : vertices)
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) return;
        if (n == 0) return;
        auto d = std::make_shared<Data>();
        d->bounds = boundsOf(vertices);
        d->vertices = std::move(vertices);
        d->indices = std::move(indices);
        data_ = std::move(d);
    }

    // The inside of a ring of points; the last one connects to the first. It
    // may bend inwards, but should not cross itself.
    static Mesh polygon(const std::vector<Point>& ring) { return polygons({ring}); }

    // Several rings at once, in any order and direction. A ring inside another
    // one is a hole in it (a lake), and one inside of that is filled again (an
    // island in the lake). Rings should not cross each other.
    static Mesh polygons(const std::vector<std::vector<Point>>& rings) {
        struct Ring {
            const std::vector<Point>* points;
            detail::Triangulator::Span span;
            RectF box;
            std::vector<std::size_t> around;   // the rings it lies in
        };
        std::vector<Point> vertices;
        std::vector<Ring> all;
        for (const auto& r : rings) {
            bool finite = true;
            for (const Point& p : r) finite = finite && std::isfinite(p.x) && std::isfinite(p.y);
            if (r.size() < 3 || !finite) continue;
            const std::size_t begin = vertices.size();
            vertices.insert(vertices.end(), r.begin(), r.end());
            all.push_back({&r, {begin, vertices.size()}, boundsOf(r), {}});
        }
        auto within = [&all](std::size_t in, std::size_t out) {
            const RectF &i = all[in].box, &o = all[out].box;
            if (i.x < o.x || i.y < o.y || i.right() > o.right() || i.bottom() > o.bottom())
                return false;
            for (const Point& p : *all[in].points)
                if (const int side = detail::sideOfRing(p, *all[out].points)) return side > 0;
            return in > out;   // the same ring twice
        };
        for (std::size_t i = 0; i < all.size(); ++i)
            for (std::size_t j = 0; j < all.size(); ++j)
                if (i != j && within(i, j)) all[i].around.push_back(j);

        std::vector<std::vector<detail::Triangulator::Span>> holes(all.size());
        for (const Ring& r : all) {
            if (r.around.size() % 2 == 0) continue;
            for (const std::size_t j : r.around)
                if (all[j].around.size() + 1 == r.around.size()) holes[j].push_back(r.span);
        }
        std::vector<std::uint32_t> indices;
        detail::Triangulator triangulator(vertices, indices);
        for (std::size_t i = 0; i < all.size(); ++i)
            if (all[i].around.size() % 2 == 0) triangulator.run(all[i].span, holes[i]);
        return Mesh(std::move(vertices), std::move(indices));
    }

    bool empty() const { return !data_; }
    const std::vector<Point>& vertices() const { return data().vertices; }
    const std::vector<std::uint32_t>& indices() const { return data().indices; }
    // The smallest upright rect around all vertices.
    const RectF& bounds() const { return data().bounds; }
    // The same triangles, as in a copy.
    bool operator==(const Mesh& o) const { return data_ == o.data_; }

    // ---- for backends ----------------------------------------------------
    // Identifies the triangles: key GPU copies by it ...
    std::uint64_t id() const { return data().id; }
    // ... and drop one once this has expired: no Mesh shares it any more.
    std::weak_ptr<const void> lifetime() const { return data_; }

    // The closed lines around the filled area, for a backend that fills paths.
    // Fill with the nonzero rule: every ring runs the same way around.
    std::vector<std::vector<Point>> outline() const {
        // An edge two triangles share is walked once each way and is inside.
        const auto& v = vertices();
        const auto& idx = indices();
        struct Edge {
            std::uint32_t lo, hi;
            bool up;   // from lo to hi
        };
        std::vector<Edge> edges;
        edges.reserve(idx.size());
        for (std::size_t i = 0; i < idx.size(); i += 3) {
            const Point &a = v[idx[i]], &b = v[idx[i + 1]], &c = v[idx[i + 2]];
            const double area = (static_cast<double>(b.x) - a.x) * (static_cast<double>(c.y) - a.y) -
                                (static_cast<double>(c.x) - a.x) * (static_cast<double>(b.y) - a.y);
            if (area == 0.0) continue;
            for (std::size_t k = 0; k < 3; ++k) {
                std::uint32_t p = idx[i + k], q = idx[i + (k + 1) % 3];
                if (area < 0.0) std::swap(p, q);
                edges.push_back({std::min(p, q), std::max(p, q), p < q});
            }
        }
        std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) {
            return a.lo != b.lo ? a.lo < b.lo : a.hi < b.hi;
        });
        std::vector<std::pair<std::uint32_t, std::uint32_t>> open;   // from, to
        for (std::size_t i = 0; i < edges.size();) {
            const Edge& e = edges[i];
            long long net = 0;
            for (; i < edges.size() && edges[i].lo == e.lo && edges[i].hi == e.hi; ++i)
                net += edges[i].up ? 1 : -1;
            for (; net > 0; --net) open.push_back({e.lo, e.hi});
            for (; net < 0; ++net) open.push_back({e.hi, e.lo});
        }
        // As many edges leave a vertex as arrive, so each walk comes back.
        std::sort(open.begin(), open.end());
        std::vector<std::size_t> next(v.size() + 1, 0);
        for (const auto& e : open) ++next[e.first + 1];
        for (std::size_t i = 1; i < next.size(); ++i) next[i] += next[i - 1];
        std::vector<std::size_t> end(next.begin() + 1, next.end());
        std::vector<std::vector<Point>> rings;
        for (const auto& start : open) {
            std::uint32_t at = start.first;
            std::vector<Point> ring;
            while (next[at] < end[at]) {
                ring.push_back(v[at]);
                at = open[next[at]++].second;
            }
            if (ring.size() > 2) rings.push_back(std::move(ring));
        }
        return rings;
    }

private:
    struct Data {
        std::vector<Point> vertices;
        std::vector<std::uint32_t> indices;
        RectF bounds;
        std::uint64_t id = nextId();
    };
    std::shared_ptr<const Data> data_;

    const Data& data() const {
        static const Data none{{}, {}, {}, 0};
        return data_ ? *data_ : none;
    }
    static std::uint64_t nextId() {
        static std::atomic<std::uint64_t> next{0};   // meshes may be built on threads
        return ++next;
    }
    static RectF boundsOf(const std::vector<Point>& pts) {
        if (pts.empty()) return {};
        float x0 = pts[0].x, y0 = pts[0].y, x1 = x0, y1 = y0;
        for (const Point& p : pts) {
            x0 = std::min(x0, p.x), x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
        }
        return {x0, y0, x1 - x0, y1 - y0};
    }
};

} // namespace v1
} // namespace miune
