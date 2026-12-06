#include "microspir_glsl.hpp"
#include <cassert>
#include <fstream>
#include <cstdio>
using namespace mvk;
int main(int argc,char **argv){
    uint16_t color[64*64]{},out[64*64]{}; float depth[64*64]{};
    portable::Software backend({64,64,color,depth});
    Vertex v[]={{{-1,-1,.3f,1},{1,0,0},{},{}},{{1,-1,.3f,1},{1,0,0},{},{}},{{0,1,.3f,1},{1,0,0},{},{}}};
    uint16_t idx[]={0,1,2};
    Instr code[]={{Op::Input,0,3,0,0},{Op::Input,1,4,0,0},{Op::Input,2,5,0,0},{Op::Uniform,3,0,0,0},{Op::Mul,0,0,3,0},{Op::Output,0,1,2,0},{Op::End,0,0,0,0}};
    float u=1;
    portable::Draw d{{v,3},{idx,3},{code,7},&u,1,true};
    assert(backend.clear({0,0,0}));assert(backend.draw(d));assert(backend.readColor(out,4096));
    assert(out[32*64+32]==0xf800);unsigned coverage=0;for(auto p:out) coverage+=p!=0;assert(coverage==2048);
    idx[2]=3;assert(!backend.draw(d));idx[2]=2;
    assert(!backend.readColor(out,4095));
    auto src=portable::fragmentGLSL(d.shader);assert(src.find("r0=r0*r3;")!=std::string::npos);assert(src.find("pc.u[0]")!=std::string::npos);
    code[0].a=15;assert(portable::fragmentGLSL(d.shader).empty());code[0].a=3;
    if(argc==2){std::string dir=argv[1];std::ofstream vs(dir+"/portable.vert"),fs(dir+"/portable.frag");vs<<portable::vertexGLSL();fs<<src;if(!vs||!fs)return 1;}
    puts("PASS: portable draw, coverage, readback, validation, GLSL emission");
}
