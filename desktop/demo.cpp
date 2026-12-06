#include "runtime.hpp"
#include <chrono>
#include <iostream>
#include <fstream>
#include <string>
#include <cmath>
#ifdef MVK_HAVE_SDL3
#include "sdl3_display.hpp"
#endif
using namespace mvk;
using namespace mvk::portable;
static void ppm(const char *path,const uint16_t *p,int w,int h) {
    std::ofstream f(path,std::ios::binary);f<<"P6\n"<<w<<" "<<h<<"\n255\n";
    for(int i=0;i<w*h;++i){auto x=p[i];char rgb[]={char((x>>11)*255/31),char(((x>>5)&63)*255/63),char((x&31)*255/31)};f.write(rgb,3);}
    if(!f)throw std::runtime_error("PPM write failed");
}
int main(int argc,char **argv) { try {
    bool strict=false,headless=false,dynamic=true; std::string scene="cube"; int w=0,h=0,scale=0,frames=0; unsigned threads=0; const char *output="preview.ppm";
    for(int i=1;i<argc;++i){std::string a=argv[i];auto next=[&](){if(++i>=argc)throw std::invalid_argument("missing option value");return argv[i];};
        if(a=="--profile"){std::string p=next();if(p!="native"&&p!="esp32s3")throw std::invalid_argument("unknown profile");strict=p=="esp32s3";}
        else if(a=="--scene")scene=next();else if(a=="--static-bands")dynamic=false;else if(a=="--width")w=std::stoi(next());else if(a=="--height")h=std::stoi(next());else if(a=="--scale")scale=std::stoi(next());else if(a=="--threads"){int n=std::stoi(next());if(n<1||n>128)throw std::invalid_argument("threads must be 1..128");threads=unsigned(n);}else if(a=="--frames")frames=std::stoi(next());else if(a=="--headless")headless=true;else if(a=="--output")output=next();else throw std::invalid_argument("unknown option: "+a);
    }
    if(!w)w=strict?160:640;if(!h)h=strict?128:480;if(!scale)scale=strict?5:1;if(!threads)threads=strict?2:std::max(1u,std::min(12u,std::thread::hardware_concurrency()));
    if(scale<1||scale>16||frames<0||w<1||h<1||w>8192||h>8192)throw std::invalid_argument("invalid dimensions/scale/frames");
    Runtime runtime(strict?ProfileLimits::esp32s3():ProfileLimits::native(),w,h,threads,dynamic);
    std::cout<<"MicroVK software | "<<(strict?"ESP32 Strict":"Native")<<" | "<<w<<"x"<<h<<" | workers "<<threads<<"\n";
#ifndef MVK_HAVE_SDL3
    if(!headless)throw std::runtime_error("built without SDL3; use --headless");
#else
    std::unique_ptr<SDL3Display> display; if(!headless)display.reset(new SDL3Display(w,h,scale));
#endif
    uint16_t tex[64*64];for(int y=0;y<64;++y)for(int x=0;x<64;++x)tex[y*64+x]=((x/8+y/8)&1)?0xfde0:0x249f;
    MipLevel level{{tex,64,64},nullptr};
    // Six independent faces, consistent winding; clip-space CPU transform is intentional.
    const float corners[8][3]={{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
    const int faces[6][4]={{0,1,2,3},{5,4,7,6},{4,0,3,7},{1,5,6,2},{3,2,6,7},{4,5,1,0}};
    Vertex v[24]{};uint16_t idx[36];for(int f=0;f<6;++f){int b=f*4,j=f*6;uint16_t q[]={uint16_t(b),uint16_t(b+1),uint16_t(b+2),uint16_t(b),uint16_t(b+2),uint16_t(b+3)};std::copy(q,q+6,idx+j);}
    Draw d{};d.vertices={v,24};d.indices={idx,36};d.shading=Shading::Textured;d.texture={&level,1};d.sampler.u=d.sampler.v=AddressMode::ClampToEdge;
    if(scene!="cube"&&scene!="geometry"&&scene!="drawcalls"&&scene!="fillrate"&&scene!="overdraw"&&scene!="texture")throw std::invalid_argument("unknown scene");
    std::vector<Vertex> stressV;std::vector<uint16_t> stressI;
    auto quad=[&](float x,float y,float dx,float dy,float z,float uv){
        uint16_t b=uint16_t(stressV.size());
        stressV.push_back({{x,y,z,1},{1,1,1},{0,0},{}});stressV.push_back({{x+dx,y,z,1},{1,1,1},{uv,0},{}});
        stressV.push_back({{x+dx,y+dy,z,1},{1,1,1},{uv,uv},{}});stressV.push_back({{x,y+dy,z,1},{1,1,1},{0,uv},{}});
        uint16_t q[]={b,uint16_t(b+1),uint16_t(b+2),b,uint16_t(b+2),uint16_t(b+3)};stressI.insert(stressI.end(),q,q+6);
    };
    if(scene=="geometry"||scene=="drawcalls"){int grid=scene=="geometry"?64:16;for(int y=0;y<grid;++y)for(int x=0;x<grid;++x)quad(-1+2.f*x/grid,-1+2.f*y/grid,1.8f/grid,1.8f/grid,.5f,1);}
    if(scene=="fillrate"||scene=="texture")quad(-1,-1,2,2,.5f,scene=="texture"?32:1);
    if(scene=="overdraw")for(int i=0;i<8;++i)quad(-1,-1,2,2,.9f-i*.1f,1);
    std::vector<uint16_t> bigTex; MipLevel bigLevel{};
    if(scene=="texture"){int side=strict?256:1024;bigTex.resize(size_t(side)*side);for(size_t i=0;i<bigTex.size();++i)bigTex[i]=uint16_t((i*2654435761u)>>16);bigLevel={{bigTex.data(),side,side},nullptr};}
    std::cout<<"scene "<<scene<<" | bands "<<(dynamic?"dynamic":"static")<<"\n";
    double clearTotal=0,prepTotal=0,rasterTotal=0;size_t drawCount=0,jobCount=0;
    int n=0;if(headless&&!frames)frames=120;bool quit=false;double total=0;auto start=std::chrono::steady_clock::now(),report=start;int last=0;
    while(!quit&&(!frames||n<frames)){
#ifdef MVK_HAVE_SDL3
        if(display&&display->quitRequested())break;
#endif
        float a=headless?n*.025f:std::chrono::duration<float>(std::chrono::steady_clock::now()-start).count();
        for(int f=0;f<6;++f)for(int j=0;j<4;++j){auto &p=corners[faces[f][j]];float x=p[0]*cosf(a)+p[2]*sinf(a),z=-p[0]*sinf(a)+p[2]*cosf(a);float y=p[1]*.94f-z*.342f;z=p[1]*.342f+z*.94f+4.5f;float l=1.f-f*.075f;v[f*4+j]={{x*1.6f*h/w,y*1.6f,z-.2f,z},{l,l,l},{float(j==1||j==2),float(j>=2)}, {}};}
        auto t=std::chrono::steady_clock::now();if(!runtime.clear({.06f,.08f,.12f}))throw std::runtime_error("clear failed");
        if(scene=="cube"){if(!runtime.draw(d))throw std::runtime_error("draw rejected");}
        else {Draw sd=d;sd.vertices={stressV.data(),stressV.size()};sd.indices={stressI.data(),stressI.size()};
            if(scene=="texture"){sd.texture={&bigLevel,1};sd.sampler.u=sd.sampler.v=AddressMode::Repeat;}
            if(scene=="drawcalls"){for(size_t i=0;i<stressI.size();i+=6){uint16_t local[]={0,1,2,0,2,3};sd.vertices={stressV.data()+i/6*4,4};sd.indices={local,6};if(!runtime.draw(sd))throw std::runtime_error("draw rejected");}}
            else if(!runtime.draw(sd))throw std::runtime_error("draw rejected");}
        auto prof=runtime.profile();clearTotal+=prof.clearMs;prepTotal+=prof.prepMs;rasterTotal+=prof.rasterMs;drawCount+=prof.draws;jobCount+=prof.jobs;auto now=std::chrono::steady_clock::now();total+=std::chrono::duration<double>(now-t).count();++n;
#ifdef MVK_HAVE_SDL3
        if(display)display->present(runtime.pixels());
#endif
        if(std::chrono::duration<double>(now-report).count()>=1){std::cout<<"FPS "<<(n-last)/std::chrono::duration<double>(now-report).count()<<" | render avg "<<1000*total/n<<" ms | logical peak "<<runtime.peakBytes()<<" bytes\n";report=now;last=n;}
    }
    if(headless)ppm(output,runtime.pixels(),w,h);std::cout<<"frames "<<n<<" | render avg "<<(n?1000*total/n:0)<<" ms | logical peak "<<runtime.peakBytes()<<" bytes\n";
    if(n)std::cout<<"profile avg ms | clear "<<clearTotal/n<<" | prep "<<prepTotal/n<<" | raster+sync "<<rasterTotal/n<<" | draws/frame "<<double(drawCount)/n<<" | jobs/frame "<<double(jobCount)/n<<"\n";
    return 0;
} catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 1;} }
