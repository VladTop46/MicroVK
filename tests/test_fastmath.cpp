#include "fastmath.hpp"
#include <cstdio>
#include <cstdlib>
#include <random>
using namespace mvk;
int main() {
    std::mt19937 g(7);
    std::uniform_real_distribution<float> d(-1000, 1000), e(-5, 5);
    long bad = 0;
    auto chk = [&](float v) {
        if (fastFloor(v) != std::floor(v) || fastCeil(v) != std::ceil(v) ||
            fastRound(v) != int(lroundf(v)))
            ++bad;
    };
    for (int i = 0; i < 5000000; ++i) {
        chk(d(g));
        chk(e(g));
        chk(float(int(d(g))) + 0.5f);
        chk(float(int(d(g))));
    }
    for (float v : {0.f, -0.f, .5f, -.5f, .49999997f, -.49999997f, 1e8f, -1e8f, 4194303.5f,
                    4194304.f, 8388608.f, 3e9f, -3e9f})
        chk(v);
    if (bad) {
        printf("FAIL %ld\n", bad);
        return 1;
    }
    puts("fastmath OK");
}
