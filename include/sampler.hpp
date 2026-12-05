#pragma once
#include "microvk.hpp"
namespace mvk {
enum class AddressMode : uint8_t { Repeat, ClampToEdge, MirroredRepeat, ClampToBorder };
enum class Filter : uint8_t { Nearest, Linear };
enum class MipmapMode : uint8_t { None, Nearest, Linear };
struct SamplerState {
    AddressMode u = AddressMode::Repeat, v = AddressMode::Repeat;
    Filter minFilter = Filter::Nearest, magFilter = Filter::Nearest;
    MipmapMode mipmap = MipmapMode::None;
    float lodBias = 0.f, minLod = 0.f, maxLod = 32.f;
    RGBA border{0, 0, 0, 0};
};
// Borrowed array of levels, including level zero; optional tightly packed A8 planes.
struct MipLevel {
    Texture color;
    const uint8_t *alpha;
};
struct TextureView {
    const MipLevel *levels;
    size_t count;
    bool valid() const;
    RGBA sample(Vec2 uv, const SamplerState &state, float lod = 0.f) const;
    RGBA sampleGrad(Vec2 uv, const SamplerState &state, Vec2 dx, Vec2 dy) const;
};
// Full chain includes level zero. Odd dimensions use ceil-halving; caller owns buffers.
size_t mipLevelCount(int width, int height);
size_t mipStoragePixels(int width,
                        int height); // excludes level zero; zero on invalid/overflow or 1x1
bool buildMipChain(Texture base, const uint8_t *alpha, MipLevel *levels, size_t levelCapacity,
                   uint16_t *colorStorage, size_t colorCapacity, uint8_t *alphaStorage = nullptr,
                   size_t alphaCapacity = 0);
}
