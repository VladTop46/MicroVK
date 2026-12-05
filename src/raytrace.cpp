#include "raytrace.hpp"
#include <algorithm>
#include <cmath>
namespace mvk {
namespace rt {
namespace {
Vec3 add(Vec3 a, Vec3 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 sub(Vec3 a, Vec3 b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
Vec3 mul(Vec3 a, float t) {
    return {a.x * t, a.y * t, a.z * t};
}
float dot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 pos(const Vertex &v) {
    return {v.position.x, v.position.y, v.position.z};
}
float axis(Vec3 p, int i) {
    return i == 0 ? p.x : i == 1 ? p.y : p.z;
}
bool finite(Vec3 p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
Vec3 low(Vec3 a, Vec3 b) {
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
}
Vec3 high(Vec3 a, Vec3 b) {
    return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
}
Vec3 center(const Triangle &t) {
    return add(t.p, mul(add(t.e1, t.e2), 1.f / 3.f));
}
AABB emptyBox() {
    float f = std::numeric_limits<float>::infinity();
    return {{f, f, f}, {-f, -f, -f}};
}
void extend(AABB &b, Vec3 p) {
    b.lo = low(b.lo, p);
    b.hi = high(b.hi, p);
}
void extend(AABB &b, const Triangle &t) {
    extend(b, t.p);
    extend(b, add(t.p, t.e1));
    extend(b, add(t.p, t.e2));
}
bool validRay(const Ray &r) {
    return finite(r.origin) && finite(r.direction) &&
           (r.direction.x != 0 || r.direction.y != 0 || r.direction.z != 0) &&
           std::isfinite(r.tMin) && !std::isnan(r.tMax) && r.tMin >= 0 && r.tMax >= r.tMin;
}
struct RayData {
    float o[3], d[3], inv[3];
    explicit RayData(const Ray &r)
        : o{r.origin.x, r.origin.y, r.origin.z}, d{r.direction.x, r.direction.y, r.direction.z} {
        for (int i = 0; i < 3; i++)
            inv[i] = d[i] != 0 ? 1.f / d[i] : 0.f;
    }
};
bool boxHit(const AABB &b, const RayData &r, float a, float z, float &entry) {
    for (int i = 0; i < 3; i++) {
        float l = axis(b.lo, i), h = axis(b.hi, i);
        if (r.d[i] == 0) {
            if (r.o[i] < l || r.o[i] > h)
                return false;
            continue;
        }
        float t0, t1;
        if (std::isfinite(r.inv[i])) {
            t0 = (l - r.o[i]) * r.inv[i];
            t1 = (h - r.o[i]) * r.inv[i];
        } else {
            t0 = (l - r.o[i]) / r.d[i];
            t1 = (h - r.o[i]) / r.d[i];
        }
        if (t0 > t1)
            std::swap(t0, t1);
        a = std::max(a, t0);
        z = std::min(z, t1);
        if (a > z)
            return false;
    }
    entry = a;
    return true;
}
bool triangleHit(const Triangle &tri, const Ray &r, float limit, RayCull c, Hit &h) {
    Vec3 p = cross(r.direction, tri.e2);
    float det = dot(tri.e1, p);
    if (det == 0 || !std::isfinite(det) || (c == RayCull::Back && det < 0) ||
        (c == RayCull::Front && det > 0))
        return false;
    Vec3 s = sub(r.origin, tri.p);
    float un = dot(s, p);
    Vec3 q = cross(s, tri.e1);
    float vn = dot(r.direction, q);
    float tn = dot(tri.e2, q);
    if (det < 0) {
        un = -un;
        vn = -vn;
        tn = -tn;
    }
    float d = std::fabs(det);
    if (!(un >= 0 && vn >= 0 && un + vn <= d))
        return false;
    float t = tn / d;
    if (!std::isfinite(t) || t < r.tMin || t > limit)
        return false;
    h = {t, un / d, vn / d, tri.primitive, det > 0};
    return true;
}
}
size_t BLAS::nodeCapacity(size_t n) {
    if (n == 0 || n > 0x7fffffffu)
        return 0;
    size_t groups = 1;
    while (n / groups > 4)
        groups *= 2; // at this depth, groups have floor or ceil(n/groups) triangles
    size_t extra = (n / groups == 4) ? n % groups : 0;
    return 2 * groups - 1 + 2 * extra;
}
bool BLAS::build(VertexBuffer v, IndexBuffer i, Node *n, size_t nc, Triangle *t, size_t tc) {
    reset();
    if (!v.data || !i.data || !n || !t || !i.count || i.count % 3)
        return false;
    size_t nt = i.count / 3, need = nodeCapacity(nt);
    if (!need || nc < need || tc < nt)
        return false;
    for (size_t j = 0; j < nt; j++) {
        uint16_t a = i.data[3 * j], b = i.data[3 * j + 1], c = i.data[3 * j + 2];
        if (a >= v.count || b >= v.count || c >= v.count)
            return false;
        Vec3 p = pos(v.data[a]), q = pos(v.data[b]), r = pos(v.data[c]);
        if (!finite(p) || !finite(q) || !finite(r))
            return false;
        Triangle tri{p, sub(q, p), sub(r, p), uint32_t(j)};
        if (!finite(tri.e1) || !finite(tri.e2) || !finite(center(tri)) || !finite(add(p, tri.e1)) ||
            !finite(add(p, tri.e2)))
            return false;
        t[j] = tri;
    }
    nodes_ = n;
    triangles_ = t;
    vertices_ = v;
    indices_ = i;
    triangleCount_ = nt;
    buildNode(0, uint32_t(nt));
    return true;
}
uint32_t BLAS::buildNode(uint32_t first, uint32_t count) {
    uint32_t id = uint32_t(nodeCount_++);
    AABB b = emptyBox(), c = emptyBox();
    for (uint32_t i = first; i < first + count; i++) {
        extend(b, triangles_[i]);
        extend(c, center(triangles_[i]));
    } // conservative expansion for rounding at shared edges
    for (int k = 0; k < 3; k++) {
        float l = axis(b.lo, k), h = axis(b.hi, k);
        float pad = 4.f * std::numeric_limits<float>::epsilon() *
                    std::max(1.f, std::max(std::fabs(l), std::fabs(h)));
        if (k == 0) {
            b.lo.x = l - pad;
            b.hi.x = h + pad;
        } else if (k == 1) {
            b.lo.y = l - pad;
            b.hi.y = h + pad;
        } else {
            b.lo.z = l - pad;
            b.hi.z = h + pad;
        }
    }
    nodes_[id] = {b, first, count};
    if (count <= 4)
        return id;
    Vec3 span = sub(c.hi, c.lo);
    int k = span.y > span.x ? 1 : 0;
    if (span.z > axis(span, k))
        k = 2;
    uint32_t mid = first + count / 2;
    std::nth_element(triangles_ + first, triangles_ + mid, triangles_ + first + count,
                     [k](const Triangle &a, const Triangle &b) {
                         float x = axis(center(a), k), y = axis(center(b), k);
                         return x < y || (x == y && a.primitive < b.primitive);
                     });
    buildNode(first, count / 2);
    uint32_t right = buildNode(mid, count - count / 2);
    nodes_[id].first = right;
    nodes_[id].count = 0;
    return id;
}
template <bool Any, bool P>
bool BLAS::query(const Ray &r, Hit &result, RayCull c, QueryStats *s) const {
    if (P)
        ++s->rays;
    if (!valid() || !validRay(r))
        return false;
    RayData data(r);
    struct Entry {
        uint32_t id;
        float t;
    };
    Entry stack[32];
    unsigned top = 0;
    float best = r.tMax, entry;
    bool found = false;
    Hit hit{};
    if (P)
        ++s->boxTests;
    if (!boxHit(nodes_[0].bounds, data, r.tMin, best, entry))
        return false;
    stack[top++] = {0, entry};
    while (top) {
        if (P)
            s->maxStack = std::max(s->maxStack, uint32_t(top));
        Entry e = stack[--top];
        if (e.t > best)
            continue;
        const Node &n = nodes_[e.id];
        if (P)
            ++s->nodeVisits;
        if (n.count) {
            for (uint32_t k = n.first; k < n.first + n.count; k++) {
                if (P)
                    ++s->triangleTests;
                if (triangleHit(triangles_[k], r, best, c, hit)) {
                    if (Any) {
                        if (P)
                            ++s->hits;
                        return true;
                    }
                    if (!found || hit.t < best ||
                        (hit.t == best && hit.primitive < result.primitive)) {
                        result = hit;
                        best = hit.t;
                        found = true;
                    }
                }
            }
        } else {
            uint32_t l = e.id + 1, h = n.first;
            float tl, tr;
            if (P)
                s->boxTests += 2;
            bool a = boxHit(nodes_[l].bounds, data, r.tMin, best, tl),
                 b = boxHit(nodes_[h].bounds, data, r.tMin, best, tr);
            if (a && b) {
                if (tl > tr) {
                    std::swap(l, h);
                    std::swap(tl, tr);
                }
                stack[top++] = {h, tr};
                stack[top++] = {l, tl};
            } else if (a)
                stack[top++] = {l, tl};
            else if (b)
                stack[top++] = {h, tr};
        }
    }
    if (P && found)
        ++s->hits;
    return found;
}
bool BLAS::closest(const Ray &r, Hit &h, RayCull c, QueryStats *s) const {
    return s ? query<false, true>(r, h, c, s) : query<false, false>(r, h, c, nullptr);
}
bool BLAS::occluded(const Ray &r, RayCull c, QueryStats *s) const {
    Hit h{};
    return s ? query<true, true>(r, h, c, s) : query<true, false>(r, h, c, nullptr);
}
bool BLAS::surface(const Hit &h, Surface &out) const {
    if (!valid() || h.primitive >= triangleCount_ || !std::isfinite(h.u) || !std::isfinite(h.v) ||
        h.u < 0 || h.v < 0 || h.u + h.v > 1.000001f)
        return false;
    const Vertex &a = vertices_.data[indices_.data[3 * size_t(h.primitive)]],
                 &b = vertices_.data[indices_.data[3 * size_t(h.primitive) + 1]],
                 &c = vertices_.data[indices_.data[3 * size_t(h.primitive) + 2]];
    float u = h.u, v = h.v, w = 1 - u - v;
    out.position = add(pos(a), add(mul(sub(pos(b), pos(a)), u), mul(sub(pos(c), pos(a)), v)));
    out.normal = add(add(mul(a.normal, w), mul(b.normal, u)), mul(c.normal, v));
    out.geometricNormal = cross(sub(pos(b), pos(a)), sub(pos(c), pos(a)));
    out.uv = {w * a.uv.x + u * b.uv.x + v * c.uv.x, w * a.uv.y + u * b.uv.y + v * c.uv.y};
    out.color = {w * a.color.r + u * b.color.r + v * c.color.r,
                 w * a.color.g + u * b.color.g + v * c.color.g,
                 w * a.color.b + u * b.color.b + v * c.color.b};
    return true;
}
}
}
