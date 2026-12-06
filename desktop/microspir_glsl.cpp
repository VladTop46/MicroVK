#include "microspir_glsl.hpp"
#include <sstream>
#include <iomanip>
#include <locale>
namespace mvk { namespace portable {
const char *vertexGLSL() { return R"(#version 450
layout(location=0) in vec4 position;
layout(location=1) in vec3 color;
layout(location=2) in vec2 uv;
layout(location=3) in vec3 normal;
layout(location=0) out vec3 vColor;
layout(location=1) out vec2 vUV;
layout(location=2) out vec3 vNormal;
void main(){ gl_Position=vec4(position.x,-position.y,position.z,position.w); vColor=color; vUV=uv; vNormal=normal; }
)"; }
std::string fragmentGLSL(Program p) {
    if(!p.valid()) return {};
    std::ostringstream s; s.imbue(std::locale::classic());
    s << "#version 450\nlayout(location=0) in vec3 vColor;\nlayout(location=1) in vec2 vUV;\nlayout(location=2) in vec3 vNormal;\nlayout(location=0) out vec4 result;\nlayout(push_constant) uniform Params { float u[16]; } pc;\nvoid main(){\n";
    for(int i=0;i<16;++i) s<<"float r"<<i<<"=0.0;\n";
    s<<"vec3 outColor=vec3(1,0,1);\n";
    const char *inputs[]={"gl_FragCoord.x","gl_FragCoord.y","gl_FragCoord.z","vColor.r","vColor.g","vColor.b","vUV.x","vUV.y","vNormal.x","vNormal.y","vNormal.z"};
    for(size_t i=0;i<p.count;++i){
        const auto q=p.code[i]; const std::string d="r"+std::to_string(q.d),a="r"+std::to_string(q.a),b="r"+std::to_string(q.b); std::string expr;
        switch(q.op){
        case Op::Const: {if(!std::isfinite(q.imm)) return {}; std::ostringstream f; f.imbue(std::locale::classic()); f<<std::scientific<<std::setprecision(9)<<q.imm; expr=f.str();break;}
        case Op::Input: expr=inputs[q.a];break;
        case Op::Uniform: expr="pc.u["+std::to_string(q.a)+"]";break;
        case Op::Add: expr=a+"+"+b;break;
        case Op::Sub: expr=a+"-"+b;break;
        case Op::Mul: expr=a+"*"+b;break;
        case Op::Div: expr="("+b+"!=0.0 ? "+a+"/"+b+" : 0.0)";break;
        case Op::Sin: expr="sin("+a+")";break;
        case Op::Cos: expr="cos("+a+")";break;
        case Op::Min: expr="min("+a+","+b+")";break;
        case Op::Max: expr="max("+a+","+b+")";break;
        case Op::Abs: expr="abs("+a+")";break;
        case Op::Output: s<<"outColor=vec3("<<d<<","<<a<<","<<b<<");\n";continue;
        case Op::End: s<<"result=vec4(clamp(outColor,0.0,1.0),1.0);\n}\n";continue;
        }
        s<<d<<"="<<expr<<";\n";
    }
    return s.str();
}
}}
