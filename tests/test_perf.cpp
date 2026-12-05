#include "microvk.hpp"
#include "teto.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
#include <cmath>
using namespace mvk;
static unsigned calls;
static Varying vs(const Vertex &v, const void *) {
    ++calls;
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
    constexpr int W = 160, H = 128;
    std::vector<uint16_t> a(W * H), b(W * H);
    std::vector<float> za(W * H), zb(W * H);
    Device old(W, H, a.data(), za.data()), fast(W, H, b.data(), zb.data());
    Pipeline p(vs, fs);
    p.attributes = AttrUV;
    p.fragment565 = raw;
    const size_t nv = sizeof(tetoVertices) / sizeof(*tetoVertices),
                 ni = sizeof(tetoIndices) / sizeof(*tetoIndices);
    std::vector<Varying> cache(nv);
    for (auto d : {&old, &fast}) {
        d->bindPipeline(p);
        d->bindVertexBuffer({tetoVertices, nv});
        d->bindIndexBuffer({tetoIndices, ni});
    }
    for (bool fixed : {false, true}) {
        old.fixedEdges = fast.fixedEdges = fixed;
        old.clear({0, 0, 0});
        fast.clear({0, 0, 0});
        calls = 0;
        old.drawBand(0, H / 2);
        old.drawBand(H / 2, H);
        unsigned baseline = calls;
        calls = 0;
        fast.optimized = true;
        fast.prepareVertices(cache.data());
        fast.bindPrepared(cache.data());
        fast.drawBand(0, H / 2);
        fast.drawBand(H / 2, H);
        assert(a == b);
        assert(za == zb);
        assert(old.stats.fragments == fast.stats.fragments);
        assert(calls == nv);
        printf("PASS %s: identical color/depth, %u -> %u VS calls (two bands)\n",
               fixed ? "fixed" : "float", baseline, calls);
    }
    for (unsigned x = 0; x < 65536; x++) {
        uint16_t p = x;
        Texture t{&p, 1, 1};
        assert(t.sampleNearest565({-.25f, 1.25f}) == Device::pack(t.sample({-.25f, 1.25f})));
    }
    puts("PASS all RGB565 values");
}
