#pragma once
#include <stdint.h>
#include <stddef.h>
#include <cmath>
namespace mvk {
struct Vec4 {
    float x, y, z, w;
};
struct Color {
    float r, g, b;
};
struct RGBA {
    float r, g, b, a;
};
struct Vec2 {
    float x, y;
};
struct Vec3 {
    float x, y, z;
};
struct Vertex {
    Vec4 position;
    Color color;
    Vec2 uv;
    Vec3 normal;
};
struct Texture {
    const uint16_t *pixels;
    int width, height;
    uint16_t sampleNearest565(Vec2 uv) const;
    Color sample(Vec2 uv, bool linear = false) const;
};
// RGB565 color plus optional tightly packed A8 plane; nullptr alpha means fully opaque.
struct AlphaTexture {
    Texture color;
    const uint8_t *alpha;
    RGBA sample(Vec2 uv, bool linear = false) const;
};
struct Varying {
    Vec4 clip;
    Color color;
    Vec2 uv;
    Vec3 normal;
};
struct Projected {
    float x, y, z, iw;
    uint8_t code;
};
// One surviving triangle of the binning pre-pass: i = index-buffer offset (bit 31 = needs clipping), minY/maxY = screen-space hull (infinite when unknown).
struct TriBin {
    uint32_t i;
    float minY, maxY;
};
struct Fragment {
    float x, y, depth;
    Color color;
    Vec2 uv;
    Vec3 normal;
};
using VS = Varying (*)(const Vertex &, const void *);
// Optional position-only vertex stage. Contract: returns exactly VS(v,u).clip, depends only on v.position and uniforms,
// and the VS passes color/uv/normal through unchanged. Enables the position stream (see Device::buildPositionRemap).
using VSPos = Vec4 (*)(const Vertex &, const void *);
using FS = Color (*)(const Fragment &, const void *);
enum Attributes : uint8_t { AttrColor = 1, AttrUV = 2, AttrNormal = 4, AttrAll = 7 };
using FS565 = uint16_t (*)(const Fragment &, const void *);
enum class CullMode : uint8_t { Legacy, None, Front, Back, FrontAndBack };
// Winding is measured in y-down framebuffer coordinates.
enum class FrontFace : uint8_t { CW, CCW };
enum class CompareOp : uint8_t {
    Never,
    Less,
    Equal,
    LessEqual,
    Greater,
    NotEqual,
    GreaterEqual,
    Always
};
enum class StencilOp : uint8_t {
    Keep,
    Zero,
    Replace,
    IncrementClamp,
    DecrementClamp,
    Invert,
    IncrementWrap,
    DecrementWrap
};
struct StencilState {
    bool enabled = false;
    CompareOp compare = CompareOp::Always;
    StencilOp fail = StencilOp::Keep, depthFail = StencilOp::Keep, pass = StencilOp::Keep;
    uint8_t reference = 0, compareMask = 255, writeMask = 255;
};
// Borrowed, tightly packed attachments. Color and depth are mandatory; stencil is optional.
struct RenderTarget {
    int width, height;
    uint16_t *color;
    float *depth;
    uint8_t *stencil;
    RenderTarget(int w = 0, int h = 0, uint16_t *c = nullptr, float *d = nullptr,
                 uint8_t *s = nullptr)
        : width(w), height(h), color(c), depth(d), stencil(s) {}
};
struct Viewport {
    int x, y, width, height;
    float minDepth, maxDepth;
    Viewport(int x_ = 0, int y_ = 0, int w = 0, int h = 0, float a = 0.f, float b = 1.f)
        : x(x_), y(y_), width(w), height(h), minDepth(a), maxDepth(b) {}
};
enum class BlendMode : uint8_t { Opaque, Alpha, Additive };
using FSRGBA = RGBA (*)(const Fragment &, const void *);
struct FragmentState {
    bool enabled = false; // opt-in; legacy fast paths remain unchanged when false
    bool depthWrite = true, colorWrite = true, alphaTest = false;
    CompareOp depthCompare = CompareOp::Less, alphaCompare = CompareOp::GreaterEqual;
    float alphaRef = .5f;
    BlendMode blend = BlendMode::Opaque;
    StencilState stencil{};
};
struct Pipeline {
    uint8_t attributes = AttrAll;
    FS565 fragment565 = nullptr;
    VSPos positionVertex = nullptr;
    const Texture *texture565 = nullptr;
    bool textureFlipV = false;
    VS vertex;
    FS fragment;
    bool depthTest;
    bool cullBack;
    CullMode cullMode = CullMode::Legacy;
    FrontFace frontFace = FrontFace::CW;
    FragmentState state{};
    FSRGBA fragmentRGBA =
        nullptr; // Optional primitive ID + original barycentrics in interpolated color (r=id, g=u, b=v).
    bool primitiveColor = false;
    uint32_t primitiveBase = 0;
    Pipeline(VS v = nullptr, FS f = nullptr, bool d = true, bool c = false)
        : vertex(v), fragment(f), depthTest(d), cullBack(c) {}
};
struct VertexBuffer {
    const Vertex *data;
    size_t count;
};
struct IndexBuffer {
    const uint16_t *data;
    size_t count;
};
struct Stats {
    uint32_t vertices = 0, triangles = 0, fragments = 0;
};
enum ProfileStage {
    Fetch,
    Clip,
    Reject,
    Project,
    Setup,
    Coverage,
    Depth,
    Interpolate,
    Shade,
    Store,
    StageCount
};
struct Profile {
    uint64_t ticks[StageCount]{};
    uint32_t calls[StageCount]{};
    uint32_t hist[6]{};
    uint32_t total = 0;
    uint32_t clipped = 0, clipSkipped = 0;
};
uint32_t profileClock();
struct Screen;
class Device {
  public:
    Device(int width, int height, uint16_t *color, float *depth)
        : w(width), h(height), fb(color), zb(depth) {}
    // Changing target or viewport invalidates projected vertices and triangle bins.
    bool bindRenderTarget(const RenderTarget &target);
    RenderTarget renderTarget() const {
        return {w, h, fb, zb, sb};
    }
    bool setViewport(const Viewport &viewport);
    void resetViewport();
    Viewport viewport() const {
        return customViewport ? vp : Viewport{0, 0, w, h};
    }
    void clearStencil(uint8_t value = 0);
    void clear(Color color);
    void clearDepth(float value = 1.f);
    void clearColor(Color color);
    void bindPipeline(const Pipeline &p) {
        pipe = p;
    }
    void bindVertexBuffer(VertexBuffer b) {
        vb = b;
    }
    void bindIndexBuffer(IndexBuffer b) {
        ib = b;
    }
    void bindUniforms(const void *u) {
        uniforms = u;
    }
    void drawIndexed();
    void drawBand(int firstRow, int endRow);
    void setBand(int firstRow, int endRow) {
        lo = firstRow < 0 ? 0 : firstRow;
        hi = endRow;
    }
    void setScissor(int x, int y, int width, int height);
    void resetScissor() {
        scissor = false;
    }
    Stats stats{};
    Profile profile{};
    bool profiling = false;
    bool fixedEdges = true, optimized = false;
    // Fused UV+nearest565 loop (pipe.texture565): affineUV interpolates UV linearly in triangles whose max/min 1/w <= affineRatio (approximate, no per-pixel divide).
    bool affineUV = false;
    float affineRatio = 1.05f;
    void prepareVertices(Varying *dst) const;
    void prepareVerticesRange(Varying *dst, size_t begin, size_t end) const;
    void bindPrepared(const Varying *data) {
        prepared = data;
    }
    void bindProjection(const Projected *data) {
        projection = data;
    }
    void prepareProjectionRange(const Varying *src, Projected *dst, size_t begin, size_t end) const;
    // Position stream: one Projected record per unique position; map[k] (per index-buffer entry) selects the record.
    // Attributes are read straight from the vertex buffer, so no Varying cache is needed. Requires pipe.positionVertex,
    // a pass-through VS, and no AttrNormal. Bind the records with bindProjection().
    static size_t buildPositionRemap(const Vertex *v, size_t vertexCount, const uint16_t *indices,
                                     size_t indexCount, uint16_t *firstVertex, uint16_t *map);
    void preparePositionRange(const uint16_t *firstVertex, Projected *dst, size_t begin,
                              size_t end) const;
    void bindPositionStream(const uint16_t *map) {
        projMap = map;
    }
    // Optional per-vertex UV array (SRAM copy); used by the position stream when pipe.attributes==AttrUV.
    void bindUVStream(const Vec2 *uv) {
        uvStream = uv;
    }
    // Optional SRAM copy of the unique-position vertices (record i = vertex firstVertex[i]) used by preparePositionRange instead of the flash buffer.
    void bindPositionVertices(const Vertex *v) {
        posVertices = v;
    }
    // Triangle binning (position stream only): classify triangles [firstTri,endTri) once per frame (reject, cull, outcodes, hull) and
    // write the survivors, in order, to out (capacity endTri-firstTri). Two such lists (e.g. one per core) are then bound with bindTriangleBins;
    // band drawing visits only the survivors. Result is bit-identical to the unbinned path.
    size_t binTriangles(size_t firstTri, size_t endTri, TriBin *out);
    void bindTriangleBins(const TriBin *a, size_t na, const TriBin *b, size_t nb) {
        binA = a;
        binNA = na;
        binB = b;
        binNB = nb;
        binned = a || b;
    }
    static uint16_t pack(Color c);

  private:
    bool customViewport = false;
    Viewport vp{};
    uint8_t *sb = nullptr;
    void invalidateProjection() {
        projection = nullptr;
        bindTriangleBins(nullptr, 0, nullptr, 0);
    }
    void projectPosition(Projected &d, const Vec4 &c) const;
    void stencilUpdate(int i, StencilOp op);
    bool stencilActive() const {
        return pipe.state.enabled && pipe.state.stencil.enabled && sb;
    }
    int w, h;
    int lo = 0, hi = 0x7fffffff;
    uint16_t *fb;
    float *zb;
    const Varying *prepared = nullptr;
    const Projected *projection = nullptr;
    const uint16_t *projMap = nullptr;
    const Vec2 *uvStream = nullptr;
    const Vertex *posVertices = nullptr;
    const TriBin *binA = nullptr, *binB = nullptr;
    size_t binNA = 0, binNB = 0;
    bool binned = false;
    template <bool P> size_t binImpl(size_t, size_t, TriBin *);
    template <bool P> void drawBinned();
    template <bool P> void drawBinList(const TriBin *, size_t);
    bool scissor = false;
    int scX0 = 0, scY0 = 0, scX1 = 0, scY1 = 0;
    bool hasFragment() const {
        return pipe.fragment ||
               (pipe.state.enabled && (pipe.fragmentRGBA || pipe.fragment565 ||
                                       (!pipe.state.colorWrite && !pipe.state.alphaTest)));
    }
    bool rejectedFace(float area) const;
    bool extendedDepthPass(float z, int i) const;
    bool extendedStore(const Fragment &f, int i);
    Pipeline pipe{};
    VertexBuffer vb{};
    IndexBuffer ib{};
    const void *uniforms = nullptr;
    template <bool P> void drawImpl();
    template <bool P> void drawPos();
    template <bool P> void rasterScreen(Screen &s, Screen &t, Screen &u);
    template <bool P, bool E> void rasterScreenImpl(Screen &s, Screen &t, Screen &u);
    template <bool P>
    void raster(const Varying &a, const Varying &b, const Varying &c, const Projected *pa = nullptr,
                const Projected *pb = nullptr, const Projected *pc = nullptr);
};
// General caller-owned position cache for any pass-through pipeline. Allocate once per mesh,
// rebuild remap only when topology/positions change. Prepare disjoint ranges on separate cores.
struct IndexedPassCache {
    const uint16_t *first = nullptr;
    const uint16_t *map = nullptr;
    Projected *projected = nullptr;
    const Vertex *positions = nullptr;
    const Vec2 *uv = nullptr;
    size_t count = 0;
    TriBin *bins[2] = {nullptr, nullptr};
    size_t binCount[2] = {0, 0};
    void bind(Device &d) const {
        d.bindPrepared(nullptr);
        d.bindPositionStream(map);
        d.bindProjection(projected);
        d.bindPositionVertices(positions);
        d.bindUVStream(uv);
    }
    void prepare(Device &d, size_t begin, size_t end) const {
        bind(d);
        d.preparePositionRange(first, projected, begin, end);
    }
    void classify(Device &d, size_t begin, size_t end, int part) {
        bind(d);
        binCount[part] = d.binTriangles(begin, end, bins[part]);
    }
    void bindDraw(Device &d, bool useBins) const {
        bind(d);
        d.bindTriangleBins(useBins ? bins[0] : nullptr, useBins ? binCount[0] : 0,
                           useBins ? bins[1] : nullptr, useBins ? binCount[1] : 0);
    }
};
}

#include "sampler.hpp"
