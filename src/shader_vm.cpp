#include "shader_vm.hpp"
namespace mvk {
bool Program::valid() const {
    if (!code || !count || count > 128)
        return false;
    bool output = false;
    for (size_t i = 0; i < count; i++) {
        auto q = code[i];
        if (q.d >= 16 || q.a >= 16 || q.b >= 16 || unsigned(q.op) > unsigned(Op::End))
            return false;
        if (q.op == Op::Input && q.a >= 11)
            return false;
        if (q.op == Op::Output)
            output = true;
        if (q.op == Op::End)
            return output && i + 1 == count;
    }
    return false;
}
Color Program::run(const Fragment &f, const float *u, size_t n) const {
    float r[16] = {};
    const float in[] = {f.x,    f.y,    f.depth,    f.color.r,  f.color.g, f.color.b,
                        f.uv.x, f.uv.y, f.normal.x, f.normal.y, f.normal.z};
    Color out{1, 0, 1};
    if (!code || count > 128)
        return out;
    for (size_t i = 0; i < count; i++) {
        const auto q = code[i];
        if (q.d >= 16 || q.a >= 16 || q.b >= 16)
            return {1, 0, 1};
        float a = r[q.a], b = r[q.b];
        switch (q.op) {
        case Op::Const:
            r[q.d] = q.imm;
            break;
        case Op::Input:
            if (q.a >= 11)
                return {1, 0, 1};
            r[q.d] = in[q.a];
            break;
        case Op::Uniform:
            r[q.d] = (u && q.a < n) ? u[q.a] : 0;
            break;
        case Op::Add:
            r[q.d] = a + b;
            break;
        case Op::Sub:
            r[q.d] = a - b;
            break;
        case Op::Mul:
            r[q.d] = a * b;
            break;
        case Op::Div:
            r[q.d] = b != 0 ? a / b : 0;
            break;
        case Op::Sin:
            r[q.d] = sinf(a);
            break;
        case Op::Cos:
            r[q.d] = cosf(a);
            break;
        case Op::Min:
            r[q.d] = fminf(a, b);
            break;
        case Op::Max:
            r[q.d] = fmaxf(a, b);
            break;
        case Op::Abs:
            r[q.d] = fabsf(a);
            break;
        case Op::Output:
            out = {r[q.d], a, b};
            break;
        case Op::End:
            return out;
        default:
            return {1, 0, 1};
        }
    }
    return {1, 0, 1};
}
}
