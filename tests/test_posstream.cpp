#include "microvk.hpp"
#include "teto.hpp"
#include <vector>
#include <cassert>
#include <cstdio>
#include <cmath>
using namespace mvk;
struct U {
    float a, zoom, pitch;
};
static Vec4 vsPos(const Vertex &v, const void *ptr) {
    auto u = *static_cast<const U *>(ptr);
    auto p = v.position;
    p.y -= .967896f;
    float x = p.x * cosf(u.a) - p.z * sinf(u.a), z = p.x * sinf(u.a) + p.z * cosf(u.a);
    float y = p.y * cosf(u.pitch) - z * sinf(u.pitch);
    z = p.y * sinf(u.pitch) + z * cosf(u.pitch) + 4.f;
    return {x * u.zoom * .8f, y * u.zoom, z - .1f, z};
}
static Varying vs(const Vertex &v, const void *ptr) {
    return {vsPos(v, ptr), v.color, v.uv, v.normal};
}
static Color fs(const Fragment &f, const void *) {
    return tetoTexture.sample(f.uv);
}
static uint16_t raw(const Fragment &f, const void *) {
    return tetoTexture.sampleNearest565(f.uv);
}
int main() {
    const size_t nv = sizeof(tetoVertices) / sizeof(*tetoVertices),
                 ni = sizeof(tetoIndices) / sizeof(*tetoIndices);
    std::vector<uint16_t> first(nv), map(ni);
    size_t cnt =
        Device::buildPositionRemap(tetoVertices, nv, tetoIndices, ni, first.data(), map.data());
    assert(cnt == 682);
    for (size_t k = 0; k < ni; k++) {
        auto a = tetoVertices[tetoIndices[k]].position, b = tetoVertices[first[map[k]]].position;
        assert(a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w);
    }
    std::vector<uint16_t> fb(160 * 128), fb2(fb.size());
    std::vector<float> z(fb.size()), z2(fb.size());
    Device ref(160, 128, fb.data(), z.data()), pos(160, 128, fb2.data(), z2.data());
    std::vector<Varying> v(nv);
    std::vector<Projected> pr(nv), pp(cnt);
    Pipeline p(vs, fs);
    p.attributes = AttrUV;
    p.fragment565 = raw;
    p.positionVertex = vsPos;
    unsigned cases = 0;
    for (bool cull : {false, true})
        for (bool fixed : {false, true})
            for (float ang = 0; ang < 6.3f; ang += .41f)
                for (float zoom : {3.f, 4.f, 7.f, 12.f})
                    for (float pitch : {0.f, .5f, -.9f}) {
                        p.cullBack = cull;
                        U u{ang, zoom, pitch};
                        for (auto d : {&ref, &pos}) {
                            d->bindPipeline(p);
                            d->bindVertexBuffer({tetoVertices, nv});
                            d->bindIndexBuffer({tetoIndices, ni});
                            d->bindUniforms(&u);
                            d->optimized = true;
                            d->fixedEdges = fixed;
                        }
                        ref.prepareVertices(v.data());
                        ref.bindPrepared(v.data());
                        ref.prepareProjectionRange(v.data(), pr.data(), 0, nv);
                        ref.bindProjection(pr.data());
                        pos.preparePositionRange(first.data(), pp.data(), 0, cnt / 2);
                        pos.preparePositionRange(first.data(), pp.data(), cnt / 2, cnt);
                        pos.bindProjection(pp.data());
                        pos.bindPositionStream(map.data());
                        for (int split : {0, 40, 82, 128}) {
                            ref.clear({0, 0, 0});
                            pos.clear({0, 0, 0});
                            ref.drawBand(0, split);
                            ref.drawBand(split, 128);
                            pos.drawBand(0, split);
                            pos.drawBand(split, 128);
                            assert(fb == fb2 && z == z2 &&
                                   ref.stats.fragments == pos.stats.fragments);
                            ++cases;
                        }
                    }
    // profiled instantiation of the position stream path must match the plain one
    {
        U u{1.f, 4.f, .2f};
        p.cullBack = true;
        pos.bindPipeline(p);
        pos.bindUniforms(&u);
        pos.preparePositionRange(first.data(), pp.data(), 0, cnt);
        pos.bindProjection(pp.data());
        pos.bindPositionStream(map.data());
        pos.profiling = false;
        pos.clear({0, 0, 0});
        pos.drawBand(0, 128);
        auto c0 = fb2;
        auto z0 = z2;
        auto n0 = pos.stats.fragments;
        pos.profiling = true;
        pos.clear({0, 0, 0});
        pos.drawBand(0, 128);
        pos.profiling = false;
        assert(c0 == fb2 && z0 == z2 && n0 == pos.stats.fragments &&
               pos.profile.calls[Shade] == n0);
    }
    // front face convention: front = clockwise in y-up clip space (area>0 in y-down screen); cullBack removes the other side
    {
        std::vector<uint16_t> f(64 * 64);
        std::vector<float> zz(f.size());
        Device d(64, 64, f.data(), zz.data());
        auto id = [](const Vertex &q, const void *) {
            return Varying{q.position, q.color, q.uv, q.normal};
        };
        auto col = [](const Fragment &q, const void *) { return q.color; };
        Pipeline c(id, col, true, true);
        d.bindPipeline(c);
        Vertex ccw[] = {{{-1, -1, .3f, 1}, {1, 0, 0}},
                        {{1, -1, .3f, 1}, {1, 0, 0}},
                        {{0, 1, .3f, 1}, {1, 0, 0}}};
        uint16_t i[] = {0, 1, 2};
        d.bindVertexBuffer({ccw, 3});
        d.bindIndexBuffer({i, 3});
        d.clear({0, 0, 0});
        d.drawIndexed();
        assert(d.stats.fragments == 0);
        uint16_t j[] = {0, 2, 1};
        d.bindIndexBuffer({j, 3});
        d.clear({0, 0, 0});
        d.drawIndexed();
        assert(d.stats.fragments == 2048);
    }
    printf(
        "PASS position stream: %zu unique positions, %u renders identical to Varying-cache path (cull on/off, clipping, bands); cull convention\n",
        cnt, cases);
}
