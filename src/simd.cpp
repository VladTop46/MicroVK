#include "simd.hpp"
#include <algorithm>
#include <cstring>
namespace mvk {
bool simdEnabled = false;
#if defined(MVK_ESP32S3_PIE)
#define MVK_PIE 1
extern "C" void mvk_pie_fill(void *, const void *, size_t);
#endif
static void fillBlocks(void *dst, const void *pattern, size_t blocks) {
#if MVK_PIE
    mvk_pie_fill(dst, pattern, blocks);
#else
    auto *d = static_cast<unsigned char *>(dst);
    for (size_t i = 0; i < blocks; ++i)
        std::memcpy(d + 16 * i, pattern, 16);
#endif
}
void fill16(uint16_t *d, size_t n, uint16_t v) {
    if (!simdEnabled) {
        std::fill(d, d + n, v);
        return;
    }
    while (n && (uintptr_t(d) & 15)) {
        *d++ = v;
        --n;
    }
    alignas(16) uint16_t p[8] = {v, v, v, v, v, v, v, v};
    size_t b = n / 8;
    if (b)
        fillBlocks(d, p, b);
    d += b * 8;
    n -= b * 8;
    std::fill(d, d + n, v);
}
void fillDepth(float *d, size_t n) {
    if (!simdEnabled) {
        std::fill(d, d + n, 1.f);
        return;
    }
    while (n && (uintptr_t(d) & 15)) {
        *d++ = 1.f;
        --n;
    }
    alignas(16) float p[4] = {1, 1, 1, 1};
    size_t b = n / 4;
    if (b)
        fillBlocks(d, p, b);
    d += b * 4;
    n -= b * 4;
    std::fill(d, d + n, 1.f);
}
bool simdTest() {
    bool old = simdEnabled;
    simdEnabled = true;
    bool ok = true;
    alignas(16) uint16_t a[96];
    alignas(16) float z[96];
    for (unsigned offset = 0; offset < 8; ++offset)
        for (unsigned n = 0; n < 65; ++n) {
            std::fill(a, a + 96, 0xdead);
            std::fill(z, z + 96, -2.f);
            fill16(a + offset, n, 0xa53c);
            fillDepth(z + offset, n);
            for (unsigned i = 0; i < 96; ++i) {
                bool in = i >= offset && i < offset + n;
                ok &= a[i] == (in ? 0xa53c : 0xdead);
                ok &= z[i] == (in ? 1.f : -2.f);
            }
        }
    simdEnabled = old;
    return ok;
}
}
namespace mvk {
bool swapSIMD = false, edgeSIMD = false, incrementalUV = false;
#if MVK_PIE
extern "C" void mvk_pie_swap(uint16_t *, const uint16_t *, size_t);
extern "C" void mvk_pie_edge_row(int32_t *, const int32_t *, size_t);
#endif
void swap565(uint16_t *d, const uint16_t *s, size_t n) {
#if MVK_PIE
    if (swapSIMD && !((uintptr_t(d) | uintptr_t(s)) & 15)) {
        size_t b = n / 16;
        if (b)
            mvk_pie_swap(d, s, b);
        d += b * 16;
        s += b * 16;
        n -= b * 16;
    }
#endif
    for (size_t i = 0; i < n; ++i)
        d[i] = __builtin_bswap16(s[i]);
}
// Aligned output, count <= 160; input range constrained by Q28.4 viewport.
void edgeRow(int32_t *d, int32_t a, int32_t step, size_t n, bool pie) {
#if MVK_PIE
    if (pie && !(uintptr_t(d) & 15)) {
        alignas(16) int32_t seed[8] = {a,        a + step, a + 2 * step, a + 3 * step,
                                       4 * step, 4 * step, 4 * step,     4 * step};
        size_t b = n / 4;
        if (b)
            mvk_pie_edge_row(d, seed, b);
        d += b * 4;
        a += int32_t(b * 4) * step;
        n -= b * 4;
    }
#endif
    for (size_t i = 0; i < n; ++i, a += step)
        d[i] = a;
}
bool extraSIMDTest() {
    bool old = swapSIMD;
    swapSIMD = true;
    alignas(16) uint16_t a[96], b[96];
    alignas(16) int32_t e[160], f[160];
    bool ok = true;
    for (unsigned i = 0; i < 96; i++)
        a[i] = uint16_t(i * 7919 + 123);
    for (unsigned off = 0; off < 8; off++)
        for (unsigned n = 0; n < 81; n++) {
            std::fill(b, b + 96, 0xdead);
            swap565(b + off, a + off, n);
            for (unsigned i = 0; i < 96; i++)
                ok &= b[i] == (i >= off && i < off + n ? __builtin_bswap16(a[i]) : 0xdead);
        }
    for (int step = -4096; step <= 4096; step += 1024)
        for (unsigned n = 0; n <= 160; n++) {
            std::fill(e, e + 160, 123);
            std::fill(f, f + 160, 123);
            edgeRow(e, -123456, step, n, false);
            edgeRow(f, -123456, step, n, true);
            ok &= std::memcmp(e, f, sizeof e) == 0;
        }
    swapSIMD = old;
    return ok;
}
}
