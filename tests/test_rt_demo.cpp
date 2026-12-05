#include "rt_demo.hpp"
#include "hybrid.hpp"
#include "rt_sphere.hpp"
#include "teto.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace mvk;
using namespace mvk::rt;
static Ray gen(const Launch &l, const void *) {
    const float c = cosf(-.22f), b = sinf(-.22f), y = (l.height * .5f - l.y - .5f) / l.height;
    return Ray({0, -5 * b, -5 * c}, {(l.x + .5f - l.width * .5f) / l.height, b + c * y, c - b * y},
               .1f, 20);
}
int main() {
    using namespace mvk::rt::demo;
    assert(fabsf(fresnel(.04f, 1) - .04f) < 1e-6f && fresnel(.04f, 0) == 1.f);
    Vec3 r = reflect({0, -1, 0}, {0, 1, 0});
    assert(r.y == 1);
    BLAS b[3];
    const Vertex floor[] = {{{-8, 0, -8, 1}, {1, 1, 1}, {0, 0}, {0, 1, 0}},
                            {{-8, 0, 8, 1}, {1, 1, 1}, {0, 1}, {0, 1, 0}},
                            {{8, 0, 8, 1}, {1, 1, 1}, {1, 1}, {0, 1, 0}},
                            {{8, 0, -8, 1}, {1, 1, 1}, {1, 0}, {0, 1, 0}}};
    const uint16_t fi[] = {0, 1, 2, 0, 2, 3};
    VertexBuffer vb[] = {{tetoVertices, sizeof(tetoVertices) / sizeof(*tetoVertices)},
                         {floor, 4},
                         {rtSphereVertices, sizeof(rtSphereVertices) / sizeof(*rtSphereVertices)}};
    IndexBuffer ib[] = {{tetoIndices, sizeof(tetoIndices) / sizeof(*tetoIndices)},
                        {fi, 6},
                        {rtSphereIndices, sizeof(rtSphereIndices) / sizeof(*rtSphereIndices)}};
    std::vector<Node> nodes[3];
    std::vector<Triangle> tris[3];
    Instance in[3];
    for (int i = 0; i < 3; i++) {
        nodes[i].resize(BLAS::nodeCapacity(ib[i].count / 3));
        tris[i].resize(ib[i].count / 3);
        assert(b[i].build(vb[i], ib[i], nodes[i].data(), nodes[i].size(), tris[i].data(),
                          tris[i].size()));
        in[i].mesh = &b[i];
        in[i].material = i;
    }
    in[1].transform.m[1][3] = -1.64f;
    for (int k = 0; k < 3; k++)
        in[2].transform.m[k][k] = .4f;
    in[2].transform.m[0][3] = 1.2f;
    in[2].transform.m[1][3] = -1.24f;
    in[2].transform.m[2][3] = .25f;
    TLAS scene;
    InstanceData data[3];
    Node sn[5];
    uint32_t order[3];
    assert(scene.build(in, 3, data, 3, sn, 5, order, 3));
    SceneHit hit{};
    assert(scene.closest(Ray({1.2f, -1.24f, -3}, {0, 0, 1}), hit) && hit.instance == 2 &&
           hit.local.frontFace);
    Settings u;
    u.texture = &tetoTexture;
    RayPipeline p;
    p.raygen = gen;
    p.closestHit = shade;
    p.miss = sky;
    p.maxDepth = 2;
    p.uniforms = &u;
    constexpr int W = 160, H = 128;
    std::vector<uint16_t> a(W * H), c(W * H), d(W * H);
    SceneStats st;
    assert(traceBand(scene, p, {W, H, a.data(), nullptr}, 0, H));
    assert(traceBand(scene, p, {W, H, c.data(), nullptr}, 0, 81, &st));
    assert(traceBand(scene, p, {W, H, c.data(), nullptr}, 81, H, &st));
    assert(a == c && st.rays > W * H);
    unsigned visible[3] = {};
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            SceneHit h{};
            if (scene.closest(gen({x, y, W, H}, nullptr), h))
                ++visible[h.instance];
        }
    assert(visible[0] && visible[1] && visible[2]);
    unsigned changed[2] = {};
    for (int k = 0; k < 2; k++) {
        u.shadows = k != 0;
        u.reflections = k != 1;
        assert(traceBand(scene, p, {W, H, d.data(), nullptr}, 0, H));
        for (size_t i = 0; i < a.size(); i++)
            changed[k] += a[i] != d[i];
        assert(changed[k]);
    }
    printf(
        "RT demo PASS: %llu queries, visible %u/%u/%u, %u shadow / %u reflection pixels changed\n",
        (unsigned long long)st.rays, visible[0], visible[1], visible[2], changed[0], changed[1]);
    // Compare the same camera, geometry and shader in full RT and raster-primary hybrid.
    HybridCamera camera{};
    const float cc = cosf(-.22f), ss = sinf(-.22f);
    camera.origin = {0, -5 * ss, -5 * cc};
    camera.right = {1.f / H, 0, 0};
    camera.up = {0, cc / H, -ss / H};
    camera.forward = {0, ss, cc};
    camera.width = W;
    camera.height = H;
    size_t cap = 1298, count = 0;
    std::vector<Vertex> vv(cap * 3);
    std::vector<uint16_t> ii(cap * 3);
    std::vector<VisibilityPrimitive> pp(cap);
    for (int i = 0; i < 3; i++)
        assert(appendVisibilityMesh(vb[i], ib[i], in[i].transform, i, vv.data(), ii.data(),
                                    pp.data(), cap, count));
    assert(count == cap);
    std::vector<float> z(W * H, 1.f);
    std::vector<uint32_t> bary(W * H);
    std::vector<uint16_t> hybrid(W * H), profiled(W * H);
    RenderTarget target{W, H, hybrid.data(), z.data()};
    auto renderVis = [&]() {
        std::fill(hybrid.begin(), hybrid.end(), 0);
        std::fill(z.begin(), z.end(), 1.f);
        rasterVisibilityBand(camera, {vv.data(), vv.size()}, {ii.data(), ii.size()}, target,
                             bary.data(), 0, 83);
        rasterVisibilityBand(camera, {vv.data(), vv.size()}, {ii.data(), ii.size()}, target,
                             bary.data(), 83, H);
    };
    renderVis();
    unsigned mismatch = 0, vis[3] = {};
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            size_t i = y * W + x;
            auto id = hybrid[i];
            assert(id <= count);
            SceneHit h{};
            bool found = scene.closest(gen({x, y, W, H}, nullptr), h);
            if (id)
                vis[pp[id - 1].instance]++;
            if (found != bool(id) || (found && id && h.instance != pp[id - 1].instance))
                mismatch++;
        }
    assert(vis[0] && vis[1] && vis[2] && mismatch < 100);
    u.shadows = u.reflections = true;
    SceneStats hs;
    shadeVisibilityBand(scene, p, target, bary.data(), pp.data(), count, 0, H, &hs);
    profiled = hybrid;
    assert(hs.rays > 0 && hs.rays < st.rays);
    renderVis();
    shadeVisibilityBand(scene, p, target, bary.data(), pp.data(), count, 0, H);
    assert(profiled == hybrid);
    unsigned delta = 0;
    for (size_t i = 0; i < a.size(); i++)
        delta += a[i] != hybrid[i];
    u.shadows = u.reflections = false;
    renderVis();
    SceneStats none;
    shadeVisibilityBand(scene, p, target, bary.data(), pp.data(), count, 0, H, &none);
    assert(none.rays == 0 && hybrid != profiled);
    printf(
        "Hybrid scene: %u/%u/%u visible, %u visibility disagreements, %u changed RGB565 pixels; scene queries %llu -> %llu; raster-only zero queries\n",
        vis[0], vis[1], vis[2], mismatch, delta, (unsigned long long)st.rays,
        (unsigned long long)hs.rays);
    // Indexed visibility uses original mesh vertices, shared projection and primitive IDs.
    // Exact floating-edge reference versus old expanded geometry at the same camera.
    renderVis();
    const auto referenceIds = hybrid;
    const auto referenceZ = z;
    const auto referenceBary = bary;
    std::vector<Vertex> world[3];
    std::vector<uint16_t> first[3], map[3];
    std::vector<Projected> projection[3];
    std::vector<TriBin> binsA[3], binsB[3];
    IndexedPassCache cache[3];
    unsigned totalUnique = 0;
    for (int i = 0; i < 3; i++) {
        world[i].assign(vb[i].data, vb[i].data + vb[i].count);
        for (auto &v : world[i]) {
            auto q = in[i].transform.point({v.position.x, v.position.y, v.position.z});
            v.position = {q.x, q.y, q.z, 1};
            if (i == 1)
                v.uv = {q.x, q.z};
        }
        first[i].resize(vb[i].count);
        map[i].resize(ib[i].count);
        auto &c = cache[i];
        c.count = Device::buildPositionRemap(world[i].data(), world[i].size(), ib[i].data,
                                             ib[i].count, first[i].data(), map[i].data());
        totalUnique += c.count;
        projection[i].resize(c.count);
        binsA[i].resize(ib[i].count / 3 / 2);
        binsB[i].resize(ib[i].count / 3 - binsA[i].size());
        c.first = first[i].data();
        c.map = map[i].data();
        c.projected = projection[i].data();
        c.bins[0] = binsA[i].data();
        c.bins[1] = binsB[i].data();
    }
    auto drawIndexedScene = [&](bool fixed, bool direct) {
        std::fill(hybrid.begin(), hybrid.end(), 0);
        std::fill(z.begin(), z.end(), 1.f);
        std::fill(bary.begin(), bary.end(), 0);
        uint32_t base = 0;
        for (int i = 0; i < 3; i++) {
            auto uniforms = visibilityUniforms(camera, bary.data());
            uniforms.material = i;
            uniforms.texture = &tetoTexture;
            Device device(W, H, hybrid.data(), z.data());
            if (direct)
                bindDirectUnlitPass(device, {world[i].data(), world[i].size()}, ib[i], uniforms,
                                    fixed);
            else
                bindVisibilityPass(device, {world[i].data(), world[i].size()}, ib[i], uniforms,
                                   fixed, base);
            auto &c = cache[i];
            c.prepare(device, 0, c.count);
            c.classify(device, 0, binsA[i].size(), 0);
            c.classify(device, binsA[i].size(), ib[i].count / 3, 1);
            c.bindDraw(device, true);
            device.drawBand(0, 83);
            device.drawBand(83, H);
            base += ib[i].count / 3;
        }
    };
    drawIndexedScene(false, false);
    assert(hybrid == referenceIds && z == referenceZ);
    for (size_t i = 0; i < bary.size(); i++)
        if (hybrid[i])
            assert(bary[i] == referenceBary[i]);
    drawIndexedScene(true, false);
    unsigned fixedDiff = 0;
    for (size_t i = 0; i < hybrid.size(); i++)
        fixedDiff += hybrid[i] != referenceIds[i];
    assert(fixedDiff < 300);
    u.unlit = true;
    shadeVisibilityBand(scene, p, target, bary.data(), pp.data(), count, 0, H);
    auto fixedUnlit = hybrid;
    drawIndexedScene(true, true);
    shadeRasterBackground(p, target, 0, H);
    unsigned unlitDiff = 0;
    for (size_t i = 0; i < hybrid.size(); i++)
        unlitDiff += hybrid[i] != fixedUnlit[i];
    assert(unlitDiff < 300);
    printf(
        "Indexed scene: %u unique positions; float IDs/depth/bary exact, fixed coverage %u differing primitive IDs; direct/fixed visibility unlit %u differing RGB565 pixels\n",
        totalUnique, fixedDiff, unlitDiff);
}
