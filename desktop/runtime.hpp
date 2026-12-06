#pragma once
#include "portable_profile.hpp"
#include "thread_pool.hpp"
#include <vector>
#include <algorithm>
#include <chrono>
#include <memory>
#include <stdexcept>
namespace mvk { namespace portable {
struct FrameProfile { double clearMs=0, prepMs=0, rasterMs=0; size_t draws=0,jobs=0; };
// Synchronous, single submitter. Disjoint row jobs retain draw ordering and share read-only preparation.
class Runtime final : public Backend {
    ProfileLimits limits;
    int w,h;
    unsigned workers;
    bool dynamic;
    size_t resident=0, peak=0;
    std::vector<uint16_t> color;
    std::vector<float> depth;
    std::vector<uint8_t> stencil;
    std::vector<Varying> prepared;
    std::vector<Projected> projected;
    std::unique_ptr<ThreadPool> pool;
    FrameProfile prof;
    RenderTarget target() { return {w,h,color.data(),depth.data(),stencil.data()}; }
    using Clock=std::chrono::steady_clock;
    static double elapsed(Clock::time_point t){return std::chrono::duration<double,std::milli>(Clock::now()-t).count();}
    unsigned bands() const {return std::min(unsigned(h),workers*(dynamic?2u:1u));}
public:
    Runtime(ProfileLimits p,int width,int height,unsigned count,bool dynamicBands=true):limits(p),w(width),h(height),workers(count),dynamic(dynamicBands) {
        if(!count || count>p.maxWorkers || count>unsigned(height) || !targetBudget(p,w,h,true,resident))
            throw std::invalid_argument("target or worker count exceeds profile");
        color.resize(size_t(w)*h); depth.resize(color.size()); stencil.resize(color.size()); peak=resident;
        pool.reset(new ThreadPool(workers));
    }
    bool clear(Color c) override {
        prof={}; auto t=Clock::now(); const auto packed=Device::pack(c);
        pool->run(workers,[&](size_t i){size_t a=size_t(w)*(size_t(h)*i/workers),b=size_t(w)*(size_t(h)*(i+1)/workers);
            std::fill(color.begin()+a,color.begin()+b,packed);std::fill(depth.begin()+a,depth.begin()+b,1.f);std::fill(stencil.begin()+a,stencil.begin()+b,0);});
        prof.clearMs=elapsed(t);return true;
    }
    bool draw(const Draw &d) override {
        auto t=Clock::now();size_t bytes;
        if(!drawBudget(limits,d,resident,bytes) || !valid(d)) return false;
        // Account retained scratch capacity; fall back to unprepared rendering if the profile cannot afford new scratch.
        size_t n=d.vertices.count, scratch=std::max(n,prepared.capacity());
        size_t projectedCount=std::max(n,projected.capacity());
        size_t charged=bytes;
        bool cache=charge(charged,scratch,sizeof(Varying),limits.maxBytes)&&charge(charged,projectedCount,sizeof(Projected),limits.maxBytes);
        if(cache){
            if(n>prepared.capacity()){std::vector<Varying> tmp(n);prepared.swap(tmp);}
            if(n>projected.capacity()){std::vector<Projected> tmp(n);projected.swap(tmp);}
            prepared.resize(n);projected.resize(n);
            // Portable vertex stage is currently pass-through. Projection uses the same Device math.
            Device device(w,h,color.data(),depth.data());
            device.bindVertexBuffer(d.vertices);
            for(size_t i=0;i<n;++i){const auto &v=d.vertices.data[i];prepared[i]={v.position,v.color,v.uv,v.normal};}
            device.prepareProjectionRange(prepared.data(),projected.data(),0,n);
            charged=bytes;
            if(!charge(charged,prepared.capacity(),sizeof(Varying),limits.maxBytes)||!charge(charged,projected.capacity(),sizeof(Projected),limits.maxBytes))cache=false;
        }
        if(!cache){std::vector<Varying>().swap(prepared);std::vector<Projected>().swap(projected);charged=bytes;}
        peak=std::max(peak,charged);prof.prepMs+=elapsed(t);t=Clock::now();
        const unsigned jobs=workers==1?1:bands();std::atomic<bool> ok{true};
        pool->run(jobs,[&](size_t i){Software s(target());if(!s.drawPreparedBand(d,int(size_t(h)*i/jobs),int(size_t(h)*(i+1)/jobs),cache?prepared.data():nullptr,cache?projected.data():nullptr,true))ok.store(false,std::memory_order_relaxed);});
        prof.rasterMs+=elapsed(t);++prof.draws;prof.jobs+=jobs;return ok.load();
    }
    bool readColor(uint16_t *out,size_t count) override {
        if(!out || count!=color.size())return false;
        std::copy(color.begin(),color.end(),out);return true;
    }
    const uint16_t *pixels() const { return color.data(); }
    const float *depthPixels() const {return depth.data();}
    const uint8_t *stencilPixels() const {return stencil.data();}
    size_t peakBytes() const {return peak;}
    FrameProfile profile() const {return prof;}
};
}}
