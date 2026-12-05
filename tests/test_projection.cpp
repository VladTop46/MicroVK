#include "microvk.hpp"
#include "teto.hpp"
#include <vector>
#include <cassert>
#include <cstdio>
using namespace mvk;
struct U {
    float a, zoom;
};
static Varying vs(const Vertex &v, const void *ptr) {
    auto u = *static_cast<const U *>(ptr);
    auto p = v.position;
    float x = p.x * cosf(u.a) - p.z * sinf(u.a), z = p.x * sinf(u.a) + p.z * cosf(u.a);
    return {
        {x * u.zoom * .8f, (p.y - .967896f) * u.zoom, z + 3.8f, z + 4.f}, v.color, v.uv, v.normal};
}
static Color fs(const Fragment &f, const void *) {
    return tetoTexture.sample(f.uv);
}
int main() {
    std::vector<uint16_t> fb(160 * 128);
    std::vector<float> z(fb.size());
    Device d(160, 128, fb.data(), z.data());
    size_t n = sizeof(tetoVertices) / sizeof(*tetoVertices);
    std::vector<Varying> v(n);
    std::vector<Projected> pr(n);
    Pipeline p(vs, fs);
    p.attributes = AttrUV;
    d.bindPipeline(p);
    d.bindVertexBuffer({tetoVertices, n});
    d.bindIndexBuffer({tetoIndices, sizeof(tetoIndices) / sizeof(*tetoIndices)});
    d.optimized = true;
    for (bool fixed : {false, true})
        for (float angle : {0.f, 1.f, 2.f})
            for (float zoom : {4.f, 10.f}) {
                U u{angle, zoom};
                d.bindUniforms(&u);
                d.fixedEdges = fixed;
                d.prepareVertices(v.data());
                d.bindPrepared(v.data());
                d.prepareProjectionRange(v.data(), pr.data(), 0, n);
                d.bindProjection(nullptr);
                d.clear({0, 0, 0});
                d.drawBand(0, 128);
                auto a = fb;
                auto b = z;
                auto count = d.stats.fragments;
                for (int split : {48, 64, 78, 96}) {
                    d.bindProjection(pr.data());
                    d.clear({0, 0, 0});
                    d.drawBand(0, split);
                    d.drawBand(split, 128);
                    assert(a == fb && b == z && count == d.stats.fragments);
                }
            }
    puts(
        "PASS projection cache and adaptive bands: exact color/depth/fragments, 48 comparisons including clipping");
}
