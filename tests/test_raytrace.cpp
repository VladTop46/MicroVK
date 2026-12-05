#include "raytrace.hpp"
#include "teto.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
#include <random>
#include <cmath>
using namespace mvk;
using namespace mvk::rt;
static Vertex vert(float x, float y, float z, float u = 0, float v = 0) {
    return {{x, y, z, 1}, {1, 0, 0}, {u, v}, {0, 0, 1}};
}
// Independent double precision reference, no BVH.
struct D {
    double x, y, z;
};
static D d(Vec3 p) {
    return {p.x, p.y, p.z};
}
static D d(Vec4 p) {
    return {p.x, p.y, p.z};
}
static D sub(D a, D b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
static D cross(D a, D b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
static double dot(D a, D b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
static bool brute(VertexBuffer v, IndexBuffer i, Ray r, RayCull mode, double &best) {
    bool found = false;
    best = r.tMax;
    for (size_t k = 0; k < i.count; k += 3) {
        D a = d(v.data[i.data[k]].position), e = sub(d(v.data[i.data[k + 1]].position), a),
          f = sub(d(v.data[i.data[k + 2]].position), a), p = cross(d(r.direction), f);
        double det = dot(e, p);
        if (det == 0 || (mode == RayCull::Back && det < 0) || (mode == RayCull::Front && det > 0))
            continue;
        D s = sub(d(r.origin), a), q = cross(s, e);
        double u = dot(s, p) / det, w = dot(d(r.direction), q) / det, t = dot(f, q) / det;
        if (u >= 0 && w >= 0 && u + w <= 1 && t >= r.tMin && t <= best) {
            found = true;
            best = t;
        }
    }
    return found;
}
int main() {
    BLAS b;
    Hit h{};
    Surface s{};
    Node n[3];
    Triangle t[5];
    Vertex v[] = {vert(0, 0, 2), vert(1, 0, 2, 1, 0), vert(0, 1, 2, 0, 1),
                  vert(0, 0, 4), vert(1, 0, 4),       vert(0, 1, 4)};
    uint16_t idx[] = {0, 1, 2, 3, 4, 5, 0, 1, 2, 0, 0, 0, 3, 4, 5};
    assert(BLAS::nodeCapacity(5) == 3);
    assert(!b.build({v, 6}, {idx, 15}, n, 2, t, 5));
    assert(!b.valid());
    assert(b.build({v, 6}, {idx, 15}, n, 3, t, 5));
    assert(b.nodeCount() == 3);
    Ray r({.25f, .25f, 0}, {0, 0, 2});
    assert(b.closest(r, h) && h.t == 1 && h.primitive == 0 && !h.frontFace);
    assert(b.surface(h, s) && s.uv.x == .25f && s.uv.y == .25f && s.position.z == 2);
    assert(!b.occluded(r, RayCull::Back));
    assert(b.occluded(r, RayCull::Front));
    assert(!b.occluded(Ray({.25f, .25f, 0}, {0, 0, 2}, 0, .9f)));
    assert(b.closest(Ray({.25f, .25f, 0}, {0, 0, 2}, 1.1f, 3), h) && h.t == 2);
    assert(!b.occluded(Ray({2, 0, 0}, {0, 0, 1})));
    assert(b.occluded(Ray({0, 0, 0}, {0, 0, 1})));
    assert(!b.occluded(Ray({0, 0, 0}, {0, 0, 0})));
    assert(b.occluded(Ray({.25f, .25f, 3}, {0, 0, -1}), RayCull::Back));
    uint16_t bad[] = {0, 1, 99};
    assert(!b.build({v, 6}, {bad, 3}, n, 3, t, 5));
    assert(!b.valid());
    VertexBuffer vb{tetoVertices, sizeof(tetoVertices) / sizeof(*tetoVertices)};
    IndexBuffer ib{tetoIndices, sizeof(tetoIndices) / sizeof(*tetoIndices)};
    std::vector<Node> nodes(BLAS::nodeCapacity(ib.count / 3));
    std::vector<Triangle> triangles(ib.count / 3);
    assert(b.build(vb, ib, nodes.data(), nodes.size(), triangles.data(), triangles.size()));
    std::mt19937 rng(4387);
    std::uniform_real_distribution<float> p(-1.5f, 1.5f), y(-.1f, 2.1f);
    QueryStats stats{};
    unsigned hits = 0;
    for (int k = 0; k < 6000; k++) {
        Vec3 origin{p(rng), y(rng), k % 2 ? 3.f : -3.f};
        Vec3 target{p(rng) * .4f, y(rng), p(rng) * .2f};
        Ray ray(origin, {target.x - origin.x, target.y - origin.y, target.z - origin.z}, .0001f,
                k % 7 == 0 ? .7f : 2.f);
        RayCull mode = static_cast<RayCull>(k % 3);
        double ref;
        bool expect = brute(vb, ib, ray, mode, ref);
        Hit a{}, c{};
        bool got = b.closest(ray, a, mode, &stats);
        assert(got == expect);
        assert(b.closest(ray, c, mode) == got);
        assert(b.occluded(ray, mode) == got);
        if (got) {
            hits++;
            assert(std::fabs(a.t - ref) < 2e-5);
            assert(a.t == c.t && a.primitive == c.primitive && a.u == c.u && a.v == c.v);
            assert(b.surface(a, s));
        }
    }
    assert(stats.rays == 6000 && stats.hits == hits && hits > 100 &&
           stats.triangleTests < 6000ull * 1128 / 4);
    printf(
        "RT PASS: %zu triangles, %zu nodes, %zu bytes, %u hits / 6000, %llu triangle tests, stack %u\n",
        b.triangleCount(), b.nodeCount(),
        nodes.size() * sizeof(Node) + triangles.size() * sizeof(Triangle), hits,
        (unsigned long long)stats.triangleTests, stats.maxStack);
}
