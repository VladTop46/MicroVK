#include "microvk.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace mvk;
static Varying vs(const Vertex &v, const void *) {
    return {v.position, v.color, v.uv, v.normal};
}
static Vec4 vp(const Vertex &v, const void *) {
    return v.position;
}
static Color fs(const Fragment &, const void *) {
    return {1, 0, 0};
}
static RGBA rgba(const Fragment &, const void *u) {
    return *static_cast<const RGBA *>(u);
}
int main() {
    constexpr int W = 32, H = 32, I = 16 * W + 16;
    uint16_t fb[W * H];
    float z[W * H];
    Device d(W, H, fb, z);
    Vertex v[] = {{{-1, -1, .25f, 1}, {1, 0, 0}},
                  {{0, 1, .25f, 1}, {1, 0, 0}},
                  {{1, -1, .25f, 1}, {1, 0, 0}}};
    uint16_t ix[] = {0, 1, 2};
    d.bindVertexBuffer({v, 3});
    d.bindIndexBuffer({ix, 3});
    Pipeline p(vs, fs);
    p.positionVertex = vp;
    p.attributes = AttrColor;
    uint16_t first[3], map[3];
    Projected proj[3];
    TriBin bins[1];
    assert(d.buildPositionRemap(v, 3, ix, 3, first, map) == 3);
    for (bool fixed : {false, true})
        for (int path = 0; path < 3; ++path) {
            d.fixedEdges = fixed;
            d.optimized = path != 0;
            d.bindPositionStream(path ? map : nullptr);
            d.bindProjection(path ? proj : nullptr);
            auto draw = [&]() {
                d.bindPipeline(p);
                if (path) {
                    d.preparePositionRange(first, proj, 0, 3);
                    if (path == 2)
                        d.bindTriangleBins(bins, d.binTriangles(0, 1, bins), nullptr, 0);
                    else
                        d.bindTriangleBins(nullptr, 0, nullptr, 0);
                }
                d.drawBand(0, H);
            };
            p.state = {};
            p.fragment = fs;
            p.fragmentRGBA = nullptr;
            p.depthTest = true;
            p.frontFace = FrontFace::CW;
            p.cullMode = CullMode::Back;
            d.clear({0, 0, 0});
            draw();
            assert(fb[I] == 0xf800);
            p.frontFace = FrontFace::CCW;
            d.clear({0, 0, 0});
            draw();
            assert(fb[I] == 0);
            p.cullMode = CullMode::Front;
            draw();
            assert(fb[I] == 0xf800);
            p.cullMode = CullMode::FrontAndBack;
            d.clear({0, 0, 0});
            draw();
            assert(!d.stats.fragments);
            p.cullMode = CullMode::None;
            p.state.enabled = true;
            p.fragment = nullptr;
            p.fragmentRGBA = rgba;
            p.state.blend = BlendMode::Alpha;
            p.state.depthWrite = false;
            RGBA out{1, 0, 0, .5f};
            d.bindUniforms(&out);
            d.clear({0, 0, 1});
            draw();
            assert(fb[I] == Device::pack({.5f, 0, .5f}) && z[I] == 1.f);
            p.state.blend = BlendMode::Additive;
            d.clear({0, 0, 1});
            draw();
            assert(fb[I] == Device::pack({.5f, 0, 1}));
            p.state.alphaTest = true;
            p.state.alphaRef = .75f;
            p.state.depthWrite = true;
            d.clear({0, 0, 1});
            draw();
            assert(fb[I] == 0x001f && z[I] == 1.f && !d.stats.fragments);
            p.state.alphaRef = .25f;
            p.state.blend = BlendMode::Opaque;
            draw();
            assert(fb[I] == 0xf800 && z[I] < .26f);
            p.state.alphaTest = false;
            p.state.colorWrite = false;
            p.fragmentRGBA = nullptr;
            d.clear({0, 1, 0});
            draw();
            assert(fb[I] == 0x07e0 && z[I] < .26f);
            p.state.colorWrite = true;
            p.fragment = fs;
            p.state.depthCompare = CompareOp::Greater;
            d.clear({0, 0, 0});
            d.clearDepth(0);
            draw();
            assert(fb[I] == 0xf800 && z[I] > .24f);
            p.state.depthCompare = CompareOp::Never;
            d.clear({0, 0, 0});
            draw();
            assert(!d.stats.fragments);
            p.state.depthCompare = CompareOp::Always;
            d.clear({0, 0, 0});
            d.setScissor(14, 14, 4, 4);
            draw();
            assert(d.stats.fragments == 16);
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++)
                    assert(bool(fb[y * W + x]) == (x >= 14 && x < 18 && y >= 14 && y < 18));
            d.resetScissor();
            d.clear({0, 0, 0});
            draw();
            auto ref = std::vector<uint16_t>(fb, fb + W * H);
            auto dep = std::vector<float>(z, z + W * H);
            d.clear({0, 0, 0});
            d.profiling = true;
            draw();
            d.profiling = false;
            assert(ref == std::vector<uint16_t>(fb, fb + W * H) &&
                   dep == std::vector<float>(z, z + W * H));
        }
    const uint16_t rgb[] = {0xf800, 0x07e0, 0x001f, 0xffff};
    const uint8_t alpha[] = {0, 255, 255, 0};
    AlphaTexture at{{rgb, 2, 2}, alpha};
    auto a = at.sample({.25f, .25f});
    assert(a.r == 1 && a.a == 0);
    a = at.sample({-.25f, .25f});
    assert(a.g == 1 && a.a == 1);
    a = at.sample({.5f, .5f}, true);
    assert(a.a > .499f && a.a < .501f);
    at.alpha = nullptr;
    assert(at.sample({.5f, .5f}, true).a == 1);
    puts(
        "PASS pipeline: culling, RGBA, alpha reject, blending, independent depth writes, depth-only, scissor, profile; legacy/position/binned, fixed/float");
}
