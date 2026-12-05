#include "microvk.hpp"
#include "teto.hpp"
#include <vector>
#include <cassert>
#include <cstdio>
using namespace mvk;
static Varying vs(const Vertex &v, const void *) {
    auto p = v.position;
    return {{p.x * 3.2f, (p.y - .967896f) * 4.f, p.z + 3.8f, p.z + 4.f}, v.color, v.uv, v.normal};
}
static Color fs(const Fragment &f, const void *) {
    return tetoTexture.sample(f.uv);
}
static uint16_t raw(const Fragment &f, const void *) {
    return tetoTexture.sampleNearest565(f.uv);
}
int main() {
    std::vector<uint16_t> fb(160 * 128);
    std::vector<float> z(fb.size());
    Device d(160, 128, fb.data(), z.data());
    Pipeline p(vs, fs);
    p.attributes = AttrUV;
    p.fragment565 = raw;
    d.bindPipeline(p);
    d.bindVertexBuffer({tetoVertices, sizeof(tetoVertices) / sizeof(*tetoVertices)});
    d.bindIndexBuffer({tetoIndices, sizeof(tetoIndices) / sizeof(*tetoIndices)});
    d.optimized = true;
    for (bool fixed : {false, true})
        for (int band : {0, 64}) {
            d.fixedEdges = fixed;
            d.profiling = false;
            d.clear({0, 0, 0});
            d.drawBand(band, band + 64);
            auto a = fb;
            auto b = z;
            auto n = d.stats.fragments;
            d.profiling = true;
            d.clear({0, 0, 0});
            d.drawBand(band, band + 64);
            assert(a == fb && b == z && n == d.stats.fragments);
            assert(d.profile.calls[Shade] == n && d.profile.calls[Store] == n &&
                   d.profile.calls[Coverage] > 0);
            assert(d.profile.total > 0);
        }
    puts("PASS profiling: exact color/depth, counts, both edge modes/bands");
}
