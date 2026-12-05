#pragma once
#include "rt_pipeline.hpp"
#include <cmath>
namespace mvk {
namespace rt {
namespace demo {
// Application-level native shaders; independent of Arduino and raster state.
inline Vec3 add(Vec3 a, Vec3 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
inline Vec3 mul(Vec3 a, float b) {
    return {a.x * b, a.y * b, a.z * b};
}
inline float dot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline Vec3 unit(Vec3 a) {
    float q = dot(a, a);
    return q > 0 ? mul(a, 1.f / sqrtf(q)) : Vec3{0, 0, 0};
}
inline float clamp(float x) {
    return fminf(1.f, fmaxf(0.f, x));
}
inline float fresnel(float f0, float cosTheta) {
    float x = 1.f - clamp(cosTheta), x2 = x * x;
    return f0 + (1.f - f0) * x2 * x2 * x;
}
inline Vec3 reflect(Vec3 d, Vec3 n) {
    return add(d, mul(n, -2.f * dot(d, n)));
}
inline Ray spawn(Vec3 p, Vec3 gn, Vec3 d, float tMax) {
    return Ray(add(p, mul(gn, dot(gn, d) >= 0 ? .0005f : -.0005f)), d, .0001f, tMax);
}
struct Light {
    Vec3 position;
    Color color;
    float power;
};
struct Settings {
    const Texture *texture = nullptr;
    bool flip = false;
    bool unlit = false;
    bool shadows = true;
    bool reflections = true;
    unsigned lightCount = 2;
    Light lights[2] = {{{-2, 3, -3}, {1, .74f, .60f}, 13.f}, {{2, 1.8f, 1}, {.45f, .65f, 1}, 9.f}};
};
inline Color sky(const Ray &r, const void *) {
    float t = clamp(.5f + .5f * unit(r.direction).y);
    return {.035f + .23f * t, .045f + .32f * t, .075f + .48f * t};
}
inline Color shade(const Ray &ray, const SceneHit &hit, const Surface &s, const TraceContext &ctx,
                   const void *ptr) {
    const auto &u = *static_cast<const Settings *>(ptr);
    const Instance *instance = ctx.scene.instance(hit.instance);
    unsigned mat = instance ? instance->material : 0;
    Vec3 gn = s.geometricNormal, n = s.normal;
    if (!hit.local.frontFace)
        gn = mul(gn, -1.f);
    if (dot(n, gn) < 0)
        n = mul(n, -1.f);
    if (dot(n, n) == 0)
        n = gn;
    Vec3 d = unit(ray.direction), v = mul(d, -1.f);
    if (dot(n, v) < 0)
        n = gn;
    Color base{.7f, .7f, .7f};
    float f0 = .04f;
    bool reflective = false;
    if (mat == 0 && u.texture)
        base = u.texture->sample({s.uv.x, u.flip ? 1.f - s.uv.y : s.uv.y});
    if (mat == 1) {
        int parity = (int(floorf(s.position.x * 2.f)) + int(floorf(s.position.z * 2.f))) & 1;
        float b = parity ? .15f : .42f;
        base = {b, b, b};
        f0 = .28f;
        reflective = true;
    }
    if (mat == 2) {
        base = {.83f, .65f, .35f};
        f0 = .78f;
        reflective = true;
    }
    if (u.unlit)
        return base;
    Color lit{base.r * .19f, base.g * .19f, base.b * .23f};
    for (unsigned i = 0; i < u.lightCount && i < 2; i++) {
        const Light &light = u.lights[i];
        Vec3 delta = add(light.position, mul(s.position, -1));
        float dist2 = dot(delta, delta);
        if (dist2 <= .000001f)
            continue;
        float dist = sqrtf(dist2);
        Vec3 l = mul(delta, 1.f / dist);
        float ndl = fmaxf(0.f, dot(n, l));
        if (ndl <= 0 || dot(gn, l) <= 0)
            continue;
        if (u.shadows && dist > .001f && ctx.occluded(spawn(s.position, gn, l, dist - .001f)))
            continue;
        float energy = light.power / (1.f + dist2), diff = energy * ndl;
        Vec3 h = unit(add(l, v));
        float spec = fmaxf(0.f, dot(n, h));
        spec *= spec;
        spec *= spec;
        spec *= spec;
        spec *= spec;
        spec *= spec;
        spec *= energy * (mat == 2 ? .65f : .15f);
        lit.r += light.color.r * (base.r * diff + spec);
        lit.g += light.color.g * (base.g * diff + spec);
        lit.b += light.color.b * (base.b * diff + spec);
    }
    if (reflective && u.reflections && ctx.depth < ctx.pipeline.maxDepth) {
        Vec3 rd = reflect(d, n);
        if (dot(rd, gn) <= 0)
            rd = reflect(d, gn);
        Color r = ctx.trace(spawn(s.position, gn, rd, 20.f));
        float f = fresnel(f0, dot(n, v));
        Color tint = mat == 2 ? base : Color{1, 1, 1};
        lit = {lit.r * (1 - f) + r.r * f * tint.r, lit.g * (1 - f) + r.g * f * tint.g,
               lit.b * (1 - f) + r.b * f * tint.b};
    }
    return {clamp(lit.r), clamp(lit.g), clamp(lit.b)};
}
}
}
}
