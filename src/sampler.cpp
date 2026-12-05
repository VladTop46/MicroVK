#include "sampler.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
namespace mvk {
namespace {
int half(int n) {
    return n / 2 + n % 2;
}
bool dims(int w, int h) {
    return w > 0 && h > 0 && size_t(w) <= size_t(INT32_MAX) / size_t(h);
}
bool address(int64_t i, int n, AddressMode m, int &out) {
    if (m == AddressMode::ClampToBorder && (i < 0 || i >= n))
        return false;
    if (m == AddressMode::ClampToEdge || m == AddressMode::ClampToBorder) {
        out = int(std::max<int64_t>(0, std::min<int64_t>(n - 1, i)));
        return true;
    }
    const int64_t period = m == AddressMode::MirroredRepeat ? int64_t(n) * 2 : n;
    i %= period;
    if (i < 0)
        i += period;
    if (i >= n)
        i = period - 1 - i;
    out = int(i);
    return true;
}
// Reduce large finite coordinates before conversion to integral texel coordinates.
double coordinate(float u, AddressMode m) {
    double x = u;
    if (m == AddressMode::Repeat || m == AddressMode::MirroredRepeat) {
        double p = m == AddressMode::Repeat ? 1. : 2.;
        x = std::fmod(x, p);
        if (x < 0)
            x += p;
    } else
        x = std::max(-1., std::min(2., x));
    return x;
}
RGBA mix(RGBA a, RGBA b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t,
            a.a + (b.a - a.a) * t};
}
RGBA texel(const MipLevel &l, int64_t x, int64_t y, const SamplerState &s) {
    int ix, iy;
    if (!address(x, l.color.width, s.u, ix) || !address(y, l.color.height, s.v, iy))
        return s.border;
    size_t i = size_t(iy) * l.color.width + ix;
    uint16_t p = l.color.pixels[i];
    return {float(p >> 11) / 31.f, float((p >> 5) & 63) / 63.f, float(p & 31) / 31.f,
            l.alpha ? float(l.alpha[i]) / 255.f : 1.f};
}
RGBA level(const MipLevel &l, Vec2 uv, const SamplerState &s, Filter f) {
    double x = coordinate(uv.x, s.u) * l.color.width, y = coordinate(uv.y, s.v) * l.color.height;
    if (f == Filter::Nearest)
        return texel(l, int64_t(std::floor(x)), int64_t(std::floor(y)), s);
    x -= .5;
    y -= .5;
    int64_t ix = int64_t(std::floor(x)), iy = int64_t(std::floor(y));
    float fx = float(x - ix), fy = float(y - iy);
    return mix(mix(texel(l, ix, iy, s), texel(l, ix + 1, iy, s), fx),
               mix(texel(l, ix, iy + 1, s), texel(l, ix + 1, iy + 1, s), fx), fy);
}
}
size_t mipLevelCount(int w, int h) {
    if (!dims(w, h))
        return 0;
    size_t n = 1;
    while (w > 1 || h > 1) {
        w = half(w);
        h = half(h);
        ++n;
    }
    return n;
}
size_t mipStoragePixels(int w, int h) {
    if (!dims(w, h))
        return 0;
    size_t n = 0;
    while (w > 1 || h > 1) {
        w = half(w);
        h = half(h);
        size_t k = size_t(w) * h;
        if (k > SIZE_MAX - n)
            return 0;
        n += k;
    }
    return n;
}
bool TextureView::valid() const {
    if (!levels || !count || count > 32)
        return false;
    for (size_t i = 0; i < count; ++i) {
        auto &t = levels[i].color;
        if (!t.pixels || !dims(t.width, t.height))
            return false;
        if (i && (t.width != half(levels[i - 1].color.width) ||
                  t.height != half(levels[i - 1].color.height) ||
                  (levels[i - 1].color.width == 1 && levels[i - 1].color.height == 1)))
            return false;
    }
    return true;
}
RGBA TextureView::sample(Vec2 uv, const SamplerState &s, float lod) const {
    // Validate once when binding/building; per sample checks only accessed levels.
    if (!levels || !count || count > 32 || !std::isfinite(uv.x) || !std::isfinite(uv.y) ||
        !std::isfinite(lod) || !std::isfinite(s.lodBias) || !std::isfinite(s.minLod) ||
        !std::isfinite(s.maxLod) || s.minLod > s.maxLod)
        return {1, 0, 1, 1};
    float lambda = std::max(s.minLod, std::min(s.maxLod, lod + s.lodBias));
    Filter f = lambda <= 0 ? s.magFilter : s.minFilter;
    float m = std::max(0.f, std::min(float(count - 1), lambda));
    size_t a = s.mipmap == MipmapMode::None      ? 0
               : s.mipmap == MipmapMode::Nearest ? size_t(m + .5f)
                                                 : size_t(m);
    size_t b = std::min(a + 1, count - 1);
    auto ok = [](const MipLevel &l) {
        return l.color.pixels && dims(l.color.width, l.color.height);
    };
    if (!ok(levels[a]))
        return {1, 0, 1, 1};
    RGBA c = level(levels[a], uv, s, f);
    if (s.mipmap == MipmapMode::Linear && a != b && m > float(a)) {
        if (!ok(levels[b]))
            return {1, 0, 1, 1};
        return mix(c, level(levels[b], uv, s, f), m - float(a));
    }
    return c;
}
RGBA TextureView::sampleGrad(Vec2 uv, const SamplerState &s, Vec2 dx, Vec2 dy) const {
    if (!levels || !count || !dims(levels[0].color.width, levels[0].color.height))
        return {1, 0, 1, 1};
    float w = levels[0].color.width, h = levels[0].color.height;
    float r = std::max(std::hypot(dx.x * w, dx.y * h), std::hypot(dy.x * w, dy.y * h));
    if (!std::isfinite(r))
        return {1, 0, 1, 1};
    return sample(uv, s, r > 0 ? std::log2(r) : -32.f);
}
bool buildMipChain(Texture base, const uint8_t *alpha, MipLevel *ls, size_t cap, uint16_t *cs,
                   size_t cc, uint8_t *as, size_t ac) {
    size_t n = mipLevelCount(base.width, base.height),
           need = mipStoragePixels(base.width, base.height);
    if (!base.pixels || !ls || !n || cap < n ||
        (n > 1 && (!need || !cs || cc < need || (alpha && (!as || ac < need)))))
        return false;
    ls[0] = {base, alpha};
    size_t off = 0;
    for (size_t l = 1; l < n; ++l) {
        const auto &prev = ls[l - 1];
        int w = half(prev.color.width), h = half(prev.color.height);
        ls[l] = {{cs + off, w, h}, alpha ? as + off : nullptr};
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                unsigned r = 0, g = 0, b = 0, a = 0, k = 0;
                for (int j = 0; j < 2 && 2 * y + j < prev.color.height; ++j)
                    for (int i = 0; i < 2 && 2 * x + i < prev.color.width; ++i) {
                        size_t p = size_t(2 * y + j) * prev.color.width + 2 * x + i;
                        uint16_t c = prev.color.pixels[p];
                        r += c >> 11;
                        g += (c >> 5) & 63;
                        b += c & 31;
                        if (alpha)
                            a += prev.alpha[p];
                        ++k;
                    }
                size_t p = off + size_t(y) * w + x;
                cs[p] =
                    uint16_t(((r + k / 2) / k) << 11 | ((g + k / 2) / k) << 5 | ((b + k / 2) / k));
                if (alpha)
                    as[p] = uint8_t((a + k / 2) / k);
            }
        off += size_t(w) * h;
    }
    return true;
}
}
