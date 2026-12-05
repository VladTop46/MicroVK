#include "shader_vm.hpp"
#include <cassert>
#include <cstdio>
using namespace mvk;
int main() {
    Instr code[] = {{Op::Input, 0, 3, 0, 0},
                    {Op::Uniform, 1, 0, 0, 0},
                    {Op::Mul, 2, 0, 1, 0},
                    {Op::Output, 2, 0, 1, 0},
                    {Op::End, 0, 0, 0, 0}};
    Program p{code, 5};
    assert(p.valid());
    Fragment f{};
    f.color.r = .5f;
    float u = .25f;
    auto c = p.run(f, &u, 1);
    assert(c.r == .125f && c.g == .5f && c.b == .25f);
    code[0].a = 15;
    assert(!p.valid());
    assert(p.run(f, &u, 1).r == 1);
    puts("PASS: shader VM arithmetic, inputs, uniforms, validation");
}
