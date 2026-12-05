#include "rt_pipeline.hpp"
#include <algorithm>
#include <cmath>
namespace mvk {
namespace rt {
namespace {
float ax(Vec3 p, int i) {
    return i == 0 ? p.x : i == 1 ? p.y : p.z;
}
bool finite(Vec3 p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
Vec3 norm(Vec3 p) {
    float l = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
    return l > 0 && std::isfinite(l) ? Vec3{p.x / l, p.y / l, p.z / l} : Vec3{0, 0, 0};
}
float det(const Affine &a) {
    auto &m = a.m;
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
           m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}
AABB empty() {
    float f = std::numeric_limits<float>::infinity();
    return {{f, f, f}, {-f, -f, -f}};
}
void extend(AABB &b, Vec3 p) {
    b.lo = {std::min(b.lo.x, p.x), std::min(b.lo.y, p.y), std::min(b.lo.z, p.z)};
    b.hi = {std::max(b.hi.x, p.x), std::max(b.hi.y, p.y), std::max(b.hi.z, p.z)};
}
struct Slab {
    float o[3], d[3], inv[3];
    Slab(const Ray &r)
        : o{r.origin.x, r.origin.y, r.origin.z}, d{r.direction.x, r.direction.y, r.direction.z} {
        for (int k = 0; k < 3; k++)
            inv[k] = d[k] ? 1.f / d[k] : 0;
    }
    bool hit(const AABB &b, float a, float z, float &entry) const {
        for (int k = 0; k < 3; k++) {
            float l = ax(b.lo, k), h = ax(b.hi, k);
            if (!d[k]) {
                if (o[k] < l || o[k] > h)
                    return false;
                continue;
            }
            float x = std::isfinite(inv[k]) ? (l - o[k]) * inv[k] : (l - o[k]) / d[k],
                  y = std::isfinite(inv[k]) ? (h - o[k]) * inv[k] : (h - o[k]) / d[k];
            if (x > y)
                std::swap(x, y);
            a = std::max(a, x);
            z = std::min(z, y);
            if (a > z)
                return false;
        }
        entry = a;
        return true;
    }
};
}
Vec3 Affine::vector(Vec3 p) const {
    return {m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z,
            m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z,
            m[2][0] * p.x + m[2][1] * p.y + m[2][2] * p.z};
}
Vec3 Affine::point(Vec3 p) const {
    Vec3 q = vector(p);
    return {q.x + m[0][3], q.y + m[1][3], q.z + m[2][3]};
}
bool Affine::inverse(Affine &out) const {
    float d = det(*this);
    if (!std::isfinite(d) || d == 0)
        return false;
    Affine a;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            int r = (j + 1) % 3, s = (j + 2) % 3, c = (i + 1) % 3, e = (i + 2) % 3;
            a.m[i][j] = (m[r][c] * m[s][e] - m[r][e] * m[s][c]) / d;
        }
    Vec3 t = a.vector({m[0][3], m[1][3], m[2][3]});
    a.m[0][3] = -t.x;
    a.m[1][3] = -t.y;
    a.m[2][3] = -t.z;
    for (auto &row : a.m)
        for (float x : row)
            if (!std::isfinite(x))
                return false;
    out = a;
    return true;
}
bool TLAS::build(const Instance *in, size_t n, InstanceData *data, size_t dc, Node *nodes,
                 size_t nc, uint32_t *order, size_t oc) {
    reset();
    size_t need = nodeCapacity(n);
    if (!need || !in || !data || !nodes || !order || dc < n || nc < need || oc < n)
        return false;
    for (size_t i = 0; i < n; i++) {
        AABB b;
        if (!in[i].mesh || !in[i].mesh->bounds(b) || !in[i].transform.inverse(data[i].inverse))
            return false;
        data[i].instance = in[i];
        data[i].mirrored = det(in[i].transform) < 0;
        AABB world = empty();
        for (int k = 0; k < 8; k++) {
            Vec3 p = in[i].transform.point(
                {k & 1 ? b.hi.x : b.lo.x, k & 2 ? b.hi.y : b.lo.y, k & 4 ? b.hi.z : b.lo.z});
            if (!finite(p))
                return false;
            extend(world, p);
        }
        for (int k = 0; k < 3; k++) {
            float l = ax(world.lo, k), h = ax(world.hi, k),
                  pad = 8 * std::numeric_limits<float>::epsilon() *
                        std::max(1.f, std::max(std::fabs(l), std::fabs(h)));
            if (k == 0) {
                world.lo.x -= pad;
                world.hi.x += pad;
            } else if (k == 1) {
                world.lo.y -= pad;
                world.hi.y += pad;
            } else {
                world.lo.z -= pad;
                world.hi.z += pad;
            }
        }
        data[i].bounds = world;
        order[i] = uint32_t(i);
    }
    nodes_ = nodes;
    data_ = data;
    order_ = order;
    count_ = n;
    buildNode(0, uint32_t(n));
    return true;
}
uint32_t TLAS::buildNode(uint32_t first, uint32_t count) {
    uint32_t id = uint32_t(used_++);
    AABB b = empty();
    for (uint32_t i = first; i < first + count; i++) {
        auto &a = data_[order_[i]].bounds;
        extend(b, a.lo);
        extend(b, a.hi);
    }
    nodes_[id] = {b, first, count};
    if (count == 1)
        return id;
    Vec3 span{b.hi.x - b.lo.x, b.hi.y - b.lo.y, b.hi.z - b.lo.z};
    int k = span.y > span.x ? 1 : 0;
    if (span.z > ax(span, k))
        k = 2;
    uint32_t mid = first + count / 2;
    std::nth_element(order_ + first, order_ + mid, order_ + first + count,
                     [&](uint32_t a, uint32_t b) {
                         auto &x = data_[a].bounds;
                         auto &y = data_[b].bounds;
                         float p = .5f * ax(x.lo, k) + .5f * ax(x.hi, k),
                               q = .5f * ax(y.lo, k) + .5f * ax(y.hi, k);
                         return p < q || (p == q && a < b);
                     });
    buildNode(first, count / 2);
    nodes_[id].first = buildNode(mid, count - count / 2);
    nodes_[id].count = 0;
    return id;
}
template <bool Any, bool P>
bool TLAS::query(const Ray &r, SceneHit &result, RayCull c, uint32_t mask, SceneStats *s) const {
    if (P)
        ++s->rays;
    if (!valid() || !finite(r.origin) || !finite(r.direction) ||
        (!r.direction.x && !r.direction.y && !r.direction.z) || !std::isfinite(r.tMin) ||
        std::isnan(r.tMax) || r.tMin < 0 || r.tMax < r.tMin)
        return false;
    Slab slab(r);
    struct Entry {
        uint32_t i;
        float t;
    };
    Entry stack[32];
    unsigned top = 0;
    float best = r.tMax, t;
    if (P)
        ++s->boxTests;
    if (!slab.hit(nodes_[0].bounds, r.tMin, best, t))
        return false;
    stack[top++] = {0, t};
    bool found = false;
    while (top) {
        auto e = stack[--top];
        if (e.t > best)
            continue;
        const Node &n = nodes_[e.i];
        if (n.count) {
            uint32_t i = order_[n.first];
            const auto &a = data_[i];
            if (!(mask & a.instance.mask))
                continue;
            if (P)
                ++s->instanceTests;
            Ray local(a.inverse.point(r.origin), a.inverse.vector(r.direction), r.tMin, best);
            RayCull mode = c;
            if (a.mirrored && c != RayCull::None)
                mode = c == RayCull::Front ? RayCull::Back : RayCull::Front;
            QueryStats *stats = P ? &s->blas : nullptr;
            if (Any) {
                if (a.instance.mesh->occluded(local, mode, stats))
                    return true;
            } else {
                Hit h{};
                if (a.instance.mesh->closest(local, h, mode, stats) &&
                    (!found || h.t < best || (h.t == best && i < result.instance))) {
                    h.frontFace = h.frontFace != a.mirrored;
                    result = {h, i};
                    best = h.t;
                    found = true;
                }
            }
        } else {
            uint32_t l = e.i + 1, h = n.first;
            float a, b;
            if (P)
                s->boxTests += 2;
            bool x = slab.hit(nodes_[l].bounds, r.tMin, best, a),
                 y = slab.hit(nodes_[h].bounds, r.tMin, best, b);
            if (x && y) {
                if (a > b) {
                    std::swap(a, b);
                    std::swap(l, h);
                }
                stack[top++] = {h, b};
                stack[top++] = {l, a};
            } else if (x)
                stack[top++] = {l, a};
            else if (y)
                stack[top++] = {h, b};
        }
    }
    return found;
}
bool TLAS::closest(const Ray &r, SceneHit &h, RayCull c, uint32_t m, SceneStats *s) const {
    return s ? query<false, true>(r, h, c, m, s) : query<false, false>(r, h, c, m, nullptr);
}
bool TLAS::occluded(const Ray &r, RayCull c, uint32_t m, SceneStats *s) const {
    SceneHit h{};
    return s ? query<true, true>(r, h, c, m, s) : query<true, false>(r, h, c, m, nullptr);
}
bool TLAS::surface(const SceneHit &h, Surface &s) const {
    if (!valid() || h.instance >= count_)
        return false;
    auto &a = data_[h.instance];
    if (!a.instance.mesh->surface(h.local, s))
        return false;
    s.position = a.instance.transform.point(s.position);
    auto normal = [&](Vec3 p) {
        auto &m = a.inverse.m;
        return norm({m[0][0] * p.x + m[1][0] * p.y + m[2][0] * p.z,
                     m[0][1] * p.x + m[1][1] * p.y + m[2][1] * p.z,
                     m[0][2] * p.x + m[1][2] * p.y + m[2][2] * p.z});
    };
    s.normal = normal(s.normal);
    s.geometricNormal = normal(s.geometricNormal);
    if (a.mirrored)
        s.geometricNormal = {-s.geometricNormal.x, -s.geometricNormal.y, -s.geometricNormal.z};
    return true;
}
Color TraceContext::trace(const Ray &r) const {
    if (depth >= pipeline.maxDepth || depth >= 4)
        return {0, 0, 0};
    SceneHit h{};
    Surface s{};
    if (scene.closest(r, h, pipeline.cull, pipeline.mask, stats) && scene.surface(h, s)) {
        TraceContext child{scene, pipeline, depth + 1, stats};
        return pipeline.closestHit ? pipeline.closestHit(r, h, s, child, pipeline.uniforms)
                                   : Color{0, 0, 0};
    }
    return pipeline.miss ? pipeline.miss(r, pipeline.uniforms) : Color{0, 0, 0};
}
bool traceBand(const TLAS &scene, const RayPipeline &p, RenderTarget target, int first, int end,
               SceneStats *stats) {
    if (!scene.valid() || !p.raygen || !p.closestHit || !p.maxDepth || p.maxDepth > 4 ||
        !target.color || target.width <= 0 || target.height <= 0 || first < 0 || end < first ||
        end > target.height)
        return false;
    TraceContext c{scene, p, 0, stats};
    for (int y = first; y < end; y++)
        for (int x = 0; x < target.width; x++) {
            Color v = c.trace(p.raygen({x, y, target.width, target.height}, p.uniforms));
            target.color[size_t(y) * target.width + x] = Device::pack(v);
        }
    return true;
}
}
}
