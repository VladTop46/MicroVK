#pragma once
#include "microvk.hpp"
#include <limits>
namespace mvk {
namespace rt {
// Object-space ray. t is a parameter, not distance unless direction is normalized.
struct Ray {
    Vec3 origin, direction;
    float tMin, tMax;
    Ray(Vec3 o = {0, 0, 0}, Vec3 d = {0, 0, 1}, float a = 0.0001f,
        float b = std::numeric_limits<float>::infinity())
        : origin(o), direction(d), tMin(a), tMax(b) {}
};
enum class RayCull : uint8_t { None, Back, Front };
struct Hit {
    float t, u, v;
    uint32_t primitive;
    bool frontFace;
}; // weights: (1-u-v,u,v)
struct Surface {
    Vec3 position, normal, geometricNormal;
    Vec2 uv;
    Color color;
};
struct QueryStats {
    uint64_t rays = 0, boxTests = 0, nodeVisits = 0, triangleTests = 0, hits = 0;
    uint32_t maxStack = 0;
};
struct AABB {
    Vec3 lo, hi;
};
// Preorder: left child is node+1, right child is first. Leaves: first/count index the triangle array.
struct Node {
    AABB bounds;
    uint32_t first, count;
};
struct Triangle {
    Vec3 p, e1, e2;
    uint32_t primitive;
};
static_assert(sizeof(Node) == 32, "BVH node layout");
static_assert(sizeof(Triangle) == 40, "BVH triangle layout");
// Borrowed storage, no heap allocations. Build uses balanced median splits with <=4 primitives per leaf.
class BLAS {
  public:
    static size_t nodeCapacity(size_t triangleCount);
    bool build(VertexBuffer vertices, IndexBuffer indices, Node *nodes, size_t nodeCapacity,
               Triangle *triangles, size_t triangleCapacity);
    void reset() {
        nodes_ = nullptr;
        triangles_ = nullptr;
        vertices_ = {nullptr, 0};
        indices_ = {nullptr, 0};
        nodeCount_ = triangleCount_ = 0;
    }
    bool valid() const {
        return nodes_ != nullptr;
    }
    size_t nodeCount() const {
        return nodeCount_;
    }
    bool bounds(AABB &out) const {
        if (!valid())
            return false;
        out = nodes_[0].bounds;
        return true;
    }
    size_t triangleCount() const {
        return triangleCount_;
    }
    bool closest(const Ray &, Hit &, RayCull cull = RayCull::None,
                 QueryStats *stats = nullptr) const;
    bool occluded(const Ray &, RayCull cull = RayCull::None, QueryStats *stats = nullptr) const;
    // Only pass a hit produced by this BLAS. Original vertex/index arrays must remain alive and unchanged.
    bool surface(const Hit &, Surface &) const;

  private:
    Node *nodes_ = nullptr;
    Triangle *triangles_ = nullptr;
    VertexBuffer vertices_{nullptr, 0};
    IndexBuffer indices_{nullptr, 0};
    size_t nodeCount_ = 0, triangleCount_ = 0;
    uint32_t buildNode(uint32_t first, uint32_t count);
    template <bool Any, bool Profile> bool query(const Ray &, Hit &, RayCull, QueryStats *) const;
};
}
}
