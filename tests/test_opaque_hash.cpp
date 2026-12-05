#include "microvk.hpp"
#include "teto.hpp"
#include <vector>
#include <cstdio>
#include <cstring>
using namespace mvk;
struct U {
    float a, zoom, pitch;
};
static Vec4 vp(const Vertex &v, const void *ptr) {
    auto u = *static_cast<const U *>(ptr);
    auto p = v.position;
    p.y -= .967896f;
    float x = p.x * cosf(u.a) - p.z * sinf(u.a), z = p.x * sinf(u.a) + p.z * cosf(u.a);
    float y = p.y * cosf(u.pitch) - z * sinf(u.pitch);
    z = p.y * sinf(u.pitch) + z * cosf(u.pitch) + 4.f;
    return {x * u.zoom * .8f, y * u.zoom, z - .1f, z};
}
static Varying vs(const Vertex &v, const void *p) {
    return {vp(v, p), v.color, v.uv, v.normal};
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
    std::vector<uint16_t> first(nv), map(ni), fb(160 * 128);
    std::vector<float> z(fb.size());
    size_t cnt =
        Device::buildPositionRemap(tetoVertices, nv, tetoIndices, ni, first.data(), map.data());
    std::vector<Projected> pp(cnt);
    std::vector<TriBin> bins(ni / 3);
    Device d(160, 128, fb.data(), z.data());
    d.bindVertexBuffer({tetoVertices, nv});
    d.bindIndexBuffer({tetoIndices, ni});
    d.bindPositionStream(map.data());
    d.bindProjection(pp.data());
    d.optimized = true;
    Pipeline p(vs, fs, true, true);
    p.attributes = AttrUV;
    p.positionVertex = vp;
    p.fragment565 = raw;
    p.texture565 = &tetoTexture;
    uint64_t hash = 1469598103934665603ull;
    auto mix = [&](const void *ptr, size_t n) {
        auto b = static_cast<const unsigned char *>(ptr);
        for (size_t k = 0; k < n; k++) {
            hash ^= b[k];
            hash *= 1099511628211ull;
        }
    };
    for (bool cull : {false, true})
        for (bool fixed : {false, true})
            for (bool bin : {false, true})
                for (float angle : {0.f, .3f, 1.3f, 2.4f, 3.8f, 5.9f})
                    for (float zoom : {3.f, 8.f}) {
                        U u{angle, zoom, .2f};
                        p.cullBack = cull;
                        d.fixedEdges = fixed;
                        d.bindPipeline(p);
                        d.bindUniforms(&u);
                        d.preparePositionRange(first.data(), pp.data(), 0, cnt);
                        if (bin)
                            d.bindTriangleBins(bins.data(), d.binTriangles(0, ni / 3, bins.data()),
                                               nullptr, 0);
                        else
                            d.bindTriangleBins(nullptr, 0, nullptr, 0);
                        d.clear({.025f, .035f, .055f});
                        d.drawBand(0, 79);
                        d.drawBand(79, 128);
                        mix(fb.data(), fb.size() * 2);
                        mix(z.data(), z.size() * 4);
                        mix(&d.stats.fragments, 4);
                    }
    printf("%016llx\n", (unsigned long long)hash);
}
