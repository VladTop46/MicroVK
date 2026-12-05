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
    Device ref(160, 128, fb.data(), z.data()), bn(160, 128, fb2.data(), z2.data());
    std::vector<Projected> pp(cnt);
    std::vector<TriBin> la(ni / 3 + 1), lb(ni / 3 + 1);
    Pipeline p(vs, fs);
    p.attributes = AttrUV;
    p.fragment565 = raw;
    p.positionVertex = vsPos;
    unsigned cases = 0;
    size_t partial = 0, total = 0;
    for (bool cull : {false, true})
        for (bool fixed : {false, true})
            for (float ang = 0; ang < 6.3f; ang += .41f)
                for (float zoom : {2.f, 3.f, 4.f, 7.f, 12.f})
                    for (float pitch : {0.f, .5f, -.9f}) {
                        p.cullBack = cull;
                        U u{ang, zoom, pitch};
                        for (auto d : {&ref, &bn}) {
                            d->bindPipeline(p);
                            d->bindVertexBuffer({tetoVertices, nv});
                            d->bindIndexBuffer({tetoIndices, ni});
                            d->bindUniforms(&u);
                            d->optimized = true;
                            d->fixedEdges = fixed;
                            d->preparePositionRange(first.data(), pp.data(), 0, cnt);
                            d->bindProjection(pp.data());
                            d->bindPositionStream(map.data());
                        }
                        const size_t nt = ni / 3, mid = nt / 2 + (cases & 1);
                        size_t na = ref.binTriangles(0, mid, la.data()),
                               nb = bn.binTriangles(mid, nt, lb.data());
                        bn.bindTriangleBins(la.data(), na, lb.data(), nb);
                        for (size_t k = 0; k < na; k++)
                            partial += la[k].i >> 31;
                        for (size_t k = 0; k < nb; k++)
                            partial += lb[k].i >> 31;
                        total += na + nb;
                        ref.bindTriangleBins(nullptr, 0, nullptr, 0);
                        for (int split : {0, 40, 82, 128}) {
                            ref.clear({0, 0, 0});
                            bn.clear({0, 0, 0});
                            ref.drawBand(0, split);
                            ref.drawBand(split, 128);
                            bn.drawBand(0, split);
                            bn.drawBand(split, 128);
                            assert(fb == fb2 && z == z2 &&
                                   ref.stats.fragments == bn.stats.fragments);
                            ++cases;
                        }
                    }
    // profiled binned path must match the plain one and count every fragment
    {
        U u{1.f, 4.f, .2f};
        p.cullBack = true;
        bn.bindPipeline(p);
        bn.bindUniforms(&u);
        bn.preparePositionRange(first.data(), pp.data(), 0, cnt);
        const size_t nt = ni / 3;
        size_t na = bn.binTriangles(0, nt / 2, la.data()),
               nb = bn.binTriangles(nt / 2, nt, lb.data());
        bn.bindTriangleBins(la.data(), na, lb.data(), nb);
        bn.profiling = false;
        bn.clear({0, 0, 0});
        bn.drawBand(0, 128);
        auto c0 = fb2;
        auto z0 = z2;
        auto n0 = bn.stats.fragments;
        bn.profiling = true;
        na = bn.binTriangles(0, nt / 2, la.data());
        nb = bn.binTriangles(nt / 2, nt, lb.data());
        bn.bindTriangleBins(la.data(), na, lb.data(), nb);
        bn.clear({0, 0, 0});
        bn.drawBand(0, 128);
        bn.profiling = false;
        assert(c0 == fb2 && z0 == z2 && n0 == bn.stats.fragments && bn.profile.calls[Shade] == n0);
    }
    printf(
        "PASS triangle bins: %u renders identical to the unbinned position path (%zu survivors, %zu need clipping, cull on/off, bands, odd splits)\n",
        cases, total, partial);
}
