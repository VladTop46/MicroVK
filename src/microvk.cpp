#include "microvk.hpp"
#include "simd.hpp"
#include <limits>
#include "fastmath.hpp"
#include <algorithm>
#include <cstring>
#include <vector>
#ifndef __XTENSA__
#include <chrono>
#endif
namespace mvk {
uint32_t profileClock() {
#ifdef __XTENSA__
    uint32_t t;
    asm volatile("rsr.ccount %0" : "=a"(t)::"memory");
    return t;
#else
    return uint32_t(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}
struct Screen {
    float x, y, z, iw;
    Color c;
    Vec2 uv;
    Vec3 normal;
};
// Restrict [lo,hi] (pixel offsets) to those k with A+d*k >= thr; false if empty.
static inline bool spanEdge(int32_t A, int32_t d, int32_t thr, int &lo, int &hi) {
    if (d == 0)
        return A >= thr;
    if (d > 0) {
        const int32_t n = thr - A;
        if (n > 0) {
            const int k = int((n + d - 1) / d);
            if (k > lo)
                lo = k;
        }
        return true;
    }
    const int32_t n = A - thr;
    if (n < 0)
        return false;
    const int k = int(n / (-d));
    if (k < hi)
        hi = k;
    return true;
}
// Bit-identical to Texture::sampleNearest565 for a valid texture.
static inline uint16_t texNearest(const uint16_t *px, int tw, int th, float uu, float vv) {
    float u = uu - fastFloor(uu), v = vv - fastFloor(vv);
    int x = int(u * tw), y = int(v * th);
    if (x >= tw)
        x = 0;
    if (y >= th)
        y = 0;
    return px[y * tw + x];
}
// P is a compile-time constant; normal path contains no timing or histogram instructions.
#define MARK() (P ? profileClock() : 0u)
#define RECORD(stage, start)                                                                       \
    do {                                                                                           \
        if (P) {                                                                                   \
            profile.ticks[stage] += uint32_t(profileClock() - (start));                            \
            ++profile.calls[stage];                                                                \
        }                                                                                          \
    } while (0)

static Color unpack(uint16_t c) {
    return {float(c >> 11) / 31.f, float((c >> 5) & 63) / 63.f, float(c & 31) / 31.f};
}
static Color blend(Color a, Color b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}
uint16_t Texture::sampleNearest565(Vec2 uv) const {
    if (!pixels || width <= 0 || height <= 0)
        return 0xf81f;
    float u = uv.x - std::floor(uv.x), v = uv.y - std::floor(uv.y);
    int x = int(u * width), y = int(v * height);
    if (x >= width)
        x = 0;
    if (y >= height)
        y = 0;
    return pixels[y * width + x];
}
Color Texture::sample(Vec2 uv, bool linear) const {
    if (!pixels || width <= 0 || height <= 0)
        return {1, 0, 1};
    float u = uv.x - std::floor(uv.x), v = uv.y - std::floor(uv.y);
    if (!linear)
        return unpack(pixels[int(v * height) % height * width + int(u * width) % width]);
    float x = u * width - .5f, y = v * height - .5f;
    int ix = int(std::floor(x)), iy = int(std::floor(y));
    float fx = x - ix, fy = y - iy;
    int x0 = (ix + width) % width, y0 = (iy + height) % height, x1 = (x0 + 1) % width,
        y1 = (y0 + 1) % height;
    return blend(blend(unpack(pixels[y0 * width + x0]), unpack(pixels[y0 * width + x1]), fx),
                 blend(unpack(pixels[y1 * width + x0]), unpack(pixels[y1 * width + x1]), fx), fy);
}

RGBA AlphaTexture::sample(Vec2 uv, bool linear) const {
    Color c = color.sample(uv, linear);
    float a = 1.f;
    if (alpha && color.width > 0 && color.height > 0 && color.pixels) {
        const int w = color.width, h = color.height;
        const float u = uv.x - std::floor(uv.x), v = uv.y - std::floor(uv.y);
        if (!linear) {
            int x = int(u * w) % w, y = int(v * h) % h;
            a = alpha[y * w + x] * (1.f / 255.f);
        } else {
            float x = u * w - .5f, y = v * h - .5f;
            int ix = int(std::floor(x)), iy = int(std::floor(y));
            float fx = x - ix, fy = y - iy;
            int x0 = (ix + w) % w, x1 = (x0 + 1) % w, y0 = (iy + h) % h, y1 = (y0 + 1) % h;
            float a00 = alpha[y0 * w + x0] * (1.f / 255.f),
                  a10 = alpha[y0 * w + x1] * (1.f / 255.f),
                  a01 = alpha[y1 * w + x0] * (1.f / 255.f),
                  a11 = alpha[y1 * w + x1] * (1.f / 255.f);
            float b = a00 + (a10 - a00) * fx, d = a01 + (a11 - a01) * fx;
            a = b + (d - b) * fy;
        }
    }
    return {c.r, c.g, c.b, a};
}
static float sat(float x) {
    return std::max(0.f, std::min(1.f, x));
}
uint16_t Device::pack(Color c) {
    return (uint16_t(sat(c.r) * 31.f + .5f) << 11) | (uint16_t(sat(c.g) * 63.f + .5f) << 5) |
           uint16_t(sat(c.b) * 31.f + .5f);
}
bool Device::bindRenderTarget(const RenderTarget &t) {
    // Keep products and buffer indexing representable as signed int.
    if (t.width <= 0 || t.height <= 0 || t.width > 32767 || t.height > 32767 || !t.color ||
        !t.depth)
        return false;
    w = t.width;
    h = t.height;
    fb = t.color;
    zb = t.depth;
    sb = t.stencil;
    customViewport = false;
    scissor = false;
    lo = 0;
    hi = 0x7fffffff;
    invalidateProjection();
    return true;
}
bool Device::setViewport(const Viewport &v) {
    if (v.x < 0 || v.y < 0 || v.width <= 0 || v.height <= 0 || v.x > w || v.y > h ||
        v.width > w - v.x || v.height > h - v.y || !std::isfinite(v.minDepth) ||
        !std::isfinite(v.maxDepth) || v.minDepth < 0 || v.minDepth > 1 || v.maxDepth < 0 ||
        v.maxDepth > 1)
        return false;
    vp = v;
    customViewport = v.x != 0 || v.y != 0 || v.width != w || v.height != h || v.minDepth != 0.f ||
                     v.maxDepth != 1.f;
    invalidateProjection();
    return true;
}
void Device::resetViewport() {
    customViewport = false;
    invalidateProjection();
}
void Device::clearStencil(uint8_t v) {
    if (sb)
        std::fill(sb, sb + w * h, v);
}
void Device::clearColor(Color c) {
    fill16(fb, w * h, pack(c));
}
void Device::clearDepth(float v) {
    if (v == 1.f)
        fillDepth(zb, w * h);
    else
        std::fill(zb, zb + w * h, v);
}
void Device::clear(Color c) {
    clearColor(c);
    clearDepth();
    clearStencil();
    stats = {};
}
void Device::setScissor(int x, int y, int width, int height) {
    scissor = true;
    scX0 = std::max(0, x);
    scY0 = std::max(0, y);
    scX1 = int(std::max<int64_t>(0, std::min<int64_t>(w, int64_t(x) + std::max(0, width))));
    scY1 = int(std::max<int64_t>(0, std::min<int64_t>(h, int64_t(y) + std::max(0, height))));
}
static bool compare(CompareOp op, float a, float b) {
    switch (op) {
    case CompareOp::Never:
        return false;
    case CompareOp::Less:
        return a < b;
    case CompareOp::Equal:
        return a == b;
    case CompareOp::LessEqual:
        return a <= b;
    case CompareOp::Greater:
        return a > b;
    case CompareOp::NotEqual:
        return a != b;
    case CompareOp::GreaterEqual:
        return a >= b;
    case CompareOp::Always:
        return true;
    }
    return false;
}
bool Device::rejectedFace(float area) const {
    if (std::fabs(area) < 1e-6f)
        return true;
    if (pipe.cullMode == CullMode::Legacy)
        return pipe.cullBack && area <= 0;
    const bool front = pipe.frontFace == FrontFace::CW ? area > 0 : area < 0;
    return pipe.cullMode == CullMode::FrontAndBack || (pipe.cullMode == CullMode::Back && !front) ||
           (pipe.cullMode == CullMode::Front && front);
}
void Device::stencilUpdate(int i, StencilOp op) {
    const auto &st = pipe.state.stencil;
    const uint8_t old = sb[i];
    uint8_t v = old;
    switch (op) {
    case StencilOp::Keep:
        return;
    case StencilOp::Zero:
        v = 0;
        break;
    case StencilOp::Replace:
        v = st.reference;
        break;
    case StencilOp::IncrementClamp:
        v = old == 255 ? 255 : old + 1;
        break;
    case StencilOp::DecrementClamp:
        v = old == 0 ? 0 : old - 1;
        break;
    case StencilOp::Invert:
        v = uint8_t(~old);
        break;
    case StencilOp::IncrementWrap:
        v = uint8_t(old + 1);
        break;
    case StencilOp::DecrementWrap:
        v = uint8_t(old - 1);
        break;
    }
    sb[i] = uint8_t((old & ~st.writeMask) | (v & st.writeMask));
}
// With stencil, defer tests until alpha discard has been resolved (no side effects on discard).
bool Device::extendedDepthPass(float z, int i) const {
    return stencilActive() || !pipe.depthTest || compare(pipe.state.depthCompare, z, zb[i]);
}
bool Device::extendedStore(const Fragment &f, int i) {
    const auto &st = pipe.state;
    RGBA out{0, 0, 0, 1};
    if (st.colorWrite || st.alphaTest) {
        if (pipe.fragmentRGBA)
            out = pipe.fragmentRGBA(f, uniforms);
        else {
            Color c = pipe.fragment565 ? unpack(pipe.fragment565(f, uniforms))
                      : pipe.fragment  ? pipe.fragment(f, uniforms)
                                       : Color{0, 0, 0};
            out = {c.r, c.g, c.b, 1};
        }
    }
    float a = sat(out.a);
    if (st.alphaTest && !compare(st.alphaCompare, a, st.alphaRef))
        return false;
    if (stencilActive()) {
        const auto &ss = st.stencil;
        if (!compare(ss.compare, ss.reference & ss.compareMask, sb[i] & ss.compareMask)) {
            stencilUpdate(i, ss.fail);
            return false;
        }
        if (pipe.depthTest && !compare(st.depthCompare, f.depth, zb[i])) {
            stencilUpdate(i, ss.depthFail);
            return false;
        }
        stencilUpdate(i, ss.pass);
    }
    if (st.colorWrite) {
        Color c{out.r, out.g, out.b};
        if (st.blend != BlendMode::Opaque) {
            Color dst = unpack(fb[i]);
            float d = st.blend == BlendMode::Alpha ? 1.f - a : 1.f;
            c = {c.r * a + dst.r * d, c.g * a + dst.g * d, c.b * a + dst.b * d};
        }
        fb[i] = pack(c);
    }
    if (pipe.depthTest && st.depthWrite)
        zb[i] = f.depth;
    ++stats.fragments;
    return true;
}
static float plane4(const Vec4 &a, int p) {
    switch (p) {
    case 0:
        return a.w + a.x;
    case 1:
        return a.w - a.x;
    case 2:
        return a.w + a.y;
    case 3:
        return a.w - a.y;
    case 4:
        return a.z;
    default:
        return a.w - a.z;
    }
}
static float plane(const Varying &v, int p) {
    return plane4(v.clip, p);
}
static Varying mix(Varying a, Varying b, float t) {
    return {{a.clip.x + (b.clip.x - a.clip.x) * t, a.clip.y + (b.clip.y - a.clip.y) * t,
             a.clip.z + (b.clip.z - a.clip.z) * t, a.clip.w + (b.clip.w - a.clip.w) * t},
            {a.color.r + (b.color.r - a.color.r) * t, a.color.g + (b.color.g - a.color.g) * t,
             a.color.b + (b.color.b - a.color.b) * t},
            {a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t},
            {a.normal.x + (b.normal.x - a.normal.x) * t, a.normal.y + (b.normal.y - a.normal.y) * t,
             a.normal.z + (b.normal.z - a.normal.z) * t}};
}
static int clipPolygon(Varying *a, Varying *b, int n) {
    for (int p = 0; p < 6 && n; p++) {
        int m = 0;
        for (int k = 0; k < n; k++) {
            auto s = a[k], t = a[(k + 1) % n];
            float ds = plane(s, p), dt = plane(t, p);
            if (ds >= 0)
                b[m++] = s;
            if ((ds >= 0) != (dt >= 0))
                b[m++] = mix(s, t, ds / (ds - dt));
        }
        n = m;
        for (int k = 0; k < n; k++)
            a[k] = b[k];
    }
    return n;
}
void Device::drawBand(int firstRow, int endRow) {
    setBand(firstRow, endRow);
    drawIndexed();
}
void Device::prepareVerticesRange(Varying *dst, size_t begin, size_t end) const {
    if (!dst || !pipe.vertex)
        return;
    if (begin > vb.count)
        begin = vb.count;
    if (end > vb.count)
        end = vb.count;
    for (size_t i = begin; i < end; i++)
        dst[i] = pipe.vertex(vb.data[i], uniforms);
}
void Device::prepareVertices(Varying *dst) const {
    prepareVerticesRange(dst, 0, vb.count);
}
static unsigned outcode4(const Vec4 &c) {
    unsigned r = 0;
    for (int p = 0; p < 6; p++)
        if (plane4(c, p) < 0)
            r |= 1u << p;
    return r;
}
static unsigned outcode(const Varying &v) {
    return outcode4(v.clip);
}
static void fillProjected(Projected &d, const Vec4 &c, int w, int h) {
    d.code = outcode4(c);
    if (c.w <= 1e-6f) {
        d.x = d.y = d.z = d.iw = 0;
        return;
    }
    float q = 1 / c.w;
    d.x = (c.x * q * .5f + .5f) * w;
    d.y = (.5f - c.y * q * .5f) * h;
    d.z = c.z * q;
    d.iw = q;
}
void Device::projectPosition(Projected &d, const Vec4 &c) const {
    if (!customViewport) {
        fillProjected(d, c, w, h);
        return;
    }
    fillProjected(d, c, vp.width, vp.height);
    if (d.iw > 0) {
        d.x += vp.x;
        d.y += vp.y;
        d.z = vp.minDepth + d.z * (vp.maxDepth - vp.minDepth);
    }
}
void Device::prepareProjectionRange(const Varying *src, Projected *dst, size_t begin,
                                    size_t end) const {
    if (!src || !dst)
        return;
    for (size_t i = begin; i < std::min(end, vb.count); ++i)
        projectPosition(dst[i], src[i].clip);
}
static inline Color primitiveColor(uint32_t id, int k) {
    return {float(id), float(k == 1), float(k == 2)};
}
static inline void primitiveColors(Screen &a, Screen &b, Screen &c, uint32_t id) {
    a.c = primitiveColor(id, 0);
    b.c = primitiveColor(id, 1);
    c.c = primitiveColor(id, 2);
}
static Screen toScreen(const Projected &p, const Vertex &v) {
    return Screen{p.x, p.y, p.z, p.iw, v.color, v.uv, v.normal};
}
static Screen toScreenUV(const Projected &p, const Vec2 &uv) {
    return Screen{p.x, p.y, p.z, p.iw, Color{}, uv, Vec3{}};
}
void Device::drawIndexed() {
    const bool pos = optimized && projMap && projection && pipe.positionVertex &&
                     !(pipe.attributes & AttrNormal);
    const bool bn = pos && binned;
    if (profiling) {
        if (!bn)
            profile = {};
        auto t = profileClock();
        if (bn)
            drawBinned<true>();
        else if (pos)
            drawPos<true>();
        else
            drawImpl<true>();
        profile.total = (bn ? profile.total : 0) + (profileClock() - t);
    } else {
        if (bn)
            drawBinned<false>();
        else if (pos)
            drawPos<false>();
        else
            drawImpl<false>();
    }
}
size_t Device::binTriangles(size_t firstTri, size_t endTri, TriBin *out) {
    if (!hasFragment() || !ib.data || !vb.data || !projection || !projMap)
        return 0;
    if (profiling) {
        profile = {};
        auto t = profileClock();
        size_t n = binImpl<true>(firstTri, endTri, out);
        profile.total = profileClock() - t;
        return n;
    }
    return binImpl<false>(firstTri, endTri, out);
}
template <bool P> size_t Device::binImpl(size_t firstTri, size_t endTri, TriBin *out) {
    size_t n = 0;
    const float inf = std::numeric_limits<float>::infinity();
    for (size_t tri = firstTri; tri < endTri; ++tri) {
        const size_t i = tri * 3;
        if (i + 2 >= ib.count)
            break;
        auto tf = MARK();
        const size_t i0 = ib.data[i], i1 = ib.data[i + 1], i2 = ib.data[i + 2];
        if (i0 >= vb.count || i1 >= vb.count || i2 >= vb.count) {
            RECORD(Fetch, tf);
            continue;
        }
        stats.vertices += 3;
        RECORD(Fetch, tf);
        auto tc = MARK();
        const Projected *pa = projection + projMap[i], *pb = projection + projMap[i + 1],
                        *pc = projection + projMap[i + 2];
        const unsigned x = pa->code, y = pb->code, z = pc->code;
        if (x & y & z) {
            RECORD(Clip, tc);
            continue;
        }
        const bool hull = pa->iw > 0 && pb->iw > 0 && pc->iw > 0;
        const float minY = std::min(pa->y, std::min(pb->y, pc->y)),
                    maxY = std::max(pa->y, std::max(pb->y, pc->y));
        if (!(x | y | z)) {
            RECORD(Clip, tc);
            auto tj = MARK();
            bool rej = !hull;
            if (!rej) {
                const float area =
                    (pb->x - pa->x) * (pc->y - pa->y) - (pb->y - pa->y) * (pc->x - pa->x);
                rej = rejectedFace(area);
            }
            RECORD(Reject, tj);
            if (rej)
                continue;
            out[n++] = {uint32_t(i), minY, maxY};
            continue;
        }
        RECORD(Clip, tc);
        out[n++] = {uint32_t(i) | 0x80000000u, hull ? minY : -inf, hull ? maxY : inf};
    }
    return n;
}
template <bool P> void Device::drawBinned() {
    drawBinList<P>(binA, binNA);
    drawBinList<P>(binB, binNB);
}
template <bool P> void Device::drawBinList(const TriBin *list, size_t n) {
    if (!list || !hasFragment())
        return;
    const int rowEnd = std::min(h, hi) - 1;
    const bool uvOnly = uvStream && pipe.attributes == AttrUV;
    if (lo > rowEnd)
        return;
    const float yLo = float(lo - 1), yHi = float(rowEnd + 1);
    for (size_t k = 0; k < n; ++k) {
        const TriBin &tb = list[k];
        if (tb.maxY <= yLo || tb.minY >= yHi) {
            if (P && (tb.i & 0x80000000u))
                ++profile.clipSkipped;
            continue;
        }
        const size_t i = tb.i & 0x7fffffffu;
        const size_t i0 = ib.data[i], i1 = ib.data[i + 1], i2 = ib.data[i + 2];
        if (tb.i & 0x80000000u) {
            auto tc = MARK();
            if (P)
                ++profile.clipped;
            Varying a[12], b[12];
            const size_t idx[3] = {i0, i1, i2};
            for (int q = 0; q < 3; q++) {
                const Vertex &v = vb.data[idx[q]];
                a[q] = {pipe.positionVertex(v, uniforms), v.color, v.uv, v.normal};
                if (pipe.primitiveColor)
                    a[q].color = primitiveColor(pipe.primitiveBase + uint32_t(i / 3) + 1, q);
            }
            int m = clipPolygon(a, b, 3);
            RECORD(Clip, tc);
            for (int q = 1; q + 1 < m; q++)
                raster<P>(a[0], a[q], a[q + 1]);
            continue;
        }
        const Projected *pa = projection + projMap[i], *pb = projection + projMap[i + 1],
                        *pc = projection + projMap[i + 2];
        auto tp = MARK();
        Screen s = uvOnly ? toScreenUV(*pa, uvStream[i0]) : toScreen(*pa, vb.data[i0]),
               t = uvOnly ? toScreenUV(*pb, uvStream[i1]) : toScreen(*pb, vb.data[i1]),
               u = uvOnly ? toScreenUV(*pc, uvStream[i2]) : toScreen(*pc, vb.data[i2]);
        if (pipe.primitiveColor)
            primitiveColors(s, t, u, pipe.primitiveBase + uint32_t(i / 3) + 1);
        RECORD(Project, tp);
        rasterScreen<P>(s, t, u);
    }
}

template <bool P> void Device::drawImpl() {
    if (!pipe.vertex || !hasFragment() || !vb.data || !ib.data)
        return;
    for (size_t i = 0; i + 2 < ib.count; i += 3) {
        auto tf = MARK();
        if (ib.data[i] >= vb.count || ib.data[i + 1] >= vb.count || ib.data[i + 2] >= vb.count) {
            RECORD(Fetch, tf);
            continue;
        }
        Varying a[12], b[12];
        int n = 3;
        const bool usePrep = optimized && prepared;
        const Varying *v[3];
        for (int k = 0; k < 3; k++) {
            if (usePrep)
                v[k] = &prepared[ib.data[i + k]];
            else {
                a[k] = pipe.vertex(vb.data[ib.data[i + k]], uniforms);
                v[k] = &a[k];
            }
        }
        if (pipe.primitiveColor)
            for (int k = 0; k < 3; k++) {
                a[k] = *v[k];
                a[k].color = primitiveColor(pipe.primitiveBase + uint32_t(i / 3) + 1, k);
                v[k] = &a[k];
            }
        stats.vertices += 3;
        RECORD(Fetch, tf);
        auto tc = MARK();
        if (optimized) {
            const bool cached = prepared && projection;
            const auto *pa = cached ? projection + ib.data[i] : nullptr,
                       *pb = cached ? projection + ib.data[i + 1] : nullptr,
                       *pc = cached ? projection + ib.data[i + 2] : nullptr;
            unsigned x = cached ? pa->code : outcode(*v[0]), y = cached ? pb->code : outcode(*v[1]),
                     z = cached ? pc->code : outcode(*v[2]);
            if (x & y & z) {
                RECORD(Clip, tc);
                continue;
            }
            if (!(x | y | z)) {
                RECORD(Clip, tc);
                if (cached) {
                    const int ry0 = int(std::floor(std::min(pa->y, std::min(pb->y, pc->y)))),
                              ry1 = int(std::ceil(std::max(pa->y, std::max(pb->y, pc->y))));
                    if (std::max(lo, ry0) > std::min(std::min(h, hi) - 1, ry1))
                        continue;
                }
                raster<P>(*v[0], *v[1], *v[2], pa, pb, pc);
                continue;
            }
        }
        if (usePrep)
            for (int k = 0; k < 3; k++)
                a[k] = *v[k];
        n = clipPolygon(a, b, n);
        RECORD(Clip, tc);
        for (int k = 1; k + 1 < n; k++)
            raster<P>(a[0], a[k], a[k + 1]);
    }
}
static float edge(Screen a, Screen b, float x, float y) {
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}
static bool topLeft(Screen a, Screen b) {
    return b.y < a.y || (b.y == a.y && b.x > a.x);
}
template <bool P>
void Device::raster(const Varying &a, const Varying &b, const Varying &c, const Projected *pa,
                    const Projected *pb, const Projected *pc) {
    auto tp = MARK();
    if (a.clip.w <= 1e-6f || b.clip.w <= 1e-6f || c.clip.w <= 1e-6f) {
        RECORD(Project, tp);
        return;
    }
    auto project = [&](const Varying &v, const Projected *p) {
        if (p)
            return Screen{p->x, p->y, p->z, p->iw, v.color, v.uv, v.normal};
        if (customViewport) {
            Projected d;
            projectPosition(d, v.clip);
            return Screen{d.x, d.y, d.z, d.iw, v.color, v.uv, v.normal};
        }
        float q = 1 / v.clip.w;
        return Screen{(v.clip.x * q * .5f + .5f) * w,
                      (.5f - v.clip.y * q * .5f) * h,
                      v.clip.z * q,
                      q,
                      v.color,
                      v.uv,
                      v.normal};
    };
    Screen s = project(a, pa), t = project(b, pb), u = project(c, pc);
    RECORD(Project, tp);
    rasterScreen<P>(s, t, u);
}
// Front faces have area>0 in y-down screen space (clockwise in y-up clip space); cullBack removes area<=0.
template <bool P> void Device::rasterScreen(Screen &s, Screen &t, Screen &u) {
    if (pipe.state.enabled)
        rasterScreenImpl<P, true>(s, t, u);
    else
        rasterScreenImpl<P, false>(s, t, u);
}
template <bool P, bool E> void Device::rasterScreenImpl(Screen &s, Screen &t, Screen &u) {
    auto ts = MARK();
    float area = edge(s, t, u.x, u.y);
    if (rejectedFace(area)) {
        RECORD(Setup, ts);
        return;
    }
    if (area < 0) {
        std::swap(t, u);
        area = -area;
    }
    stats.triangles++;
    int x0 = std::max(0, int(fastFloor(std::min(s.x, std::min(t.x, u.x))))),
        x1 = std::min(w - 1, int(fastCeil(std::max(s.x, std::max(t.x, u.x)))));
    int y0 = std::max(lo, int(fastFloor(std::min(s.y, std::min(t.y, u.y))))),
        y1 = std::min(std::min(h, hi) - 1, int(fastCeil(std::max(s.y, std::max(t.y, u.y)))));
    if (customViewport) {
        x0 = std::max(x0, vp.x);
        y0 = std::max(y0, vp.y);
        x1 = std::min(x1, vp.x + vp.width - 1);
        y1 = std::min(y1, vp.y + vp.height - 1);
    }
    if (scissor) {
        x0 = std::max(x0, scX0);
        y0 = std::max(y0, scY0);
        x1 = std::min(x1, scX1 - 1);
        y1 = std::min(y1, scY1 - 1);
    }
    if (y0 > y1 || x0 > x1) {
        RECORD(Setup, ts);
        return;
    }
    if (P) {
        unsigned n = (x1 - x0 + 1) * (y1 - y0 + 1);
        ++profile.hist[n <= 4 ? 0 : n <= 16 ? 1 : n <= 64 ? 2 : n <= 256 ? 3 : n <= 1024 ? 4 : 5];
    }
    // Q28.4 screen coordinates; integer edge products, FP32 interpolation.
    const uint8_t mask = optimized ? pipe.attributes : AttrAll;
    const auto raw = optimized ? pipe.fragment565 : nullptr;
    if (fixedEdges && w <= 1024 && h <= 1024) {
        int sx = fastRound(s.x * 16), sy = fastRound(s.y * 16), tx = fastRound(t.x * 16),
            ty = fastRound(t.y * 16), ux = fastRound(u.x * 16), uy = fastRound(u.y * 16);
        auto ie = [](int ax, int ay, int bx, int by, int x, int y) -> int32_t {
            return (bx - ax) * (y - ay) - (by - ay) * (x - ax);
        };
        int32_t ar = ie(sx, sy, tx, ty, ux, uy);
        if (ar <= 0) {
            RECORD(Setup, ts);
            return;
        }
        auto tl = [](int ax, int ay, int bx, int by) { return by < ay || (by == ay && bx > ax); };
        bool e0 = tl(tx, ty, ux, uy), e1 = tl(ux, uy, sx, sy), e2 = tl(sx, sy, tx, ty);
        float inv = 1.f / float(ar);
        int32_t da = (ty - uy) * 16, db = (uy - sy) * 16, dc = (sy - ty) * 16;
        if (!E && !P &&
            ((edgeSIMD && x1 - x0 + 1 >= 16 && x1 - x0 + 1 <= 160) ||
             (incrementalUV && mask == AttrUV))) {
            const int width = x1 - x0 + 1;
            const bool batch = edgeSIMD && width >= 16 && width <= 160;
            alignas(16) int32_t ea[160], eb[160], ec[160];
            const bool inc = incrementalUV && mask == AttrUV;
            const float ap = s.iw * inv, bp = t.iw * inv, cp = u.iw * inv;
            const float ad = s.z * inv, bd = t.z * inv, cd = u.z * inv;
            const float au = ap * s.uv.x, bu = bp * t.uv.x, cu = cp * u.uv.x, av = ap * s.uv.y,
                        bv = bp * t.uv.y, cv = cp * u.uv.y;
            const float di = da * ap + db * bp + dc * cp, du = da * au + db * bu + dc * cu,
                        dv = da * av + db * bv + dc * cv, dz = da * ad + db * bd + dc * cd;
            for (int y = y0; y <= y1; y++) {
                int32_t A = ie(tx, ty, ux, uy, x0 * 16 + 8, y * 16 + 8),
                        B = ie(ux, uy, sx, sy, x0 * 16 + 8, y * 16 + 8),
                        C = ie(sx, sy, tx, ty, x0 * 16 + 8, y * 16 + 8);
                if (batch) {
                    edgeRow(ea, A, da, width, true);
                    edgeRow(eb, B, db, width, true);
                    edgeRow(ec, C, dc, width, true);
                }
                float iw = A * ap + B * bp + C * cp, uu = A * au + B * bu + C * cu,
                      vv = A * av + B * bv + C * cv, zz = A * ad + B * bd + C * cd;
                for (int x = x0; x <= x1; x++, A += da, B += db, C += dc) {
                    if (batch) {
                        A = ea[x - x0];
                        B = eb[x - x0];
                        C = ec[x - x0];
                    }
                    if (inc) {
                        if (x != x0) {
                            iw += di;
                            uu += du;
                            vv += dv;
                            zz += dz;
                        }
                        if (A < 0 || B < 0 || C < 0 || (A == 0 && !e0) || (B == 0 && !e1) ||
                            (C == 0 && !e2))
                            continue;
                        int i = y * w + x;
                        if (pipe.depthTest && zz >= zb[i])
                            continue;
                        if (iw <= 0)
                            continue;
                        float k = 1.f / iw;
                        Fragment f{};
                        f.x = x + .5f;
                        f.y = y + .5f;
                        f.depth = zz;
                        f.uv = {uu * k, vv * k};
                        fb[i] = raw ? raw(f, uniforms) : pack(pipe.fragment(f, uniforms));
                        if (pipe.depthTest)
                            zb[i] = zz;
                        stats.fragments++;
                        continue;
                    }
                    if (A < 0 || B < 0 || C < 0 || (A == 0 && !e0) || (B == 0 && !e1) ||
                        (C == 0 && !e2))
                        continue;
                    float l = A * inv, m = B * inv, n = C * inv, z = l * s.z + m * t.z + n * u.z;
                    int i = y * w + x;
                    if (pipe.depthTest && z >= zb[i])
                        continue;
                    float p = l * s.iw, q = m * t.iw, r = n * u.iw, k = 1 / (p + q + r);
                    Fragment f{};
                    f.x = x + .5f;
                    f.y = y + .5f;
                    f.depth = z;
                    if (mask & AttrColor)
                        f.color = {(p * s.c.r + q * t.c.r + r * u.c.r) * k,
                                   (p * s.c.g + q * t.c.g + r * u.c.g) * k,
                                   (p * s.c.b + q * t.c.b + r * u.c.b) * k};
                    if (mask & AttrUV)
                        f.uv = {(p * s.uv.x + q * t.uv.x + r * u.uv.x) * k,
                                (p * s.uv.y + q * t.uv.y + r * u.uv.y) * k};
                    if (mask & AttrNormal)
                        f.normal = {(p * s.normal.x + q * t.normal.x + r * u.normal.x) * k,
                                    (p * s.normal.y + q * t.normal.y + r * u.normal.y) * k,
                                    (p * s.normal.z + q * t.normal.z + r * u.normal.z) * k};
                    fb[i] = raw ? raw(f, uniforms) : pack(pipe.fragment(f, uniforms));
                    if (pipe.depthTest)
                        zb[i] = z;
                    stats.fragments++;
                }
            }
            return;
        }
        RECORD(Setup, ts);
        if (!E && optimized && pipe.texture565 && mask == AttrUV && pipe.texture565->pixels &&
            pipe.texture565->width > 0 && pipe.texture565->height > 0) {
            const uint16_t *tp = pipe.texture565->pixels;
            const int tw = pipe.texture565->width, th = pipe.texture565->height;
            const bool flip = pipe.textureFlipV, dt = pipe.depthTest;
            const float lowIw = std::min(s.iw, std::min(t.iw, u.iw)),
                        highIw = std::max(s.iw, std::max(t.iw, u.iw));
            const bool affine = affineUV && lowIw > 0 && highIw <= lowIw * affineRatio;
            for (int y = y0; y <= y1; y++) {
                auto tr = MARK();
                int32_t A = ie(tx, ty, ux, uy, x0 * 16 + 8, y * 16 + 8),
                        B = ie(ux, uy, sx, sy, x0 * 16 + 8, y * 16 + 8),
                        C = ie(sx, sy, tx, ty, x0 * 16 + 8, y * 16 + 8);
                uint16_t *frow = fb + y * w;
                float *zrow = zb + y * w;
                uint32_t shadeAcc = 0;
                // Exact integer span of the row: the inside set is the intersection of three half-lines in x.
                int klo = 0, khi = x1 - x0;
                if (!spanEdge(A, da, e0 ? 0 : 1, klo, khi) ||
                    !spanEdge(B, db, e1 ? 0 : 1, klo, khi) ||
                    !spanEdge(C, dc, e2 ? 0 : 1, klo, khi) || klo > khi) {
                    if (P) {
                        profile.ticks[Coverage] += uint32_t(profileClock() - tr);
                        ++profile.calls[Coverage];
                    }
                    continue;
                }
                A += da * klo;
                B += db * klo;
                C += dc * klo;
                for (int x = x0 + klo; x <= x0 + khi; x++, A += da, B += db, C += dc) {
                    auto tq = MARK();
                    const float l = A * inv, m = B * inv, n = C * inv,
                                z = l * s.z + m * t.z + n * u.z;
                    if (dt && z >= zrow[x])
                        continue;
                    float uu, vv;
                    if (affine) {
                        uu = l * s.uv.x + m * t.uv.x + n * u.uv.x;
                        vv = l * s.uv.y + m * t.uv.y + n * u.uv.y;
                    } else {
                        const float p = l * s.iw, q = m * t.iw, r = n * u.iw, k = 1 / (p + q + r);
                        uu = (p * s.uv.x + q * t.uv.x + r * u.uv.x) * k;
                        vv = (p * s.uv.y + q * t.uv.y + r * u.uv.y) * k;
                    }
                    if (flip)
                        vv = 1.f - vv;
                    frow[x] = texNearest(tp, tw, th, uu, vv);
                    if (dt)
                        zrow[x] = z;
                    stats.fragments++;
                    if (P) {
                        const uint32_t d = profileClock() - tq;
                        profile.ticks[Shade] += d;
                        ++profile.calls[Shade];
                        ++profile.calls[Store];
                        shadeAcc += d;
                    }
                }
                if (P) {
                    profile.ticks[Coverage] += uint32_t(profileClock() - tr) - shadeAcc;
                    ++profile.calls[Coverage];
                }
            }
            return;
        }
        // Visibility uses exact fixed-point row spans and only the two perspective barycentrics.
        // ID is constant, including clipped fan triangles. Raw callback writes the secondary attachment.
        if (!E && optimized && pipe.primitiveColor && mask == AttrColor && raw) {
            const float id = s.c.r;
            const bool dt = pipe.depthTest;
            for (int y = y0; y <= y1; y++) {
                auto tr = MARK();
                int32_t A = ie(tx, ty, ux, uy, x0 * 16 + 8, y * 16 + 8),
                        B = ie(ux, uy, sx, sy, x0 * 16 + 8, y * 16 + 8),
                        C = ie(sx, sy, tx, ty, x0 * 16 + 8, y * 16 + 8);
                int klo = 0, khi = x1 - x0;
                if (!spanEdge(A, da, e0 ? 0 : 1, klo, khi) ||
                    !spanEdge(B, db, e1 ? 0 : 1, klo, khi) ||
                    !spanEdge(C, dc, e2 ? 0 : 1, klo, khi) || klo > khi) {
                    RECORD(Coverage, tr);
                    continue;
                }
                A += da * klo;
                B += db * klo;
                C += dc * klo;
                RECORD(Coverage, tr);
                for (int x = x0 + klo; x <= x0 + khi; x++, A += da, B += db, C += dc) {
                    auto td = MARK();
                    float l = A * inv, m = B * inv, n = C * inv, z = l * s.z + m * t.z + n * u.z;
                    int i = y * w + x;
                    RECORD(Depth, td);
                    if (dt && z >= zb[i])
                        continue;
                    auto ti = MARK();
                    float p = l * s.iw, q = m * t.iw, r = n * u.iw, k = 1 / (p + q + r);
                    Fragment f{};
                    f.x = x + .5f;
                    f.y = y + .5f;
                    f.depth = z;
                    f.color = {id, (p * s.c.g + q * t.c.g + r * u.c.g) * k,
                               (p * s.c.b + q * t.c.b + r * u.c.b) * k};
                    RECORD(Interpolate, ti);
                    auto tsh = MARK();
                    fb[i] = raw(f, uniforms);
                    if (dt)
                        zb[i] = z;
                    stats.fragments++;
                    RECORD(Shade, tsh);
                }
            }
            return;
        }
        for (int y = y0; y <= y1; y++) {
            auto tr = MARK();
            int32_t A = ie(tx, ty, ux, uy, x0 * 16 + 8, y * 16 + 8),
                    B = ie(ux, uy, sx, sy, x0 * 16 + 8, y * 16 + 8),
                    C = ie(sx, sy, tx, ty, x0 * 16 + 8, y * 16 + 8);
            RECORD(Coverage, tr);
            for (int x = x0; x <= x1; x++, A += da, B += db, C += dc) {
                auto te = MARK();
                bool inside = !(A < 0 || B < 0 || C < 0 || (A == 0 && !e0) || (B == 0 && !e1) ||
                                (C == 0 && !e2));
                RECORD(Coverage, te);
                if (!inside)
                    continue;
                auto td = MARK();
                float l = A * inv, m = B * inv, n = C * inv, z = l * s.z + m * t.z + n * u.z;
                int i = y * w + x;
                bool pass = E ? extendedDepthPass(z, i) : !(pipe.depthTest && z >= zb[i]);
                RECORD(Depth, td);
                if (!pass)
                    continue;
                auto ti = MARK();
                float p = l * s.iw, q = m * t.iw, r = n * u.iw, k = 1 / (p + q + r);
                Fragment f{};
                f.x = x + .5f;
                f.y = y + .5f;
                f.depth = z;
                if (mask & AttrColor)
                    f.color = {(p * s.c.r + q * t.c.r + r * u.c.r) * k,
                               (p * s.c.g + q * t.c.g + r * u.c.g) * k,
                               (p * s.c.b + q * t.c.b + r * u.c.b) * k};
                if (mask & AttrUV)
                    f.uv = {(p * s.uv.x + q * t.uv.x + r * u.uv.x) * k,
                            (p * s.uv.y + q * t.uv.y + r * u.uv.y) * k};
                if (mask & AttrNormal)
                    f.normal = {(p * s.normal.x + q * t.normal.x + r * u.normal.x) * k,
                                (p * s.normal.y + q * t.normal.y + r * u.normal.y) * k,
                                (p * s.normal.z + q * t.normal.z + r * u.normal.z) * k};
                RECORD(Interpolate, ti);
                auto tsh = MARK();
                if (E) {
                    extendedStore(f, i);
                    RECORD(Shade, tsh);
                } else {
                    uint16_t color = raw ? raw(f, uniforms) : pack(pipe.fragment(f, uniforms));
                    RECORD(Shade, tsh);
                    auto tst = MARK();
                    fb[i] = color;
                    if (pipe.depthTest)
                        zb[i] = z;
                    stats.fragments++;
                    RECORD(Store, tst);
                }
            }
        }
        return;
    }
    float inv = 1 / area;
    bool e0 = topLeft(t, u), e1 = topLeft(u, s), e2 = topLeft(s, t);
    RECORD(Setup, ts);
    for (int y = y0; y <= y1; y++) {
        auto tr = MARK();
        float A = edge(t, u, x0 + .5f, y + .5f), B = edge(u, s, x0 + .5f, y + .5f),
              C = edge(s, t, x0 + .5f, y + .5f);
        RECORD(Coverage, tr);
        for (int x = x0; x <= x1; x++, A += t.y - u.y, B += u.y - s.y, C += s.y - t.y) {
            auto te = MARK();
            bool inside =
                !(A < 0 || B < 0 || C < 0 || (A == 0 && !e0) || (B == 0 && !e1) || (C == 0 && !e2));
            RECORD(Coverage, te);
            if (!inside)
                continue;
            auto td = MARK();
            float l = A * inv, m = B * inv, n = C * inv, z = l * s.z + m * t.z + n * u.z;
            int i = y * w + x;
            bool pass = E ? extendedDepthPass(z, i) : !(pipe.depthTest && z >= zb[i]);
            RECORD(Depth, td);
            if (!pass)
                continue;
            auto ti = MARK();
            float p = l * s.iw, q = m * t.iw, r = n * u.iw, k = 1 / (p + q + r);
            Fragment f{};
            f.x = x + .5f;
            f.y = y + .5f;
            f.depth = z;
            if (mask & AttrColor)
                f.color = {(p * s.c.r + q * t.c.r + r * u.c.r) * k,
                           (p * s.c.g + q * t.c.g + r * u.c.g) * k,
                           (p * s.c.b + q * t.c.b + r * u.c.b) * k};
            if (mask & AttrUV)
                f.uv = {(p * s.uv.x + q * t.uv.x + r * u.uv.x) * k,
                        (p * s.uv.y + q * t.uv.y + r * u.uv.y) * k};
            if (mask & AttrNormal)
                f.normal = {(p * s.normal.x + q * t.normal.x + r * u.normal.x) * k,
                            (p * s.normal.y + q * t.normal.y + r * u.normal.y) * k,
                            (p * s.normal.z + q * t.normal.z + r * u.normal.z) * k};
            RECORD(Interpolate, ti);
            auto tsh = MARK();
            if (E) {
                extendedStore(f, i);
                RECORD(Shade, tsh);
            } else {
                uint16_t color = raw ? raw(f, uniforms) : pack(pipe.fragment(f, uniforms));
                RECORD(Shade, tsh);
                auto tst = MARK();
                fb[i] = color;
                if (pipe.depthTest)
                    zb[i] = z;
                stats.fragments++;
                RECORD(Store, tst);
            }
        }
    }
}
void Device::preparePositionRange(const uint16_t *first, Projected *dst, size_t begin,
                                  size_t end) const {
    if (!first || !dst || !pipe.positionVertex || !vb.data)
        return;
    for (size_t i = begin; i < end; ++i) {
        if (first[i] >= vb.count)
            continue;
        projectPosition(dst[i], pipe.positionVertex(
                                    posVertices ? posVertices[i] : vb.data[first[i]], uniforms));
    }
}
size_t Device::buildPositionRemap(const Vertex *v, size_t n, const uint16_t *ib, size_t ni,
                                  uint16_t *first, uint16_t *map) {
    auto bits = [&](size_t i, int k) {
        uint32_t b;
        std::memcpy(&b, &v[i].position.x + k, 4);
        return b;
    };
    std::vector<uint32_t> order(n);
    for (size_t i = 0; i < n; ++i)
        order[i] = uint32_t(i);
    auto less = [&](uint32_t a, uint32_t b) {
        for (int k = 0; k < 4; ++k) {
            auto x = bits(a, k), y = bits(b, k);
            if (x != y)
                return x < y;
        }
        return false;
    };
    auto same = [&](uint32_t a, uint32_t b) {
        for (int k = 0; k < 4; ++k)
            if (bits(a, k) != bits(b, k))
                return false;
        return true;
    };
    std::sort(order.begin(), order.end(), less);
    std::vector<uint32_t> group(n);
    uint32_t g = 0;
    for (size_t j = 0; j < n; ++j) {
        if (j && !same(order[j - 1], order[j]))
            ++g;
        group[order[j]] = g;
    }
    std::vector<int32_t> id(n ? g + 1 : 0, -1);
    size_t count = 0;
    for (size_t k = 0; k < ni; ++k) {
        size_t x = ib[k];
        if (x >= n) {
            map[k] = 0;
            continue;
        }
        int32_t &e = id[group[x]];
        if (e < 0) {
            e = int32_t(count);
            first[count++] = uint16_t(x);
        }
        map[k] = uint16_t(e);
    }
    return count;
}
template <bool P> void Device::drawPos() {
    if (!hasFragment() || !vb.data || !ib.data || !projection || !projMap)
        return;
    const int rowEnd = std::min(h, hi) - 1;
    const bool uvOnly = uvStream && pipe.attributes == AttrUV;
    for (size_t i = 0; i + 2 < ib.count; i += 3) {
        auto tf = MARK();
        const size_t i0 = ib.data[i], i1 = ib.data[i + 1], i2 = ib.data[i + 2];
        if (i0 >= vb.count || i1 >= vb.count || i2 >= vb.count) {
            RECORD(Fetch, tf);
            continue;
        }
        stats.vertices += 3;
        RECORD(Fetch, tf);
        auto tc = MARK();
        const Projected *pa = projection + projMap[i], *pb = projection + projMap[i + 1],
                        *pc = projection + projMap[i + 2];
        const unsigned x = pa->code, y = pb->code, z = pc->code;
        if (x & y & z) {
            RECORD(Clip, tc);
            continue;
        }
        if (!(x | y | z)) {
            RECORD(Clip, tc);
            auto tj = MARK();
            // Band reject without floor/ceil: equivalent to max(lo,floor(minY))>min(rowEnd,ceil(maxY)).
            const float minY = std::min(pa->y, std::min(pb->y, pc->y)),
                        maxY = std::max(pa->y, std::max(pb->y, pc->y));
            bool rej = lo > rowEnd || maxY <= float(lo - 1) || minY >= float(rowEnd + 1) ||
                       pa->iw <= 0 || pb->iw <= 0 || pc->iw <= 0;
            if (!rej) {
                const float area =
                    (pb->x - pa->x) * (pc->y - pa->y) - (pb->y - pa->y) * (pc->x - pa->x);
                rej = rejectedFace(area);
            }
            RECORD(Reject, tj);
            if (rej)
                continue;
            auto tp = MARK();
            Screen s = uvOnly ? toScreenUV(*pa, uvStream[i0]) : toScreen(*pa, vb.data[i0]),
                   t = uvOnly ? toScreenUV(*pb, uvStream[i1]) : toScreen(*pb, vb.data[i1]),
                   u = uvOnly ? toScreenUV(*pc, uvStream[i2]) : toScreen(*pc, vb.data[i2]);
            if (pipe.primitiveColor)
                primitiveColors(s, t, u, pipe.primitiveBase + uint32_t(i / 3) + 1);
            RECORD(Project, tp);
            rasterScreen<P>(s, t, u);
            continue;
        }
        // All w>0: the clipped polygon stays inside the screen-space hull of the three vertices (projective map keeps segments),
        // so a triangle whose hull misses this band cannot produce fragments here; skip the expensive clip.
        if (pa->iw > 0 && pb->iw > 0 && pc->iw > 0) {
            const float minY = std::min(pa->y, std::min(pb->y, pc->y)),
                        maxY = std::max(pa->y, std::max(pb->y, pc->y));
            if (lo > rowEnd || maxY <= float(lo - 1) || minY >= float(rowEnd + 1)) {
                RECORD(Clip, tc);
                if (P)
                    ++profile.clipSkipped;
                continue;
            }
        }
        if (P)
            ++profile.clipped;
        Varying a[12], b[12];
        const size_t idx[3] = {i0, i1, i2};
        for (int k = 0; k < 3; k++) {
            const Vertex &q = vb.data[idx[k]];
            a[k] = {pipe.positionVertex(q, uniforms), q.color, q.uv, q.normal};
            if (pipe.primitiveColor)
                a[k].color = primitiveColor(pipe.primitiveBase + uint32_t(i / 3) + 1, k);
        }
        int n = clipPolygon(a, b, 3);
        RECORD(Clip, tc);
        for (int k = 1; k + 1 < n; k++)
            raster<P>(a[0], a[k], a[k + 1]);
    }
}
}
