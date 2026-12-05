#include "hybrid.hpp"
#include "rt_demo.hpp"
#include <cassert>
#include <vector>
#include <cstdio>
using namespace mvk;
using namespace mvk::rt;
static HybridCamera cam;
static Ray gen(const Launch &l, const void *) {
    return Ray(
        cam.origin,
        {(l.x + .5f - l.width * .5f) * cam.right.x, (l.height * .5f - l.y - .5f) * cam.up.y, 1},
        .1f, 20.f);
}
static Color miss(const Ray &, const void *) {
    return {0, 0, 0};
}
static Color shade(const Ray &, const SceneHit &h, const Surface &s, const TraceContext &,
                   const void *) {
    assert(h.local.t > 0);
    return {s.uv.x, s.uv.y, .5f};
}
int main() {
    const int W = 64, H = 64;
    cam.origin = {0, 0, 0};
    cam.right = {.025f, 0, 0};
    cam.up = {0, .025f, 0};
    cam.forward = {0, 0, 1};
    cam.width = W;
    cam.height = H;
    Vertex v[] = {{{-.8f, -.8f, 2, 1}, {1, 1, 1}, {0, 0}, {0, 0, -1}},
                  {{.8f, -.8f, 2, 1}, {1, 1, 1}, {1, 0}, {0, 0, -1}},
                  {{0, .8f, 2, 1}, {1, 1, 1}, {.5f, 1}, {0, 0, -1}}};
    uint16_t ix[] = {0, 1, 2};
    BLAS b;
    Node bn[1];
    Triangle bt[1];
    assert(b.build({v, 3}, {ix, 3}, bn, 1, bt, 1));
    Instance in[2];
    in[0].mesh = in[1].mesh = &b;
    in[1].transform.m[2][3] = 1;
    in[1].transform.m[0][3] = .1f;
    TLAS scene;
    InstanceData data[2];
    Node n[3];
    uint32_t order[2];
    assert(scene.build(in, 2, data, 2, n, 3, order, 2));
    Vertex vv[6];
    uint16_t ii[6];
    VisibilityPrimitive pr[2];
    size_t count = 0;
    assert(appendVisibilityMesh({v, 3}, {ix, 3}, in[0].transform, 0, vv, ii, pr, 2, count));
    assert(appendVisibilityMesh({v, 3}, {ix, 3}, in[1].transform, 1, vv, ii, pr, 2, count));
    assert(count == 2 &&
           !appendVisibilityMesh({v, 3}, {ix, 3}, in[0].transform, 0, vv, ii, pr, 2, count));
    std::vector<uint16_t> fb(W * H), full(W * H), other(W * H);
    std::vector<float> z(W * H, 1);
    std::vector<uint32_t> bary(W * H);
    RenderTarget rt{W, H, fb.data(), z.data()};
    RayPipeline p;
    p.raygen = gen;
    p.closestHit = shade;
    p.miss = miss;
    rasterVisibilityBand(cam, {vv, 6}, {ii, 6}, rt, bary.data(), 0, 23);
    rasterVisibilityBand(cam, {vv, 6}, {ii, 6}, rt, bary.data(), 23, H);
    assert(fb[32 * W + 32] == 1);
    unsigned visible = 0;
    for (auto id : fb)
        visible += id != 0;
    assert(visible > 450);
    SceneStats st;
    shadeVisibilityBand(scene, p, rt, bary.data(), pr, count, 0, H, &st);
    assert(st.rays == 0);
    assert(traceBand(scene, p, {W, H, full.data(), nullptr}, 0, H));
    unsigned difference = 0, large = 0;
    for (size_t i = 0; i < fb.size(); i++) {
        difference += fb[i] != full[i];
        if (fb[i] && full[i]) {
            int dr = int(fb[i] >> 11) - int(full[i] >> 11),
                dg = int((fb[i] >> 5) & 63) - int((full[i] >> 5) & 63);
            large += abs(dr) > 1 || abs(dg) > 1;
        }
    }
    assert(large == 0 && difference < 100);
    printf(
        "Hybrid PASS: %u visible, %u differing pixels (coverage/quantization), zero primary BVH queries\n",
        visible, difference);
}
