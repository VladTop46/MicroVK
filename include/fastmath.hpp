#pragma once
#include <cmath>
namespace mvk {
// Exact replacements for floor/ceil/lroundf using the integer conversion unit; fall back to libm outside the safe range.
static inline float fastFloor(float x) {
    if (!(std::fabs(x) < 1e9f))
        return std::floor(x);
    float f = float(int(x));
    return f > x ? f - 1.f : f;
}
static inline float fastCeil(float x) {
    if (!(std::fabs(x) < 1e9f))
        return std::ceil(x);
    float f = float(int(x));
    return f < x ? f + 1.f : f;
}
// Same result as lroundf (half away from zero).
static inline int fastRound(float v) {
    if (!(std::fabs(v) < 4194304.f))
        return int(lroundf(v));
    int i = int(v);
    float fr = v - float(i);
    if (fr >= .5f)
        ++i;
    else if (fr <= -.5f)
        --i;
    return i;
}
}
