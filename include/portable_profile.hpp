#pragma once
#include "portable.hpp"
#include <limits>
namespace mvk { namespace portable {
// Conservative engineering policy, not hardware emulation. Bytes are logical target allocations.
struct ProfileLimits {
    int maxWidth, maxHeight, maxTexture;
    size_t maxBytes, maxVertices, maxIndices, maxInstructions;
    unsigned maxWorkers;
    static ProfileLimits native() { return {32767,32767,32767, size_t(-1),65536,size_t(-1),128,~0u}; }
    static ProfileLimits esp32s3() { return {160,128,256,6u*1024*1024,65536,196608,128,2}; }
};
inline bool charge(size_t &used,size_t count,size_t stride,size_t limit) {
    if(used>limit || (stride && count>(limit-used)/stride)) return false;
    used+=count*stride; return true;
}
inline bool targetBudget(const ProfileLimits &p,int w,int h,bool stencil,size_t &bytes) {
    bytes=0;
    return w>0 && h>0 && w<=p.maxWidth && h<=p.maxHeight &&
        charge(bytes,size_t(w)*h,stencil?7:6,p.maxBytes);
}
inline bool drawBudget(const ProfileLimits &p,const Draw &d,size_t resident,size_t &bytes) {
    bytes=resident;
    if(d.vertices.count>p.maxVertices || d.indices.count>p.maxIndices ||
       (d.shading==Shading::MicroSPIR && d.shader.count>p.maxInstructions)) return false;
    if(!charge(bytes,d.vertices.count,48,p.maxBytes) || !charge(bytes,d.indices.count,2,p.maxBytes) ||
       !charge(bytes,d.uniformCount,4,p.maxBytes)) return false;
    if(d.shading==Shading::MicroSPIR) return charge(bytes,d.shader.count,8,p.maxBytes);
    if(d.shading!=Shading::Textured || !d.texture.valid()) return false;
    for(size_t i=0;i<d.texture.count;++i) {
        const auto &l=d.texture.levels[i];
        if(l.color.width>p.maxTexture || l.color.height>p.maxTexture ||
           !charge(bytes,size_t(l.color.width)*l.color.height,l.alpha?3:2,p.maxBytes)) return false;
    }
    return true;
}
}}
