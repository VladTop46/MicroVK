#include "sampler.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace mvk;
static bool near(float a, float b) {
    return std::fabs(a - b) < .00001f;
}
int main() {
    uint16_t base[] = {0xf800, 0x07e0, 0x001f, 0xffff};
    uint8_t alpha[] = {0, 255, 128, 64};
    uint16_t mip[1];
    uint8_t ma[1];
    MipLevel ls[2];
    assert(mipLevelCount(2, 2) == 2 && mipStoragePixels(2, 2) == 1);
    assert(!buildMipChain({base, 2, 2}, alpha, ls, 2, mip, 0, ma, 1));
    assert(buildMipChain({base, 2, 2}, alpha, ls, 2, mip, 1, ma, 1));
    assert(ma[0] == 112);
    TextureView t{ls, 2};
    assert(t.valid());
    SamplerState s;
    assert(near(t.sample({.25f, .25f}, s).r, 1));
    assert(near(t.sample({-.25f, .25f}, s).g, 1));
    s.u = AddressMode::ClampToEdge;
    assert(near(t.sample({-.25f, .25f}, s).r, 1));
    assert(near(t.sample({1.f, .25f}, s).g, 1));
    s.u = AddressMode::MirroredRepeat;
    assert(near(t.sample({-.25f, .25f}, s).r, 1));
    assert(near(t.sample({1.25f, .25f}, s).g, 1));
    assert(near(t.sample({1.75f, .25f}, s).r, 1));
    s.u = AddressMode::ClampToBorder;
    s.border = {.2f, .3f, .4f, .5f};
    assert(near(t.sample({-.25f, .25f}, s).a, .5f));
    s.magFilter = Filter::Linear;
    assert(near(t.sample({0, .25f}, s).r, .6f));
    assert(near(t.sample({0, .25f}, s).a, .25f));
    s.u = s.v = AddressMode::Repeat;
    auto c = t.sample({.5f, .5f}, s);
    assert(near(c.r, .5f) && near(c.g, .5f) && near(c.b, .5f) && near(c.a, 447.f / 1020.f));
    s.mipmap = MipmapMode::Nearest;
    s.magFilter = Filter::Nearest;
    c = t.sample({.25f, .25f}, s, 1);
    assert(near(c.a, 112.f / 255.f));
    assert(near(t.sampleGrad({.25f, .25f}, s, {1, 0}, {0, 1}).a, c.a));
    s.mipmap = MipmapMode::Linear;
    assert(near(t.sample({.25f, .25f}, s, .5f).a, c.a * .5f));
    s.lodBias = 1;
    assert(near(t.sample({.25f, .25f}, s).a, c.a));
    s.maxLod = 0;
    assert(near(t.sample({.25f, .25f}, s).a, 0));
    uint16_t odd[15]{};
    uint16_t storage[9]{};
    MipLevel ol[4];
    assert(mipLevelCount(5, 3) == 4 && mipStoragePixels(5, 3) == 9);
    assert(buildMipChain({odd, 5, 3}, nullptr, ol, 4, storage, 9));
    assert((TextureView{ol, 4}).valid());
    assert(ol[1].color.width == 3 && ol[1].color.height == 2);
    assert(ol[3].color.width == 1 && ol[3].color.height == 1);
    uint16_t one = 0xffff;
    MipLevel single;
    assert(buildMipChain({&one, 1, 1}, nullptr, &single, 1, nullptr, 0));
    assert((TextureView{&single, 1}).valid());
    printf("Sampler: address, border, filtering, alpha, mip, LOD, gradient, NPOT passed\n");
}
