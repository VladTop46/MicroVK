#include "hybrid.hpp"
#include <cassert>
#include <vector>
#include <cstdio>
using namespace mvk;
using namespace mvk::rt;
int main() {
    const int W = 80, H = 64;
    HybridCamera cam{};
    cam.origin = {0, 0, 0};
    cam.right = {.025f, 0, 0};
    cam.up = {0, .025f, 0};
    cam.forward = {0, 0, 1};
    cam.width = W;
    cam.height = H;
    Vertex vv[] = {{{-.8f, -.8f, 2, 1}, {.2f, .3f, .4f}, {0, 0}, {0, 0, 1}},
                   {{.8f, -.8f, 2, 1}, {1, 0, 0}, {1, 0}, {0, 0, 1}},
                   {{.8f, .8f, 2, 1}, {0, 1, 0}, {1, 1}, {0, 0, 1}},
                   {{-.8f, .8f, 2, 1}, {0, 0, 1}, {0, 1}, {0, 0, 1}},
                   {{0, 0, .03f, 1}, {1, 1, 1}, {.5f, .5f}, {0, 0, 1}}};
    uint16_t ix[] = {0, 1, 2, 0, 2, 3, 3, 2, 4};
    VertexBuffer vb{vv, 5};
    IndexBuffer ib{ix, 9};
    Vertex expanded[9];
    uint16_t eix[9];
    VisibilityPrimitive pr[3];
    size_t count = 0;
    assert(appendVisibilityMesh(vb, ib, Affine{}, 0, expanded, eix, pr, 3, count));
    // Compare expanded reference with indexed primitive attributes for clipped and unclipped cases.
    uint16_t first[5], map[9];
    Projected proj[5];
    TriBin a[1], b[2];
    IndexedPassCache cache;
    cache.count = Device::buildPositionRemap(vv, 5, ix, 9, first, map);
    assert(cache.count == 5);
    cache.first = first;
    cache.map = map;
    cache.projected = proj;
    cache.bins[0] = a;
    cache.bins[1] = b;
    std::vector<uint16_t> ref(W * H), out(W * H);
    std::vector<uint32_t> rb(W * H), ob(W * H);
    std::vector<float> rz(W * H), oz(W * H);
    unsigned checks = 0;
    for (int fixed = 0; fixed < 2; fixed++)
        for (int turn = 0; turn < 6; turn++)
            for (int band : {1, 25, 63}) {
                cam.origin.x = (turn - 2) * .24f;
                std::fill(ref.begin(), ref.end(), 0);
                std::fill(rb.begin(), rb.end(), 0);
                std::fill(rz.begin(), rz.end(), 1.f);
                auto ru = visibilityUniforms(cam, rb.data());
                Device rd(W, H, ref.data(), rz.data());
                Pipeline rp(visibilityVS, visibilityDummy);
                rp.attributes = AttrColor;
                rp.fragment565 = visibilityFS;
                rd.optimized = true;
                rd.fixedEdges = fixed;
                rd.bindPipeline(rp);
                rd.bindUniforms(&ru);
                rd.bindVertexBuffer({expanded, 9});
                rd.bindIndexBuffer({eix, 9});
                rd.drawBand(0, band);
                rd.drawBand(band, H);
                for (int path = 0; path < 3; path++) {
                    std::fill(out.begin(), out.end(), 0);
                    std::fill(ob.begin(), ob.end(), 0);
                    std::fill(oz.begin(), oz.end(), 1.f);
                    auto u = visibilityUniforms(cam, ob.data());
                    Device d(W, H, out.data(), oz.data());
                    bindVisibilityPass(d, vb, ib, u, fixed, 5);
                    if (path) {
                        cache.prepare(d, 0, 2);
                        cache.prepare(d, 2, cache.count);
                        if (path == 2) {
                            cache.classify(d, 0, 1, 0);
                            cache.classify(d, 1, 3, 1);
                        }
                        cache.bindDraw(d, path == 2);
                    }
                    d.drawBand(0, band);
                    d.drawBand(band, H);
                    for (size_t i = 0; i < ref.size(); i++) {
                        assert(out[i] == (ref[i] ? ref[i] + 5 : 0));
                        assert(oz[i] == rz[i]);
                        if (ref[i])
                            assert(ob[i] == rb[i]);
                    }
                    ++checks;
                }
            }
    // Direct textured pipeline shares ordinary Device's fused nearest loop.
    uint16_t texels[4] = {0xf800, 0x07e0, 0x001f, 0xffff};
    Texture texture{texels, 2, 2};
    auto u = visibilityUniforms(cam, nullptr);
    u.texture = &texture;
    u.material = 0;
    u.flip = true;
    std::fill(out.begin(), out.end(), 0);
    std::fill(oz.begin(), oz.end(), 1.f);
    Device d(W, H, out.data(), oz.data());
    bindDirectUnlitPass(d, vb, ib, u, true);
    cache.prepare(d, 0, cache.count);
    cache.classify(d, 0, 1, 0);
    cache.classify(d, 1, 3, 1);
    cache.bindDraw(d, true);
    d.drawIndexed();
    std::fill(ref.begin(), ref.end(), 0);
    std::fill(rz.begin(), rz.end(), 1.f);
    Device r(W, H, ref.data(), rz.data());
    Pipeline p(visibilityVS, directUnlitFS);
    p.attributes = AttrUV;
    r.optimized = true;
    r.bindPipeline(p);
    r.bindUniforms(&u);
    r.bindVertexBuffer(vb);
    r.bindIndexBuffer(ib);
    r.drawIndexed();
    assert(out == ref && oz == rz);
    // No raygen call is needed when a cached background is supplied.
    std::vector<uint16_t> sky(W * H, 0x1234);
    RayPipeline noCallbacks;
    shadeRasterBackground(noCallbacks, {W, H, out.data(), oz.data()}, 0, H, sky.data());
    for (size_t i = 0; i < out.size(); i++)
        assert(out[i] == (oz[i] >= 1 ? 0x1234 : ref[i]));
    printf(
        "Indexed visibility PASS: %u exact indexed/expanded comparisons (clipping, depth, IDs, barycentrics, split, fixed/float); direct fused texture and cached background\n",
        checks);
}
