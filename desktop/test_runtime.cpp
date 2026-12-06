#include "runtime.hpp"
#include <cassert>
#include <cstdio>
using namespace mvk;
using namespace mvk::portable;
int main(){
    const auto p=ProfileLimits::esp32s3(); size_t n;
    assert(targetBudget(p,160,128,true,n)&&n==143360);
    assert(!targetBudget(p,161,128,true,n));
    bool rejected=false;try{Runtime invalid(p,160,128,3);}catch(const std::invalid_argument&){rejected=true;}assert(rejected);
    Runtime a(p,160,128,1),b(p,160,128,2);
    Vertex v[]={{{-1,-1,.3f,1},{1,1,1},{0,1},{}},{{1,-1,.3f,1},{1,1,1},{1,1},{}},{{0,1,.3f,1},{1,1,1},{.5f,0},{}}};
    uint16_t indices[]={0,1,2}; uint16_t tex[]={0xf800,0x07e0,0x001f,0xffff};uint8_t alpha[]={0,255,255,255};
    MipLevel l{{tex,2,2},alpha}; Draw d{};d.vertices={v,3};d.indices={indices,3};d.shading=Shading::Textured;d.texture={&l,1};d.state.enabled=true;d.state.alphaTest=true;
    assert(a.clear({0,0,0})&&b.clear({0,0,0}));assert(a.draw(d)&&b.draw(d));
    size_t nonzero=0;for(int i=0;i<160*128;++i){assert(a.pixels()[i]==b.pixels()[i]);nonzero+=a.pixels()[i]!=0;}assert(nonzero>0&&nonzero<10240);
    assert(a.peakBytes()==143360+3*48+3*2+4*3+3*sizeof(Varying)+3*sizeof(Projected));
    l.color.width=257;assert(!a.draw(d));l.color.width=2;
    assert(!drawBudget(p,d,p.maxBytes,n));
    indices[2]=3;assert(!a.draw(d));indices[2]=2;
    // Native supports resolutions and worker counts beyond strict.
    Runtime c(ProfileLimits::native(),320,240,3);assert(c.clear({0,0,0})&&c.draw(d));
    // Compare the old unprepared path against cached dynamic and static jobs, including depth/stencil and clipping.
    Runtime dyn(ProfileLimits::native(),96,72,4),stat(ProfileLimits::native(),96,72,4,false);
    std::vector<uint16_t> refColor(96*72);std::vector<float> refDepth(96*72);std::vector<uint8_t> refStencil(96*72);
    Software ref({96,72,refColor.data(),refDepth.data(),refStencil.data()});
    d.state.alphaTest=false; v[0].position.x=-1.3f;
    for(int frame=0;frame<12;++frame){
        assert(ref.clear({.1f,.2f,.3f})&&dyn.clear({.1f,.2f,.3f})&&stat.clear({.1f,.2f,.3f}));
        for(int k=0;k<8;++k){v[1].position.z=.1f+.08f*k;v[2].position.x=.03f*frame;assert(ref.draw(d)&&dyn.draw(d)&&stat.draw(d));}
        for(size_t i=0;i<refColor.size();++i){assert(refColor[i]==dyn.pixels()[i]&&refColor[i]==stat.pixels()[i]);assert(std::abs(refDepth[i]-dyn.depthPixels()[i])<1e-5f);assert(refStencil[i]==dyn.stencilPixels()[i]);}
        assert(dyn.profile().draws==8&&dyn.profile().jobs==64);
    }
    ThreadPool pool(4);std::atomic<int> tasks{0};for(int i=0;i<100;++i)pool.run(17,[&](size_t){++tasks;});assert(tasks==1700);
    bool caught=false;try{pool.run(17,[](size_t i){if(i==2)throw std::runtime_error("test");});}catch(const std::runtime_error&){caught=true;}assert(caught);pool.run(8,[&](size_t){++tasks;});assert(tasks==1708);
    puts("PASS: limits, alpha test, 1/2 worker identical framebuffer, logical accounting, native mode");
}
