#pragma once
#include "rt_pipeline.hpp"
#include <algorithm>
#include <cmath>
namespace mvk {
namespace rt {
// Perspective camera with orthogonal unit forward and per-pixel right/up vectors.
struct HybridCamera {
    Vec3 origin, right, up, forward;
    int width, height;
    float nearZ = .1f, farZ = 20.f;
};
struct VisibilityPrimitive {
    uint32_t instance, primitive;
};
// Expanded triangle vertices carry a constant primitive ID and two barycentric weights.
// Storage is caller owned. ID zero is reserved for background.
inline bool appendVisibilityMesh(VertexBuffer vb, IndexBuffer ib, const Affine &transform,
                                 uint32_t instance, Vertex *vertices, uint16_t *indices,
                                 VisibilityPrimitive *primitives, size_t capacity, size_t &count) {
    if (!vb.data || !ib.data || !vertices || !indices || !primitives || ib.count % 3 ||
        count > capacity || ib.count / 3 > capacity - count || count + ib.count / 3 > 21845)
        return false;
    for (size_t i = 0; i < ib.count; i++)
        if (ib.data[i] >= vb.count)
            return false;
    for (size_t i = 0; i < ib.count / 3; i++) {
        size_t id = count + i;
        primitives[id] = {instance, uint32_t(i)};
        for (int k = 0; k < 3; k++) {
            auto p = vb.data[ib.data[i * 3 + k]].position;
            Vec3 w = transform.point({p.x, p.y, p.z});
            vertices[id * 3 + k] = {{w.x, w.y, w.z, 1},
                                    {float(id + 1), float(k == 1), float(k == 2)},
                                    {0, 0},
                                    {0, 0, 0}};
            indices[id * 3 + k] = uint16_t(id * 3 + k);
        }
    }
    count += ib.count / 3;
    return true;
}
inline float hybridDot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
struct VisibilityUniforms {
    const HybridCamera *camera;
    uint32_t *bary;
    Vec3 clipRight, clipUp;
    float zScale;
    const Texture *texture;
    unsigned material;
    bool flip;
};
inline Vec4 visibilityPosition(const Vertex &v, const void *ptr) {
    const auto &u = *static_cast<const VisibilityUniforms *>(ptr);
    const auto &c = *u.camera;
    Vec3 d{v.position.x - c.origin.x, v.position.y - c.origin.y, v.position.z - c.origin.z};
    float z = hybridDot(d, c.forward);
    return {hybridDot(d, u.clipRight), hybridDot(d, u.clipUp), (z - c.nearZ) * u.zScale, z};
}
inline Varying visibilityVS(const Vertex &v, const void *ptr) {
    return {visibilityPosition(v, ptr), v.color, v.uv, v.normal};
}
inline Color visibilityDummy(const Fragment &, const void *) {
    return {0, 0, 0};
}
inline uint16_t visibilityFS(const Fragment &f, const void *ptr) {
    auto &u = *static_cast<const VisibilityUniforms *>(ptr);
    auto q = [](float x) { return uint32_t(std::max(0.f, std::min(1.f, x)) * 65535.f + .5f); };
    u.bary[int(f.y) * u.camera->width + int(f.x)] = q(f.color.g) | (q(f.color.b) << 16);
    return uint16_t(f.color.r + .5f);
}
// Each band owns its pixels; depth/ID buffers must be cleared before drawing.
inline bool rasterVisibilityBand(const HybridCamera &c, VertexBuffer vb, IndexBuffer ib,
                                 RenderTarget target, uint32_t *bary, int first, int end) {
    if (!target.color || !target.depth || !bary || !vb.data || !ib.data || target.width <= 0 ||
        target.height <= 0 || c.width != target.width || c.height != target.height || first < 0 ||
        end < first || end > target.height || !(c.nearZ > 0 && c.farZ > c.nearZ))
        return false;
    const float rr = hybridDot(c.right, c.right), uu = hybridDot(c.up, c.up);
    if (!(rr > 0 && uu > 0))
        return false;
    const float xs = 2.f / (c.width * rr), ys = 2.f / (c.height * uu);
    Device dev(target.width, target.height, target.color, target.depth);
    dev.optimized = true;
    dev.fixedEdges = false; // avoid fixed-point edge quantization in the visibility pass
    VisibilityUniforms u{&c,
                         bary,
                         {c.right.x * xs, c.right.y * xs, c.right.z * xs},
                         {c.up.x * ys, c.up.y * ys, c.up.z * ys},
                         c.farZ / (c.farZ - c.nearZ)};
    Pipeline p(visibilityVS, visibilityDummy, true, false);
    p.attributes = AttrColor;
    p.fragment565 = visibilityFS;
    p.cullMode = CullMode::None;
    dev.bindPipeline(p);
    dev.bindUniforms(&u);
    dev.bindVertexBuffer(vb);
    dev.bindIndexBuffer(ib);
    dev.drawBand(first, end);
    return true;
}
inline VisibilityUniforms visibilityUniforms(const HybridCamera &c, uint32_t *bary) {
    float xs = 2.f / (c.width * hybridDot(c.right, c.right)),
          ys = 2.f / (c.height * hybridDot(c.up, c.up));
    return {&c,
            bary,
            {c.right.x * xs, c.right.y * xs, c.right.z * xs},
            {c.up.x * ys, c.up.y * ys, c.up.z * ys},
            c.farZ / (c.farZ - c.nearZ)};
}
inline void bindVisibilityPass(Device &d, VertexBuffer vb, IndexBuffer ib,
                               const VisibilityUniforms &u, bool fixed = false, uint32_t base = 0,
                               CullMode cull = CullMode::None) {
    Pipeline p(visibilityVS, visibilityDummy, true, false);
    p.attributes = AttrColor;
    p.fragment565 = visibilityFS;
    p.positionVertex = visibilityPosition;
    p.cullMode = cull;
    p.primitiveColor = true;
    p.primitiveBase = base;
    d.optimized = true;
    d.fixedEdges = fixed;
    d.bindPipeline(p);
    d.bindUniforms(&u);
    d.bindVertexBuffer(vb);
    d.bindIndexBuffer(ib);
}
inline Color directUnlitFS(const Fragment &f, const void *ptr) {
    const auto &u = *static_cast<const VisibilityUniforms *>(ptr);
    if (u.material == 0 && u.texture)
        return u.texture->sample({f.uv.x, u.flip ? 1.f - f.uv.y : f.uv.y});
    if (u.material == 1) {
        int parity = (int(floorf(f.uv.x * 2.f)) + int(floorf(f.uv.y * 2.f))) & 1;
        float b = parity ? .15f : .42f;
        return {b, b, b};
    }
    return {.83f, .65f, .35f};
}
inline void bindDirectUnlitPass(Device &d, VertexBuffer vb, IndexBuffer ib,
                                const VisibilityUniforms &u, bool fixed,
                                CullMode cull = CullMode::None) {
    Pipeline p(visibilityVS, directUnlitFS, true, false);
    p.positionVertex = visibilityPosition;
    p.attributes = AttrUV;
    p.cullMode = cull;
    if (u.material == 0 && u.texture) {
        p.texture565 = u.texture;
        p.textureFlipV = u.flip;
    }
    d.optimized = true;
    d.fixedEdges = fixed;
    d.bindPipeline(p);
    d.bindUniforms(&u);
    d.bindVertexBuffer(vb);
    d.bindIndexBuffer(ib);
}
// After direct rasterization only the uncovered pixels need the background shader.
inline void shadeRasterBackground(const RayPipeline &p, RenderTarget t, int first, int end,
                                  const uint16_t *background = nullptr) {
    for (int y = first; y < end; y++)
        for (int x = 0; x < t.width; x++) {
            size_t i = size_t(y) * t.width + x;
            if (t.depth[i] >= 1.f)
                t.color[i] =
                    background
                        ? background[i]
                        : (p.miss && p.raygen
                               ? Device::pack(p.miss(
                                     p.raygen({x, y, t.width, t.height}, p.uniforms), p.uniforms))
                               : 0);
        }
}
// Shade only the winning fragment. No primary BVH query: the raster ID + barycentrics identify the exact triangle.
inline bool shadeVisibilityBand(const TLAS &scene, const RayPipeline &p, RenderTarget target,
                                const uint32_t *bary, const VisibilityPrimitive *primitives,
                                size_t count, int first, int end, SceneStats *stats = nullptr,
                                const uint16_t *background = nullptr) {
    if (!scene.valid() || !p.raygen || !p.closestHit || !p.maxDepth || p.maxDepth > 4 ||
        !target.color || !bary || !primitives || target.width <= 0 || target.height <= 0 ||
        first < 0 || end < first || end > target.height)
        return false;
    TraceContext ctx{scene, p, 1, stats};
    for (int y = first; y < end; y++)
        for (int x = 0; x < target.width; x++) {
            size_t i = size_t(y) * target.width + x;
            uint16_t id = target.color[i];
            if (!id && background) {
                target.color[i] = background[i];
                continue;
            }
            Ray r = p.raygen({x, y, target.width, target.height}, p.uniforms);
            Color col = {0, 0, 0};
            if (id && id <= count) {
                auto pr = primitives[id - 1];
                float u = float(bary[i] & 65535) / 65535.f, v = float(bary[i] >> 16) / 65535.f;
                if (u + v > 1.f)
                    v = 1.f - u;
                SceneHit h{{0, u, v, pr.primitive, true}, pr.instance};
                Surface s{};
                if (scene.surface(h, s)) {
                    h.local.frontFace = hybridDot(r.direction, s.geometricNormal) < 0;
                    float dd = hybridDot(r.direction, r.direction);
                    if (dd > 0)
                        h.local.t = hybridDot({s.position.x - r.origin.x, s.position.y - r.origin.y,
                                               s.position.z - r.origin.z},
                                              r.direction) /
                                    dd;
                    col = p.closestHit(r, h, s, ctx, p.uniforms);
                }
            } else if (p.miss)
                col = p.miss(r, p.uniforms);
            target.color[i] = Device::pack(col);
        }
    return true;
}
}
}
