#include "rt_pipeline.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace mvk;
using namespace mvk::rt;
static Ray gen(const Launch &l, const void *) {
    return Ray({l.x * .1f, l.y * .1f, 0}, {0, 0, 1}, 0, 20);
}
static Color miss(const Ray &, const void *) {
    return {0, 0, 1};
}
static Color shade(const Ray &, const SceneHit &, const Surface &s, const TraceContext &c,
                   const void *) {
    assert(c.depth == 1);
    return c.trace(Ray(s.position, {0, 0, -1}, .01f, 20));
}
int main() {
    Affine a, b;
    a.m[0][0] = 2;
    a.m[0][1] = .5f;
    a.m[1][2] = .25f;
    a.m[2][0] = .3f;
    a.m[2][2] = 3;
    a.m[0][3] = 7;
    assert(a.inverse(b));
    Vec3 p = b.point(a.point({1, 2, 3}));
    assert(fabs(p.x - 1) < 1e-5 && fabs(p.y - 2) < 1e-5 && fabs(p.z - 3) < 1e-5);
    Vertex v[] = {{{0, 0, 0, 1}, {1, 1, 1}, {0, 0}, {0, 0, 1}},
                  {{1, 0, 0, 1}, {1, 1, 1}, {1, 0}, {0, 0, 1}},
                  {{0, 1, 0, 1}, {1, 1, 1}, {0, 1}, {0, 0, 1}}};
    uint16_t ix[] = {0, 1, 2};
    BLAS mesh;
    Node bn[1];
    Triangle bt[1];
    assert(mesh.build({v, 3}, {ix, 3}, bn, 1, bt, 1));
    Instance i[2];
    i[0].mesh = i[1].mesh = &mesh;
    i[0].transform.m[2][3] = 2;
    i[0].transform.m[0][0] = 2;
    i[0].mask = 1;
    i[1].transform.m[2][3] = 4;
    i[1].transform.m[0][0] = -1;
    i[1].transform.m[0][3] = 1;
    i[1].mask = 2;
    InstanceData data[2];
    Node nodes[3];
    uint32_t order[2];
    TLAS scene;
    assert(!scene.build(i, 2, data, 2, nodes, 2, order, 2));
    assert(scene.build(i, 2, data, 2, nodes, 3, order, 2));
    SceneHit h{};
    Surface s{};
    Ray r({.25f, .25f, 0}, {0, 0, 2}, 0, 20);
    SceneStats st;
    assert(scene.closest(r, h, RayCull::None, 3, &st) && h.instance == 0 && h.local.t == 1 &&
           !h.local.frontFace);
    assert(scene.surface(h, s) && fabs(s.position.z - 2) < 1e-6 && s.geometricNormal.z == 1);
    assert(scene.closest(r, h, RayCull::None, 2) && h.instance == 1 && h.local.t == 2 &&
           h.local.frontFace);
    assert(scene.surface(h, s) && s.geometricNormal.z == -1);
    assert(scene.closest(r, h, RayCull::Back) && h.instance == 1);
    assert(!scene.occluded(r, RayCull::None, 4));
    assert(scene.occluded(r, RayCull::Front, 1));
    assert(!scene.occluded(Ray(r.origin, r.direction, 0, .9f)));
    assert(st.rays == 1 && st.blas.rays > 0);
    RayPipeline pipeline;
    pipeline.raygen = gen;
    pipeline.closestHit = shade;
    pipeline.miss = miss;
    pipeline.maxDepth = 2;
    uint16_t pixels[16], profile[16];
    SceneStats ps;
    assert(traceBand(scene, pipeline, {4, 4, pixels, nullptr}, 0, 4));
    assert(traceBand(scene, pipeline, {4, 4, profile, nullptr}, 0, 2, &ps));
    assert(traceBand(scene, pipeline, {4, 4, profile, nullptr}, 2, 4, &ps));
    for (int k = 0; k < 16; k++)
        assert(pixels[k] == profile[k] && pixels[k] == Device::pack({0, 0, 1}));
    assert(ps.rays == 32);
    pipeline.maxDepth = 1;
    assert(traceBand(scene, pipeline, {4, 4, pixels, nullptr}, 0, 4));
    assert(pixels[0] == 0);
    i[0].transform.m[0][0] = 0;
    assert(!scene.build(i, 2, data, 2, nodes, 3, order, 2) && !scene.valid());
    puts("TLAS / affine / masks / mirrored culling / ray pipeline PASS");
}
