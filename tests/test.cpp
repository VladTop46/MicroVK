#include "microvk.hpp"
#include <cassert>
#include <cstdio>
using namespace mvk;
Varying vs(const Vertex &v, const void *) {
    return {v.position, v.color};
}
Color fs(const Fragment &f, const void *) {
    return f.color;
}
int main() {
    uint16_t fb[64 * 64];
    float z[64 * 64];
    Device d(64, 64, fb, z);
    d.clear({0, 0, 0});
    d.bindPipeline({vs, fs});
    Vertex v[] = {
        {{-1, -1, .3, 1}, {1, 0, 0}}, {{1, -1, .3, 1}, {1, 0, 0}}, {{0, 1, .3, 1}, {1, 0, 0}}};
    uint16_t i[] = {0, 1, 2};
    d.bindVertexBuffer({v, 3});
    d.bindIndexBuffer({i, 3});
    d.drawIndexed();
    assert(d.stats.fragments == 2048);
    assert(fb[32 * 64 + 32] == 0xf800);
    for (auto &a : v) {
        a.position.z = .8;
        a.color = {0, 1, 0};
    }
    d.drawIndexed();
    assert(fb[32 * 64 + 32] == 0xf800);
    for (auto &a : v)
        a.position.z = .1;
    d.drawIndexed();
    assert(fb[32 * 64 + 32] == 0x07e0);
    d.clear({0, 0, 0});
    v[0].position.x = -3;
    d.drawIndexed();
    assert(d.stats.triangles == 2);
    assert(d.stats.fragments > 0);
    d.clear({0, 0, 0});
    for (auto &a : v)
        a.position.z = -1;
    d.drawIndexed();
    assert(d.stats.fragments == 0);
    uint16_t pixels[] = {0xf800, 0x07e0, 0x001f, 0xffff};
    Texture tex{pixels, 2, 2};
    assert(Device::pack(tex.sample({.25f, .25f})) == 0xf800);
    assert(Device::pack(tex.sample({-.75f, 1.25f})) == 0xf800);
    auto mid = tex.sample({.5f, .5f}, true);
    assert(std::abs(mid.r - .5f) < .001f && std::abs(mid.g - .5f) < .001f &&
           std::abs(mid.b - .5f) < .001f);
    d.clear({0, 0, 0});
    v[0].position = {-1, -1, .3, 1};
    v[1].position = {1, -1, .3, 1};
    v[2].position = {0, 1, .3, 1};
    d.drawBand(0, 64);
    uint16_t ref[4096];
    for (int k = 0; k < 4096; k++)
        ref[k] = fb[k];
    d.clear({0, 0, 0});
    d.drawBand(0, 32);
    d.drawBand(32, 64);
    for (int k = 0; k < 4096; k++)
        assert(ref[k] == fb[k]);
    assert(d.stats.fragments == 2048);
    puts("PASS: band rendering, coverage, depth, clipping, RGB565, texture repeat and bilinear");
}
