#pragma once
#include "portable.hpp"
#include <string>
namespace mvk { namespace portable {
// Offline compiler frontend; use glslangValidator -V on the emitted source.
// Fixed ABI: locations 0/1/2 = color/UV/normal, 64-byte push constants.
std::string fragmentGLSL(Program p);
const char *vertexGLSL();
}}
