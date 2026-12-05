#include "microvk.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace mvk;
static Varying vs(const Vertex &v, const void *) {
    return {v.position, v.color, v.uv, v.normal};
}
static Vec4 vp(const Vertex &v, const void *) {
    return v.position;
}
static Color red(const Fragment &, const void *) {
    return {1, 0, 0};
}
static RGBA discard(const Fragment &, const void *) {
    return {1, 0, 0, 0};
}
static Color sample(const Fragment &f, const void *p) {
    return static_cast<const Texture *>(p)->sample(f.uv);
}
int main() {
    constexpr int W = 32, H = 24, N = W * H, I = 12 * W + 16;
    uint16_t fb[N + 2]{}, small[66]{};
    float z[N + 2]{}, sz[66]{};
    uint8_t st[N + 2]{};
    fb[0] = fb[N + 1] = 0x1234;
    z[0] = z[N + 1] = 123;
    st[0] = st[N + 1] = 123;
    small[0] = small[65] = 0xabcd;
    sz[0] = sz[65] = 123;
    Device d(W, H, fb + 1, z + 1);
    assert(d.bindRenderTarget({W, H, fb + 1, z + 1, st + 1}));
    Vertex v[] = {{{-1, -1, .25f, 1}, {1, 0, 0}, {0, 1}},
                  {{1, -1, .25f, 1}, {1, 0, 0}, {1, 1}},
                  {{1, 1, .25f, 1}, {1, 0, 0}, {1, 0}},
                  {{-1, 1, .25f, 1}, {1, 0, 0}, {0, 0}}};
    uint16_t ix[] = {0, 1, 2, 0, 2, 3};
    d.bindVertexBuffer({v, 4});
    d.bindIndexBuffer({ix, 6});
    Pipeline p(vs, red);
    p.positionVertex = vp;
    p.attributes = AttrUV;
    uint16_t first[4], map[6];
    Projected proj[4];
    Varying prep[4];
    TriBin bins[2];
    assert(d.buildPositionRemap(v, 4, ix, 6, first, map) == 4);
    for (bool fixed : {false, true})
        for (int path = 0; path < 4; ++path) {
            d.fixedEdges = fixed;
            d.optimized = path != 0;
            auto draw = [&]() {
                d.bindPipeline(p);
                d.bindPrepared(nullptr);
                d.bindPositionStream(nullptr);
                d.bindProjection(nullptr);
                d.bindTriangleBins(nullptr, 0, nullptr, 0);
                if (path == 1) {
                    d.prepareVertices(prep);
                    d.prepareProjectionRange(prep, proj, 0, 4);
                    d.bindPrepared(prep);
                    d.bindProjection(proj);
                }
                if (path >= 2) {
                    d.preparePositionRange(first, proj, 0, 4);
                    d.bindPositionStream(map);
                    d.bindProjection(proj);
                    if (path == 3)
                        d.bindTriangleBins(bins, d.binTriangles(0, 2, bins), nullptr, 0);
                }
                d.drawBand(0, 11);
                d.drawBand(11, H);
            };
            p.state = {};
            p.fragment = red;
            p.fragmentRGBA = nullptr;
            p.depthTest = true;
            d.resetViewport();
            d.resetScissor();
            d.clear({0, 0, 0});
            assert(d.setViewport({8, 6, 16, 12, .2f, .6f}));
            draw();
            assert(d.stats.fragments == 192);
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    int i = y * W + x + 1;
                    bool in = x >= 8 && x < 24 && y >= 6 && y < 18;
                    assert(bool(fb[i]) == in);
                    assert(in ? std::abs(z[i] - .3f) < 1e-6f : z[i] == 1.f);
                }
            assert(!d.setViewport({-1, 0, 1, 1}));
            d.setScissor(10, 8, 4, 3);
            d.clear({0, 0, 0});
            draw();
            assert(d.stats.fragments == 12);
            d.resetScissor();
            d.resetViewport();
            p.state.enabled = true;
            p.state.colorWrite = false;
            p.state.depthWrite = false;
            p.state.stencil.enabled = true;
            p.state.stencil.pass = StencilOp::Replace;
            p.state.stencil.reference = 0x35;
            d.clear({0, 0, 0});
            d.setScissor(8, 6, 16, 12);
            draw();
            assert(st[I + 1] == 0x35 && st[1] == 0 && fb[I + 1] == 0 && z[I + 1] == 1.f);
            d.resetScissor();
            p.state.colorWrite = true;
            p.state.depthWrite = true;
            p.state.stencil.compare = CompareOp::Equal;
            p.state.stencil.pass = StencilOp::Keep;
            d.stats = {};
            draw();
            assert(d.stats.fragments == 192 && fb[I + 1] == 0xf800 && fb[1] == 0);
            p.state.stencil.compare = CompareOp::Never;
            p.state.stencil.fail = StencilOp::Invert;
            p.state.stencil.writeMask = 0x0f;
            d.clearStencil(0xa5);
            draw();
            assert(st[I + 1] == 0xaa);
            p.state.stencil.compare = CompareOp::Always;
            p.state.stencil.depthFail = StencilOp::IncrementWrap;
            p.state.stencil.writeMask = 255;
            d.clearDepth(0);
            d.clearStencil(255);
            draw();
            assert(st[I + 1] == 0);
            p.state.alphaTest = true;
            p.fragmentRGBA = discard;
            p.state.stencil.pass = StencilOp::Replace;
            d.clearStencil(7);
            draw();
            assert(st[I + 1] == 7);
            p.state.alphaTest = false;
            p.fragmentRGBA = nullptr;
            p.state.depthWrite = false;
            p.depthTest = false;
            p.state.stencil.reference = 42;
            p.state.colorWrite = false;
            struct Case {
                StencilOp op;
                uint8_t in, out;
            };
            for (auto c :
                 {Case{StencilOp::Keep, 11, 11}, Case{StencilOp::Zero, 11, 0},
                  Case{StencilOp::Replace, 11, 42}, Case{StencilOp::IncrementClamp, 255, 255},
                  Case{StencilOp::DecrementClamp, 0, 0}, Case{StencilOp::IncrementWrap, 255, 0},
                  Case{StencilOp::DecrementWrap, 0, 255}, Case{StencilOp::Invert, 0x55, 0xaa}}) {
                p.state.stencil.pass = c.op;
                d.clearStencil(c.in);
                draw();
                assert(st[I + 1] == c.out);
            }
        }
    p.state = {};
    p.depthTest = true;
    p.fragment = red;
    assert(d.bindRenderTarget({8, 8, small + 1, sz + 1}));
    d.bindPipeline(p);
    d.clear({0, 0, 0});
    d.drawIndexed();
    assert(small[33] == 0xf800 && sz[33] < .26f);
    assert(!d.bindRenderTarget({0, 8, small + 1, sz + 1}));
    assert(d.renderTarget().width == 8);
    Texture tex{small + 1, 8, 8};
    assert(d.bindRenderTarget({W, H, fb + 1, z + 1, st + 1}));
    d.clear({0, 0, 0});
    p.fragment = sample;
    d.bindPipeline(p);
    d.bindUniforms(&tex);
    d.drawIndexed();
    assert(fb[I + 1] == 0xf800);
    assert(fb[0] == 0x1234 && fb[N + 1] == 0x1234 && z[0] == 123 && z[N + 1] == 123 &&
           st[0] == 123 && st[N + 1] == 123 && small[0] == 0xabcd && small[65] == 0xabcd &&
           sz[0] == 123 && sz[65] == 123);
    puts(
        "PASS targets: viewport/depth range, scissor, stencil ops/masks/alpha discard, two-pass texture, guards; fixed/float and four paths");
}
