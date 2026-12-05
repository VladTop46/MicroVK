#include "microvk.hpp"
#include "simd.hpp"
#include "teto.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
#include <cmath>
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
    assert(extraSIMDTest());
    constexpr int W = 160, H = 128;
    std::vector<uint16_t> a(W * H), b(W * H);
    std::vector<float> za(W * H), zb(W * H);
    Device d(W, H, b.data(), zb.data());
    Pipeline p(vs, fs);
    p.attributes = AttrUV;
    p.fragment565 = raw;
    d.bindPipeline(p);
    d.bindVertexBuffer({tetoVertices, sizeof(tetoVertices) / sizeof(*tetoVertices)});
    d.bindIndexBuffer({tetoIndices, sizeof(tetoIndices) / sizeof(*tetoIndices)});
    d.optimized = true;
    d.fixedEdges = true;
    auto draw = [&]() {
        d.clear({0, 0, 0});
        d.drawBand(0, H / 2);
        d.drawBand(H / 2, H);
    };
    draw();
    a = b;
    za = zb;
    auto count = d.stats.fragments;
    edgeSIMD = true;
    draw();
    assert(a == b && za == zb && count == d.stats.fragments);
    puts("PASS edge batch: exact color/depth (host scalar emulation)");
    incrementalUV = true;
    draw();
    unsigned diff = 0;
    float maxz = 0;
    for (size_t i = 0; i < a.size(); i++) {
        diff += a[i] != b[i];
        maxz = std::max(maxz, std::fabs(za[i] - zb[i]));
    }
    printf(
        "Incremental UV: %u differing RGB565 pixels / %zu, max depth delta %.9g, fragments %u -> %u\n",
        diff, a.size(), maxz, count, d.stats.fragments);
    assert(maxz < 1e-4f);
}
