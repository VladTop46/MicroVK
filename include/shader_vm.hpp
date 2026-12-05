#pragma once
#include "microvk.hpp"
namespace mvk {
// Scalar register ISA. All registers start at zero. No jumps in v1.
enum class Op : uint8_t {
    Const,
    Input,
    Uniform,
    Add,
    Sub,
    Mul,
    Div,
    Sin,
    Cos,
    Min,
    Max,
    Abs,
    Output,
    End
};
struct Instr {
    Op op;
    uint8_t d, a, b;
    float imm;
};
struct Program {
    const Instr *code;
    size_t count;
    bool valid() const;
    Color run(const Fragment &f, const float *uniforms, size_t n) const;
};
}
