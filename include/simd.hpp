#pragma once
#include <stddef.h>
#include <stdint.h>
namespace mvk {
extern bool simdEnabled;
void fill16(uint16_t *, size_t, uint16_t);
void fillDepth(float *, size_t);
bool simdTest();
}
namespace mvk {
extern bool swapSIMD, edgeSIMD, incrementalUV;
void swap565(uint16_t *, const uint16_t *, size_t);
void edgeRow(int32_t *, int32_t, int32_t, size_t, bool);
bool extraSIMDTest();
}
