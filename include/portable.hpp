#pragma once
#include "shader_vm.hpp"
#include "sampler.hpp"
#include <cmath>
namespace mvk { namespace portable {
// Synchronous borrowed-data interface. No native callbacks cross the backend boundary.
// Clip coordinates: +Y up, 0 <= Z <= W; row-major RGB565 readback, top row first.
enum class Shading { MicroSPIR, Textured };
struct Draw {
    VertexBuffer vertices{};
    IndexBuffer indices{};
    Program shader{};
    const float *uniforms = nullptr;
    size_t uniformCount = 0;
    bool depthTest = true;
    Shading shading = Shading::MicroSPIR;
    TextureView texture{};
    SamplerState sampler{};
    FragmentState state{};
    CullMode cull = CullMode::None;
    FrontFace frontFace = FrontFace::CW;
};
inline bool valid(const Draw &d) {
    if (!d.vertices.data || !d.indices.data || !d.vertices.count || d.vertices.count > 65536 ||
        !d.indices.count || d.indices.count % 3 || (d.shading == Shading::MicroSPIR && !d.shader.valid()) || d.uniformCount > 16 ||
        (d.uniformCount && !d.uniforms)) return false;
    for (size_t i=0;i<d.indices.count;++i) if (d.indices.data[i]>=d.vertices.count) return false;
    if (d.shading != Shading::MicroSPIR && d.shading != Shading::Textured) return false;
    if (d.shading == Shading::Textured && !d.texture.valid()) return false;
    if (d.shading == Shading::MicroSPIR) for (size_t i=0;i<d.shader.count;++i) if (d.shader.code[i].op==Op::Const && !std::isfinite(d.shader.code[i].imm)) return false;
    return true;
}
class Backend {
public:
    virtual ~Backend() = default;
    virtual bool clear(Color color) = 0;
    virtual bool draw(const Draw &draw) = 0;
    virtual bool readColor(uint16_t *out, size_t count) = 0;
};
class Software final : public Backend {
    Device device;
    RenderTarget target;
    static Varying vertex(const Vertex &v, const void *) { return {v.position,v.color,v.uv,v.normal}; }
    static Color fragment(const Fragment &f,const void *u) {
        const auto &d=*static_cast<const Draw *>(u);
        return d.shader.run(f,d.uniforms,d.uniformCount);
    }
    static RGBA textured(const Fragment &f,const void *u) {
        const auto &d=*static_cast<const Draw *>(u);
        RGBA c=d.texture.sample(f.uv,d.sampler,0.f);
        return {c.r*f.color.r,c.g*f.color.g,c.b*f.color.b,c.a};
    }
    bool ready() const { return target.width>0 && target.height>0 && target.color && target.depth; }
public:
    explicit Software(RenderTarget t):device(t.width,t.height,t.color,t.depth),target(t) { if(ready()) device.bindRenderTarget(t); }
    bool clear(Color c) override { if(!ready()) return false; device.clear(c); return true; }
    bool draw(const Draw &d) override { return drawBand(d,0,target.height); }
    bool drawBand(const Draw &d,int first,int end) {
        return drawPreparedBand(d,first,end,nullptr,nullptr,false);
    }
    // Shared immutable prepared arrays are owned by the synchronous caller.
    bool drawPreparedBand(const Draw &d,int first,int end,const Varying *varying,const Projected *projected,bool validated) {
        if(!ready() || (!validated && !valid(d)) || first<0 || end>target.height || first>=end || ((d.state.enabled || d.shading==Shading::Textured) && d.state.stencil.enabled && !target.stencil)) return false;
        Pipeline p(vertex,fragment,d.depthTest,false);
        p.cullMode=d.cull; p.frontFace=d.frontFace; p.state=d.state;
        if(d.shading==Shading::Textured) { p.fragmentRGBA=textured; p.state.enabled=true; }
        device.bindPipeline(p);
        device.bindVertexBuffer(d.vertices); device.bindIndexBuffer(d.indices); device.bindUniforms(&d);
        device.optimized=varying!=nullptr; device.bindPrepared(varying); device.bindProjection(projected);
        device.drawBand(first,end); device.bindPrepared(nullptr); device.bindProjection(nullptr); device.bindUniforms(nullptr); return true;
    }
    bool readColor(uint16_t *out,size_t count) override {
        if(!ready() || !out || count!=size_t(target.width)*size_t(target.height)) return false;
        for(size_t i=0;i<count;++i) out[i]=target.color[i];
        return true;
    }
};
}}
