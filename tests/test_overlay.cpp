#include "overlay.hpp"
#include <vector>
#include <cassert>
#include <cstdio>
using namespace mvk;
int main() {
    std::vector<uint16_t> f(160 * 128, 0x1234);
    overlayFps(f.data(), 160, 128, 114.66f);
    int white = 0;
    for (auto v : f)
        white += v == 0xFFFF;
    assert(f[100 * 160 + 100] == 0x1234 && f[0] == 0 && white > 40);
    for (int y = 0; y < 14; ++y) {
        for (int x = 0; x < 64; ++x)
            putchar(f[y * 160 + x] == 0xFFFF ? '#' : '.');
        putchar('\n');
    }
    std::vector<uint16_t> t(4 * 4, 7);
    overlayText(t.data(), 4, 4, -3, -3, "88 FPS");
    overlayText(t.data(), 4, 4, 3, 3, "8");
    puts("PASS overlay (clipped draws ok)");
}
