#pragma once
#include "raytrace.hpp"
namespace mvk {
namespace rt {
// Row-major affine transform: p' = M*p + translation.
struct Affine {
    float m[3][4];
    Affine() : m{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}} {}
    Vec3 point(Vec3) const;
    Vec3 vector(Vec3) const;
    bool inverse(Affine &) const;
};
struct Instance {
    const BLAS *mesh = nullptr;
    Affine transform;
    uint32_t mask = ~0u;
    uint32_t material = 0;
};
struct InstanceData {
    Instance instance;
    Affine inverse;
    AABB bounds;
    bool mirrored;
};
struct SceneHit {
    Hit local;
    uint32_t instance;
};
struct SceneStats {
    QueryStats blas;
    uint64_t rays = 0, boxTests = 0, instanceTests = 0;
};
// Caller-owned arrays; build copies descriptors, borrows BLAS. Immutable while tracing.
class TLAS {
  public:
    static size_t nodeCapacity(size_t n) {
        return n && n <= 0x3fffffffu ? 2 * n - 1 : 0;
    }
    bool build(const Instance *, size_t, InstanceData *, size_t, Node *, size_t, uint32_t *,
               size_t);
    bool valid() const {
        return nodes_ != nullptr;
    }
    void reset() {
        nodes_ = nullptr;
        data_ = nullptr;
        order_ = nullptr;
        count_ = used_ = 0;
    }
    bool closest(const Ray &, SceneHit &, RayCull = RayCull::None, uint32_t mask = ~0u,
                 SceneStats * = nullptr) const;
    bool occluded(const Ray &, RayCull = RayCull::None, uint32_t mask = ~0u,
                  SceneStats * = nullptr) const;
    bool surface(const SceneHit &, Surface &) const;
    const Instance *instance(uint32_t i) const {
        return valid() && i < count_ ? &data_[i].instance : nullptr;
    }
    size_t nodeCount() const {
        return used_;
    }

  private:
    Node *nodes_ = nullptr;
    InstanceData *data_ = nullptr;
    uint32_t *order_ = nullptr;
    size_t count_ = 0, used_ = 0;
    uint32_t buildNode(uint32_t, uint32_t);
    template <bool Any, bool Profile>
    bool query(const Ray &, SceneHit &, RayCull, uint32_t, SceneStats *) const;
};
struct Launch {
    int x, y, width, height;
};
struct TraceContext;
using RayGen = Ray (*)(const Launch &, const void *);
using ClosestHit = Color (*)(const Ray &, const SceneHit &, const Surface &, const TraceContext &,
                             const void *);
using Miss = Color (*)(const Ray &, const void *);
struct RayPipeline {
    RayGen raygen = nullptr;
    ClosestHit closestHit = nullptr;
    Miss miss = nullptr;
    const void *uniforms = nullptr;
    unsigned maxDepth = 1;
    RayCull cull = RayCull::None;
    uint32_t mask = ~0u;
};
struct TraceContext {
    const TLAS &scene;
    const RayPipeline &pipeline;
    unsigned depth;
    SceneStats *stats;
    Color trace(const Ray &) const;
    bool occluded(const Ray &r, uint32_t mask = ~0u) const {
        return scene.occluded(r, RayCull::None, mask, stats);
    }
};
// Disjoint bands can run concurrently; no allocations. RGB565 output only.
bool traceBand(const TLAS &, const RayPipeline &, RenderTarget, int first, int end,
               SceneStats * = nullptr);
}
}
