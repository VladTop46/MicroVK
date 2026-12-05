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
static bool gFlip = false;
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
    return tetoTexture.sampleNearest565({f.uv.x, gFlip ? 1.f - f.uv.y : f.uv.y});
}
int main() {
    const size_t nv = sizeof(tetoVertices) / sizeof(*tetoVertices),
                 ni = sizeof(tetoIndices) / sizeof(*tetoIndices);
    std::vector<uint16_t> first(nv), map(ni);
    size_t cnt =
        Device::buildPositionRemap(tetoVertices, nv, tetoIndices, ni, first.data(), map.data());
    std::vector<Vec2> uv(nv);
    for (size_t i = 0; i < nv; i++)
        uv[i] = tetoVertices[i].uv;
    std::vector<uint16_t> fa(160 * 128), fb(fa.size()), fc(fa.size());
    std::vector<float> za(fa.size()), zb(fa.size()), zc(fa.size());
    Device ref(160, 128, fa.data(), za.data()), fused(160, 128, fb.data(), zb.data()),
        aff(160, 128, fc.data(), zc.data());
    std::vector<Varying> v(nv);
    std::vector<Projected> pr(nv), pp(cnt);
    Pipeline pRef(vs, fs);
    pRef.attributes = AttrUV;
    pRef.fragment565 = raw;
    pRef.positionVertex = vsPos;
    Pipeline pFused = pRef;
    pFused.texture565 = &tetoTexture;
    unsigned cases = 0;
    uint64_t diff = 0, total = 0, affFrag = 0, exactFrag = 0;
    for (bool flip : {false, true})
        for (bool cull : {false, true})
            for (float ang = 0; ang < 6.3f; ang += .53f)
                for (float zoom : {3.f, 4.f, 7.f})
                    for (float pitch : {0.f, .5f, -.9f}) {
                        gFlip = flip;
                        pRef.cullBack = pFused.cullBack = cull;
                        pFused.textureFlipV = flip;
                        U u{ang, zoom, pitch};
                        ref.bindPipeline(pRef);
                        fused.bindPipeline(pFused);
                        aff.bindPipeline(pFused);
                        for (auto d : {&ref, &fused, &aff}) {
                            d->bindVertexBuffer({tetoVertices, nv});
                            d->bindIndexBuffer({tetoIndices, ni});
                            d->bindUniforms(&u);
                            d->optimized = true;
                        }
                        aff.affineUV = true;
                        ref.prepareVertices(v.data());
                        ref.bindPrepared(v.data());
                        ref.prepareProjectionRange(v.data(), pr.data(), 0, nv);
                        ref.bindProjection(pr.data());
                        for (auto d : {&fused, &aff}) {
                            d->preparePositionRange(first.data(), pp.data(), 0, cnt);
                            d->bindProjection(pp.data());
                            d->bindPositionStream(map.data());
                            d->bindUVStream(uv.data());
                        }
                        for (int split : {0, 82}) {
                            ref.clear({0, 0, 0});
                            fused.clear({0, 0, 0});
                            aff.clear({0, 0, 0});
                            ref.drawBand(0, split);
                            ref.drawBand(split, 128);
                            fused.drawBand(0, split);
                            fused.drawBand(split, 128);
                            aff.drawBand(0, split);
                            aff.drawBand(split, 128);
                            assert(fa == fb && za == zb &&
                                   ref.stats.fragments == fused.stats.fragments);
                            ++cases;
                            for (size_t i = 0; i < fa.size(); i++) {
                                diff += fa[i] != fc[i];
                            }
                            total += fa.size();
                            exactFrag += ref.stats.fragments;
                            affFrag += aff.stats.fragments;
                        }
                    }
    // profiled instantiation of the fused loop: same image, Shade counts every fused fragment
    {
        U u{1.f, 4.f, .2f};
        pFused.cullBack = true;
        pFused.textureFlipV = false;
        fused.bindPipeline(pFused);
        fused.bindUniforms(&u);
        fused.preparePositionRange(first.data(), pp.data(), 0, cnt);
        fused.profiling = false;
        fused.clear({0, 0, 0});
        fused.drawBand(0, 128);
        auto c0 = fb;
        auto z0 = zb;
        auto n0 = fused.stats.fragments;
        fused.profiling = true;
        fused.clear({0, 0, 0});
        fused.drawBand(0, 128);
        fused.profiling = false;
        assert(c0 == fb && z0 == zb && n0 == fused.stats.fragments &&
               fused.profile.calls[Shade] == n0 && fused.profile.calls[Store] == n0);
    }
    printf(
        "PASS fused UV+nearest565 loop (+UV stream): %u renders bit-identical to the raw-shader path (flip on/off, cull on/off, clipping, bands)\n",
        cases);
    printf(
        "affine UV for small triangles (ratio 1.05, approximate): %llu of %llu pixels differ (%.3f%%), fragments %llu vs %llu\n",
        (unsigned long long)diff, (unsigned long long)total, 100.0 * diff / total,
        (unsigned long long)affFrag, (unsigned long long)exactFrag);
    assert(100.0 * diff / total < 1.0);
}
