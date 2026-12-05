# MicroVK 0.6.3.1 — API reference

Experimental C++14 software graphics API for ESP32-S3 and portable host builds. This reference describes the current rasterizer, render state, samplers, BLAS/TLAS ray queries, native ray pipeline and indexed hybrid rendering. It is a custom API, not a Vulkan implementation. For hardware setup and first use, see the [README](../README.md); historical behavior is in the [changelog](../CHANGELOG.md).

## Contents

- [1. Ownership and frame lifecycle](#1-ownership-and-frame-lifecycle)
- [2. Data types and callbacks](#2-data-types-and-callbacks)
- [3. Pipeline](#3-pipeline)
- [4. Device methods and dynamic state](#4-device-methods-and-dynamic-state)
- [5. Coordinates and rasterization](#5-coordinates-and-rasterization)
- [6. Texture sampling](#6-texture-sampling)
- [7. Position stream and bins](#7-position-stream-and-bins)
- [8. MicroSPIR VM](#8-microspir-vm)
- [9. SIMD, display and profiling](#9-simd-display-and-profiling)
- [10. Firmware demo keys and test workflow](#10-firmware-demo-keys-and-test-workflow)
- [11. Limitations and future work](#11-limitations-and-future-work)
- [12. Render targets, viewport, stencil](#12-render-targets-viewport-stencil)
- [13. Texture & Sampler State](#13-texture--sampler-state)
- [14. Native triangle ray queries](#14-native-triangle-ray-queries)
- [15. Native Ray Tracing Pipeline](#15-native-ray-tracing-pipeline)
- [16. Teto RT Technology Demo](#16-teto-rt-technology-demo)
- [17. Hybrid visibility and ray shading](#17-hybrid-visibility-and-ray-shading)
- [18. Unified indexed raster passes](#18-unified-indexed-raster-passes)

## 1. Ownership and frame lifecycle

`#include "microvk.hpp"`, namespace `mvk`. The application owns the RGB565 color buffer (`width*height` uint16_t entries) and FP32 depth buffer (same number of floats), all vertex/index/texture/cache storage and uniforms. `Device` borrows them. Keep pointers valid through all jobs and draws. Device and bound uniforms must not be changed concurrently with rendering. Separate Device objects may render disjoint horizontal bands of the same buffers using the same read-only resources. Synchronize before changing shared state, clearing, or submitting the frame.

```cpp
mvk::Device dev(width, height, framebuffer, depthbuffer);
dev.clear({0, 0, 0});
dev.bindPipeline(pipeline);
dev.bindVertexBuffer({vertices, vertexCount});
dev.bindIndexBuffer({indices, indexCount});
dev.bindUniforms(&uniforms);
dev.drawIndexed();
```

`drawIndexed()` is synchronous; independent of display output. The primitive topology is triangle list, indices are uint16_t, count is index count (not triangle count). Invalid triangle indices are skipped, trailing incomplete triangles ignored. `bindPipeline()` copies state, while buffer and uniform binding borrow pointers. Depth is required even if testing is disabled (clear and other paths expect a buffer). Use valid finite geometry, UV and shader output.

## 2. Data types and callbacks

| Type | Fields / contract |
|---|---|
| `Vec2`, `Vec3`, `Vec4` | FP32 x,y[,z[,w]] |
| `Color` | FP32 r,g,b, nominal 0..1 |
| `RGBA` | FP32 r,g,b,a, straight (not premultiplied) alpha |
| `Vertex` | position (Vec4), color (Color), uv (Vec2), normal (Vec3); 48 bytes |
| `Varying` | clip (Vec4), color, uv, normal; 48 bytes |
| `Fragment` | x,y (pixel center), depth, color, uv, normal |
| `Texture` | borrowed RGB565 `pixels`, width,height |
| `AlphaTexture` | `Texture color`, borrowed `const uint8_t* alpha` (one byte/texel) |
| `VertexBuffer` / `IndexBuffer` | data pointer, count |
| `Projected` | screen x,y, depth z, reciprocal w `iw`, clipping outcode `code`; typically 20 B |
| `TriBin` | `i` (index-buffer offset; high bit indicates clipping), `minY,maxY`; 12 B |

```cpp
using VS = Varying (*)(const Vertex &, const void *);
using VSPos = Vec4 (*)(const Vertex &, const void *);
using FS = Color (*)(const Fragment &, const void *);
using FS565 = uint16_t (*)(const Fragment &, const void *);
using FSRGBA = RGBA (*)(const Fragment &, const void *);
```

Callbacks receive the same borrowed uniform pointer. No shader-side resource binding API yet; use uniforms to hold resource pointers. `VSPos` must depend only on position and uniforms and return exactly the full VS clip position. The full VS must pass through used attributes unchanged for the position stream. Do not select the position path with transformed attributes or AttrNormal. The demo uses this for unlit UV pipelines.

## 3. Pipeline

```cpp
Pipeline(VS vertex = nullptr, FS fragment = nullptr, bool depthTest = true, bool cullBack = false);
```

| Field | Default / meaning |
|---|---|
| `vertex`, `fragment` | native shader callbacks |
| `attributes` | AttrAll; AttrColor=1, AttrUV=2, AttrNormal=4, combinable |
| `fragment565` | nullptr; optimized legacy raw RGB565 shader |
| `positionVertex` | nullptr; optional position-only VS |
| `texture565` | nullptr; opt-in fused UV nearest sampler, must match shader semantics |
| `textureFlipV` | false; fused sampler uses `1-v` when true |
| `depthTest` | true; depth comparison and (if enabled) writing |
| `cullBack` | false; compatibility control when cullMode is Legacy |
| `cullMode` | Legacy; explicit None, Front, Back, FrontAndBack |
| `frontFace` | CW; screen-space winding for explicit cull mode |
| `state` | FragmentState, disabled by default |
| `fragmentRGBA` | nullptr; used only when state.enabled |
| `primitiveColor`, `primitiveBase` | false / 0; opt-in primitive IDs and original barycentrics, see section 18 |

The legacy path requires `fragment` even if `fragment565` or `texture565` is supplied. With extended state, `fragmentRGBA` takes precedence over `fragment565`, then `fragment` (RGB implies alpha 1). The extended path invokes raw RGB565 callbacks even if optimized=false. Shaderless depth-only is allowed if both colorWrite and alphaTest are false. With optimized=false, all attributes are interpolated, regardless of mask. Omitted attributes are zero-initialized in generic fragments.

### 3.1 Winding and culling

Framebuffer y increases downward; positive signed triangle area means clockwise (CW) on the display. `CullMode::Legacy` ignores frontFace: cullBack=true discards area<=0, false keeps both nondegenerate orientations. In explicit modes `frontFace` selects the front orientation and `cullMode` selects what to discard. `FrontAndBack` discards every triangle. Degenerate triangles are discarded in all modes. State applies to unbinned, binned and clipped geometry. For double-sided materials use None. Rebuild triangle bins after changing cull state.

### 3.2 Extended fragment state

```cpp
struct FragmentState {
    bool enabled = false;
    bool depthWrite = true, colorWrite = true, alphaTest = false;
    CompareOp depthCompare = CompareOp::Less;
    CompareOp alphaCompare = CompareOp::GreaterEqual;
    float alphaRef = .5f;
    BlendMode blend = BlendMode::Opaque;
    StencilState stencil{};
};
```

CompareOp: Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always. Comparison arguments are incoming value, stored value (depth) or reference (alpha). Equal/NotEqual are exact floating comparisons. Alpha is clamped to 0..1 before testing. Without stencil, depth test is evaluated first; shader/alpha test runs only if depth passes; alpha rejection suppresses both writes and fragment count. `depthWrite` only writes when `depthTest` is true. `colorWrite=false` with no alpha test skips the fragment shader. When stencil is active, alpha rejection instead precedes stencil/depth tests; see section 12.

BlendMode (componentwise, RGB565 destination decoded to FP32):

- Opaque: `out = src.rgb`.
- Alpha: `out = src.rgb * src.a + dst.rgb * (1-src.a)`.
- Additive: `out = src.rgb * src.a + dst.rgb`.

Output clamps to 0..1 and rounds to RGB565. No destination alpha, linear/sRGB conversion or independent blend factors. For typical transparency draw opaque first, then transparent surfaces back-to-front, depth test on, depthWrite=false. Sorting is the application's responsibility.

```cpp
RGBA glass(const Fragment &f, const void *) {
    return {f.color.r, f.color.g, f.color.b, .45f};
}
Pipeline p(vs, nullptr, true, false); // vs is the application's VS
p.attributes = AttrColor;
p.state.enabled = true;
p.fragmentRGBA = glass;
p.cullMode = CullMode::None;
p.state.blend = BlendMode::Alpha;
p.state.depthWrite = false;
```

For cutouts, set alphaTest=true and alphaRef=.5; keep blend=Opaque and depthWrite=true. For depth-only set enabled=true, colorWrite=false, alphaTest=false and depthTest=true; no FS required. For reversed depth use Greater/GreaterEqual and `clearDepth(0.f)` (projection mapping is application-controlled).

Extended state selects a separate generic rasterizer specialization at triangle entry. The original opaque fused texture loop, affine approximation and experimental incremental/SIMD edge paths are not used in that specialization. Old state.enabled=false keeps old fragment behavior; no new per-pixel dynamic checks in that legacy loop. Performance and firmware size on Xtensa require real measurement.

## 4. Device methods and dynamic state

| Method | Contract |
|---|---|
| `Device(int width,int height,uint16_t* color,float* depth)` | borrows full-size buffers |
| `clear(Color)` | clear color, depth=1 and attached stencil=0, reset stats; ignores viewport/bands/scissor |
| `clearColor(Color)` | clear entire color buffer only; stats unchanged |
| `clearDepth(float value=1.f)` | clear entire depth buffer only; stats unchanged; SIMD for 1 |
| `bindPipeline(const Pipeline&)` | copy pipeline |
| `bindVertexBuffer(VertexBuffer)` | borrow vertices |
| `bindIndexBuffer(IndexBuffer)` | borrow indices |
| `bindUniforms(const void*)` | borrow uniform data |
| `drawIndexed()` | draw with existing state and band |
| `drawBand(int firstRow,int endRow)` | set band then draw; end exclusive |
| `setBand(int firstRow,int endRow)` | set band, first clamped to 0; drawing clamps upper bound |
| `setScissor(int x,int y,int width,int height)` | rectangle in framebuffer pixels, intersected with band and framebuffer; right/bottom exclusive; zero/negative size empty |
| `resetScissor()` | disable scissor |
| `pack(Color)` (static) | clamp, round, pack RGB565 |
| `prepareVertices(Varying*)` | run VS for entire bound vertex buffer |
| `prepareVerticesRange(Varying*,size_t begin,size_t end)` | half-open range into full-size destination |
| `bindPrepared(const Varying*)` | borrow prepared cache; nullptr disables |
| `prepareProjectionRange(const Varying*,Projected*,size_t,size_t)` | project prepared Varying range; caller provides both arrays |
| `bindProjection(const Projected*)` | borrow projections; per vertex or unique position depending on position mode |
| `buildPositionRemap(...)` (static) | see section 7 |
| `preparePositionRange(const uint16_t*,Projected*,size_t,size_t)` | see section 7 |
| `bindPositionStream(const uint16_t*)` | per-index remap; nullptr disables |
| `bindUVStream(const Vec2*)` | optional UV copy, per original vertex |
| `bindPositionVertices(const Vertex*)` | optional copy of vertices at unique positions |
| `binTriangles(size_t firstTri,size_t endTri,TriBin* out)` | classify position-stream triangles into caller-owned list; capacity at least endTri-firstTri |
| `bindTriangleBins(const TriBin* a,size_t na,const TriBin* b,size_t nb)` | borrow lists in input draw order; null/null disables |

Public fields: `stats`, `profile`, `profiling` (false), `fixedEdges` (true), `optimized` (false), `affineUV` (false), `affineRatio` (1.05). The demo enables optimized by default. To reset a band after band draws, setBand(0,height). The scissor does not change clip-to-screen projection. It also does not affect the overlay or clears. On float edge mode, starting a scanline at a new x can affect last-bit floating rounding; exact crop equality is not promised there.

## 5. Coordinates and rasterization

Clip planes: -w<=x<=w, -w<=y<=w, 0<=z<=w. Homogeneous clipping interpolates attributes; polygon triangulated as fan. Projection `(x/w*.5+.5)*width`, `(.5-y/w*.5)*height`, `z/w`. Top-left rule at pixel centers (x+.5,y+.5). Fixed Q28.4 integer edges for dimensions <=1024, otherwise float. Depth is screen-linear z/w; color, UV, normal are perspective-correct. Normal is not normalized by the rasterizer. `affineUV=true` is explicitly approximate, allowed only in fused legacy path for triangles satisfying reciprocal-w threshold. Incremental UV experimental path can introduce small FP32 differences. All stock quality-preserving modes keep affine and incremental off.

## 6. Texture sampling

`Texture::sampleNearest565(Vec2)` returns raw nearest RGB565. `Texture::sample(Vec2,bool linear=false)` returns RGB FP32. Both use Repeat address mode, including negative UV. Bilinear uses texel-center sampling and wraps neighbors. Invalid RGB texture gives magenta. `AlphaTexture::sample(Vec2,bool linear=false)` returns RGBA with matching filtered alpha; null alpha means opaque. Color and alpha share dimensions and row-major layout; alpha storage must contain width*height bytes. 256x256 RGB565=128 KiB, A8=64 KiB. These basic texture types have no ownership, stride, compression, mipmapping, gamma correction or clamp modes. For explicit addressing and mipmapping, use `SamplerState` and `TextureView` (section 13). Fused `texture565` is RGB565 only; alpha textures use extended shader callbacks.

## 7. Position stream and bins

```cpp
size_t count = Device::buildPositionRemap(vertices, nv, indices, ni, first, map);
// first capacity nv, map capacity ni; count <= nv, indices valid uint16_t.
// allocate Projected[count], optionally Vertex[count] and Vec2[nv].
dev.bindPositionStream(map);
dev.preparePositionRange(first, projected, 0, count);
dev.bindProjection(projected);
```

Remap deduplicates all four position components bit-exactly, in first-use order. Use only valid indices and <=65536 addressable vertices. `first[i]` selects original vertex. `map[k]` selects unique projection per index entry, not vertex. With optimized=true, projection+map+positionVertex, no AttrNormal, the position path bypasses Varying cache. UV stream is read only for exact AttrUV; clipped triangles use the original vertex buffer. If supplying unique-position Vertex copies via bindPositionVertices, entry i must equal vertices[first[i]].

Caches and bins are not automatically rebuilt. Binding a render target or changing/resetting the viewport invalidates projected-vertex and bin bindings; other state changes still require explicit cache management. Rebuild remap when vertex positions or indices change; update copied position/UV streams whenever underlying values change; rerun VS/projection when inputs, uniforms, shader or dimensions change; rebuild bins every time projections, culling or index data change. Unbind stale caches when switching resources. For legacy full-Varying path bindPositionStream(nullptr), then prepareVertices/prepareProjectionRange as needed. Projection cache must correspond to prepared Varying records in that mode.

Bins use triangle ranges, not index ranges; count is number of surviving records. Allocate capacity for all triangles in the specified range, not estimated survivors. For two cores, split ranges without overlap, build independent lists, then bind both in ascending order to both Device objects. `drawBand` filters by screen hull. Alpha blending retains draw order within each band. Per-frame classification must complete before drawing. Profiling bin calls resets that Device's profile; if building multiple bins serially and profiling, merge counters (demo does so in single-core mode). Position path and bins are opt-in, not general vertex shaders.

## 8. MicroSPIR VM

`#include "shader_vm.hpp"`. `Instr { Op op; uint8_t d,a,b; float imm; }` (8 B), `Program { const Instr* code; size_t count; bool valid() const; Color run(const Fragment&, const float* uniforms,size_t n) const; }`. All 16 FP32 registers start at 0; max 128 instructions; valid() requires an Output and a final End, valid register fields and Input index. Call valid() before accepting programs. Run checks register indices/opcodes, returns magenta for many invalid programs or missing End; it is not a full runtime validator. Uniform out of range yields zero. No jumps, loops, vectors, texture instructions or JIT.

| Op | Semantics |
|---|---|
| Const | r[d]=imm |
| Input | r[d]=input[a] |
| Uniform | r[d]=uniform[a] or 0 |
| Add/Sub/Mul/Div | r[d]=r[a] op r[b]; division by 0 returns 0 |
| Sin/Cos/Abs | unary r[a] |
| Min/Max | binary r[a],r[b] |
| Output | RGB = r[d],r[a],r[b] |
| End | return most recent output |

Inputs 0..10: x,y,depth,r,g,b,u,v,normal.x,normal.y,normal.z. Native C++ shaders compiled with firmware toolchain; VM bytecode handwritten, no SPIR-V parser currently.

## 9. SIMD, display and profiling

`simd.hpp`: globals simdEnabled, swapSIMD, edgeSIMD, incrementalUV. `fill16(dst,n,value)`, `fillDepth(dst,n)` (1.f), `swap565(dst,src,n)`, `edgeRow(dst,start,step,n,pie)`, `simdTest()`, `extraSIMDTest()`. PIE uses aligned blocks with scalar tail/fallback. EdgeRow expects <=160 entries for vectorized usage; avoid integer overflow. Globals must remain unchanged during worker jobs. Host tests use scalar emulation, not real PIE instructions.

`ST7735DMA` (Arduino/ESP-IDF): `begin(mhz)`, `setClock(mhz)`, `submit(const uint16_t*)`, `wait()`, public copyUs/queueUs/waitUs. 160x128, SPI2_HOST, 5 chunks of 4096 pixels, one internal DMA staging frame. submit waits for preceding transfer as needed, copies byte-swapped RGB565 to staging and queues DMA; source buffer is reusable after submit returns. wait completes all outstanding transactions. Only driver owns SPI2_HOST. Clock setting is requested frequency; hardware dividers and panel limits apply. See driver pin constants in source. No framebuffer scanout sync guarantees.

`Stats`: vertices (index references processed, can be counted per band or prepass), triangles (surviving raster setup, not full scene count), fragments (successful writes/accepted fragments, includes overdraw; not unique pixels). `clear()` resets stats; draw accumulates. Merge disjoint-band fragment counts only after synchronization. `Profile`: ticks[StageCount], calls[StageCount], hist[6], total (32-bit elapsed clock), clipped, clipSkipped. Stages Fetch, Clip, Reject, Project, Setup, Coverage, Depth, Interpolate, Shade, Store. `profileClock()` uses Xtensa CCOUNT; host steady-clock ticks are not Xtensa cycles. On board 240 MHz -> 240000 cycles/ms. Fused path groups depth, interpolation, sampling and writes under Shade; Coverage is row cost minus recorded shading. Extended path groups shader, blending and writes in Shade; Store separate timing absent. Profiling adds overhead, stage counts differ by path; do not sum overlapping core totals as frame wall time. Hist bins area <=4,16,64,256,1024,>1024. Demo q repeats a frozen frame, excludes capture from FPS, and disables capture when experimental h/a toggled.

## 10. Firmware demo keys and test workflow

Default mode 0 (original raster), scene Teto, shader 3, 60 MHz requested SPI, culling on, optimized and adaptive split on, binning on, overlay on, alpha/scissor off. Key controls are case-sensitive.

| Key | Action |
|---|---|
| T | renderer: 0 original raster → 5 Full RT → 6 Hybrid → 7 scene raster → 0 |
| J | scene in modes 5–7: 0 Teto / 1 Teto + floor / 2 Teto + floor + sphere |
| I | lighting in modes 5–7: 0 unlit / 1 direct / 2 shadows / 3 reflections / 4 both (default) |
| Y / U | legacy RT modes 1–4 then 0 / legacy mode-4 effect combinations |
| C / D | scene raster/visibility backface culling (default off) / direct unlit shortcut (default on) |
| M / L / K | sampler demo / LOD +0.5 / LOD -0.5 |
| V / R | inset viewport / normal → render-to-texture → stencil mask → normal |
| A | alpha demo: 0 opaque, 1 screen-space checker cutout, 2 alpha=.55, 3 additive=.55; selects shader 3 |
| S / F | toggle scissor / reverse front winding |
| q | profile one frame |
| 9 / w | triangle bins / FPS overlay |
| f / g / v | approximate affine UV / adaptive split / projection cache |
| u / h / a / x / n | SIMD swap / SIMD edge / incremental UV / SIMD clear / benchmarks |
| p / o / m | parallel VS / optimized / dual core |
| b / d | bandwidth mode / async vs sync transfer |
| 3 / 4 / 5 / 6 | SPI requested 20/40/60/80 MHz |
| + / - | requested SPI adjustment |
| 1 / 2 / 7 / 8 | triangle / cube / torus / Teto |
| s / t / e | cycle shader / filter / edge mode |
| z / c | depth test / culling |
| space | pause rotation |
| j / l, i / k | orbit, pitch |
| [ / ], r, y | zoom out/in, reset camera, flip texture V |

Shaders 0 color, 1 wave, 2 grid, 3 texture, 4 Lambert-like, 5 normal visualization, 6 VM wave, 7 UV visualization. Alpha demo only modifies shader 3; switching shaders temporarily bypasses it. Transparent demo is unsorted; use cutout mode for depth correctness inspection. Scissor rectangle fixed to (20,16,120,96). F only affects culling when c enabled. `alpha`, `scissor`, `front` are current demo state in logs. `band0/band1` last-frame measurements, not averaged; meaningful for dual-core. `VS cache` includes preparation; bin work is separate from individual band timing. FPS measured over reporting interval; not panel scan refresh.

`bash tools/test_host.sh` builds and runs all portable tests without Arduino. `test_opaque_hash` prints a checksum for manual comparison (default host baseline `4b4ed954cfc8b303`); it does not assert that value, and hashes may depend on compiler/flags. `pio run -e esp32-s3` builds firmware; `pio run -e esp32-s3 -t upload` and `pio device monitor` flash and open the serial terminal. See [development notes](DEVELOPMENT.md) for formatting, test scope and board validation. Host results do not establish hardware performance.

## 11. Limitations and future work

No simultaneous multiple color attachments, MSAA, texture resource handles, independent blend factors, arbitrary interpolants, indexed types other than uint16, command buffers, SPIR-V parsing/JIT or compute API. Native BLAS/TLAS ray tracing, programmable C++ ray callbacks, explicit sampler/mip APIs and hybrid rendering are implemented. RT has no alpha-aware AnyHit, procedural intersections or refit; FP32 intersections are not watertight. No Vulkan compatibility, path tracing or complete PBR model is claimed. Applications own storage, synchronization, cache rebuilds and transparency sorting.

## 12. Render targets, viewport, stencil

### RenderTarget

```cpp
struct RenderTarget {
    int width, height;
    uint16_t *color;
    float *depth;
    uint8_t *stencil; /* constructor */
};
```

`bool Device::bindRenderTarget(const RenderTarget&)` switches borrowed, tightly packed attachments. The color and depth pointers are mandatory; stencil is optional. Width and height must each be 1..32767. Caller allocates width*height entries per attachment, and ensures adequate alignment and lifetime. No ownership transfer, allocation, copy, or implicit clear. False means invalid arguments; previous state is unchanged. The constructor overload of `Device` still accepts the original color/depth pointers and starts with no stencil.

`RenderTarget Device::renderTarget() const` returns the current descriptor. Successful bind resets band to full target, viewport to full target/depth 0..1, and disables scissor. It invalidates projection and triangle bin bindings; vertex/index/uniform/pipeline and prepared Varying bindings are retained. The position remap is geometry-dependent and retained. Recompute projection and bins and bind them again before using the accelerated paths. No target may be read as a texture while it is simultaneously being written; finish the first draw and synchronize all worker tasks before sampling or changing attachments. Separate Devices must bind the same target and dynamic state before drawing disjoint bands. No automatic transitions or synchronization. Only one RGB565 color attachment and one FP32 depth attachment supported; no MSAA or depth-only allocation (color remains mandatory).

```cpp
RenderTarget screen = dev.renderTarget();
// Allocate these arrays in application memory; retain them through both passes.
RenderTarget offscreen{64, 64, offColor, offDepth};
if (dev.bindRenderTarget(offscreen)) {
    dev.clear({0, 0, 0});
    // Bind first-pass pipeline, geometry, uniforms; rebuild caches as needed.
    dev.drawIndexed();
    Texture rendered{offColor, 64, 64};
    dev.bindRenderTarget(screen);
    // Bind second-pass pipeline and sample `rendered` as a regular Texture.
    // Keep descriptor/storage alive until draw completes; do not sample screen.color.
}
```

### Viewport

`bool Device::setViewport(const Viewport&)`, `void resetViewport()`, `Viewport viewport() const`.

Viewport fields: `int x,y,width,height; float minDepth=0,maxDepth=1`. Positive extent wholly inside current target; negative coordinates, zero extent, nonfinite or out-of-range depth values rejected. Reversed depth range allowed. The mapping is x = x0 + (ndc.x*0.5+0.5)*width; y = y0 + (0.5-ndc.y*0.5)*height; z = minDepth + ndc.z*(maxDepth-minDepth). Homogeneous clip volume remains unchanged (0 <= z <= w). Raster bounds intersect viewport, band, target and scissor; clear ignores all of them. Pixel centers remain absolute framebuffer coordinates. Changing or resetting viewport invalidates projected vertices and triangle bins; prepare/rebind before optimized draw. Default viewport preserves original arithmetic for exact regression compatibility. Reversed depth also needs a matching depth compare and clearDepth(0).

### StencilState

`FragmentState::stencil` is a `StencilState`, active only when `state.enabled`, `stencil.enabled` and an attached A8 stencil buffer are all present. Missing stencil attachment means stencil testing/writes are disabled. `clearStencil(uint8_t value=0)` clears the entire attached buffer, or does nothing if absent; `clear()` also resets stencil to zero. At 160x128, attachment size is 20480 bytes.

| Field | Default | Semantics |
|---|---|---|
| `enabled` | false | Enable test and updates |
| `compare` | Always | Compare `(reference & compareMask)` against `(stored & compareMask)` |
| `reference` | 0 | Comparison reference and Replace value |
| `compareMask` | 255 | Bits read by comparison |
| `writeMask` | 255 | Bits modified by operation |
| `fail` | Keep | Stencil test fails |
| `depthFail` | Keep | Stencil passes, enabled depth test fails |
| `pass` | Keep | Both tests pass (disabled depth test counts as pass) |

`StencilOp`: Keep, Zero, Replace, IncrementClamp, DecrementClamp, Invert, IncrementWrap, DecrementWrap. Operations apply to the stored byte; results merge through writeMask. A single shared state applies to both triangle orientations (separate front/back state not yet supported).

For stencil draws, shader/alpha test runs before stencil and depth (late tests), so discarded fragments have no stencil, color or depth effects. Stencil failure and depth failure apply the selected operation but do not modify color/depth or increment successful fragment count. This deliberately sacrifices early rejection in stencil mode for simple discard-correct semantics. A mask-only draw may omit all FS callbacks if colorWrite=false and alphaTest=false. The ordinary non-stencil opaque loop is unchanged apart from triangle-level viewport handling and default projection dispatch; hardware timing is not verified.

```cpp
// First pass: fill stencil mask, no color/depth writes.
p.state.enabled = true;
p.state.stencil.enabled = true;
p.state.stencil.reference = 1;
p.state.stencil.pass = StencilOp::Replace;
p.state.colorWrite = false;
p.state.depthWrite = false;
p.depthTest = false;
dev.bindPipeline(p);
dev.drawIndexed();
// Second pass: paint only stencil==1; bind new geometry as needed.
p.state.colorWrite = true;
p.state.stencil.compare = CompareOp::Equal;
p.state.stencil.pass = StencilOp::Keep;
dev.bindPipeline(p);
dev.drawIndexed();
```

Demo controls: uppercase `V` toggles inset viewport in normal scenes (both worker Devices); uppercase `R` cycles normal / 64x64 render-to-texture / rotating triangular stencil mask. R demonstrations are deliberately single-core and use temporary PSRAM attachments (24 KiB for offscreen or 20 KiB for stencil), allocated only while active and freed when leaving; allocation failure returns to normal. Their frames do not enter normal FPS/profiler logs. Lowercase `r` retains camera reset. `q` profiles normal scenes, not the R demonstrations.

Test `tests/test_targets.cpp` covers viewport/depth mapping, scissor intersection, target switching and sampling, stencil compare/fail/depthFail/pass, masks, all eight operations, alpha discard, and buffer guards across float/fixed edges and four geometry paths. The original 96-case opaque regression hash remains `4b4ed954cfc8b303`.

## 13. Texture & Sampler State

`#include "sampler.hpp"` (also included by `microvk.hpp`). This is an opt-in native shader sampling API; the old `Texture`, `AlphaTexture`, `Pipeline::texture565` and specialized opaque path remain unchanged.

- `AddressMode`: `Repeat`, `ClampToEdge`, `MirroredRepeat`, `ClampToBorder`. Independent axes `SamplerState::u`, `v`. Border color is `RGBA border` (default transparent black). Coordinates normalized; nearest uses floor(u*w), linear uses texel centers `(u*w-0.5)` and addresses each tap independently.
- `Filter`: `Nearest`, `Linear`. `minFilter`, `magFilter` default nearest. Magnification chosen when biased/clamped LOD <= 0.
- `MipmapMode`: `None` (level zero), `Nearest` (nearest integer level), `Linear` (blend between adjacent levels). `lodBias` default 0, `minLod` default 0, `maxLod` default 32. LOD clamped to available levels before selecting mips. Trilinear means linear min/mag filter plus linear mipmap mode.
- `MipLevel { Texture color; const uint8_t* alpha; }`: borrowed tightly packed RGB565 and optional A8 (null = opaque). No ownership transfer. `TextureView { const MipLevel* levels; size_t count; }`: borrowed contiguous level descriptors, count 1..32. `valid()` checks dimensions and chain structure; call once before use. Valid pointers, buffer capacities and lifetimes are caller responsibilities. Partial chains allowed.
- `RGBA TextureView::sample(Vec2 uv,const SamplerState&,float lod=0.f) const`: explicit LOD; returns magenta for invalid accessed descriptor or non-finite UV/LOD/state. No sRGB conversion, no premultiplication. No implicit derivatives.
- `RGBA TextureView::sampleGrad(Vec2 uv,const SamplerState&,Vec2 dx,Vec2 dy) const`: takes UV gradients per screen pixel supplied by caller, computes `log2(max(length(dx*size),length(dy*size)))`, with zero footprint treated as LOD -32. The rasterizer does not yet expose automatic UV derivatives; this is a shader-side explicit gradient helper.
- `mipLevelCount(w,h)` includes base, `mipStoragePixels(w,h)` excludes base; invalid/overflow dimensions return zero. NPOT uses ceil-halving down to 1x1 (not Vulkan's floor-halving rule). `buildMipChain(base,alpha,levels,levelCapacity,colorStorage,colorCapacity,alphaStorage=nullptr,alphaCapacity=0)` checks capacities in pixels, writes descriptors and generates RGB565/A8 levels by rounded 2x2 box averages of available texels. Base is not copied. Alpha averaged separately (straight alpha; may produce fringes); color is averaged in stored numeric space. Buffers must not alias each other or the source. No allocation inside API. For 256x256: 9 levels, 21845 additional pixels, 43690 bytes RGB565 (+21845 A8 if needed).

Example (native fragment shader, existing generic path):

```cpp
struct Material {
    TextureView image;
    SamplerState sampler;
    float lod;
};
RGBA textured(const Fragment &f, const void *ptr) {
    const auto &m = *static_cast<const Material *>(ptr);
    return m.image.sample(f.uv, m.sampler, m.lod);
}
// Set pipeline.attributes=AttrUV, fragmentRGBA=textured,
// state.enabled=true, bindUniforms(&material); do not set texture565.
```

The general sampler uses robust coordinate reduction and double precision coordinate arithmetic; it is not specialized for Xtensa and can be much slower than the existing RGB565 fused path. No new per-pixel branches in legacy code. Demo `M` cycles legacy/clamp/mirror/mip nearest/trilinear on Teto; `L/K` adjust explicit LOD by 0.5. Clamp/mirror scale UV outside [0,1] to make addressing visible. Mips allocated lazily in PSRAM, released on return to legacy. The demo uses the generic native fragment shader, not MicroSPIR. `t` toggles legacy filtering; it does not change demo filtering. Original base texture remains unchanged.

## 14. Native triangle ray queries

Include `raytrace.hpp`; types live in `mvk::rt`. The module is independent of `Device`, raster pipelines and display. It uses object-space Cartesian XYZ from `Vertex::position` (ignores W, no homogeneous divide), FP32 arithmetic, Möller–Trumbore triangle intersection and a binary AABB BVH with longest centroid-axis median splits, up to four triangles per leaf. Precomputed triangle edges remove repeated vertex reads during intersection. Traversal uses an iterative 32-entry stack and tests nearer nodes first. For instancing and native ray dispatch, use `rt_pipeline.hpp` (section 15).

| Type | Fields / contract |
|---|---|
| `Ray` | `origin`, `direction`, `tMin`, `tMax`; inclusive interval, default .0001 to infinity. Finite origin/direction, nonzero direction, finite nonnegative minimum. Direction need not be unit length. `origin+t*direction` is the ray equation. |
| `RayCull` | `None`, `Back`, `Front`. A front hit has dot(ray.direction, cross(edge1,edge2)) < 0; independent of raster framebuffer winding. |
| `Hit` | `t,u,v,primitive,frontFace`. Barycentrics `(1-u-v,u,v)` refer to original vertex order. Primitive is original index-triplet number, not reordered BVH entry. |
| `Surface` | `position`, interpolated `normal`, unnormalized `geometricNormal`, `uv`, `color`. Neither normal is normalized or face-forwarded by API. |
| `AABB` | `lo,hi` float3. |
| `Node` | 32 bytes, `bounds,first,count`. Preorder: internal left child = node index+1, right child=`first`, `count=0`. Leaf range starts at `first`, length `count`. |
| `Triangle` | 40 bytes, `p,e1,e2,primitive`. Internal reordered acceleration data. |
| `QueryStats` | Accumulating uint64 `rays,boxTests,nodeVisits,triangleTests,hits` and uint32 `maxStack`. `hits` counts successful queries, including occlusion queries. Clear with `{}` between captures. |

### BLAS lifetime and public functions

- `static size_t nodeCapacity(size_t triangleCount)`: exact node storage count for median partition and leaves <=4, zero for zero or more than 2^31-1 primitives. Use `indices.count/3` as input. Each `Node` occupies 32 bytes. Each `Triangle` occupies 40 bytes.
- `bool build(VertexBuffer, IndexBuffer, Node*, size_t nodeCapacity, Triangle*, size_t triangleCapacity)`: capacities are **element counts**, not bytes. No owned heap allocation. Caller supplies aligned, non-overlapping arrays. Validates pointers, complete nonempty index triples, indices, finite positions and derived edges/centroids. Failure resets BLAS to invalid; scratch arrays may be partly modified. Degenerate triangles are retained but cannot intersect. Build reorders acceleration triangles, not original vertices/indices. Balanced build recursion only; traversal is iterative.
- `reset()`: unbinds all borrowed data, does not free memory. `valid()`, `nodeCount()`, `triangleCount()` are read-only accessors.
- `bool closest(const Ray&, Hit&, RayCull = RayCull::None, QueryStats* = nullptr) const`: nearest hit in interval; exact FP32 ties choose lower original primitive ID. Output unchanged on miss. Returns false on invalid ray or unbuilt BLAS.
- `bool occluded(const Ray&, RayCull = RayCull::None, QueryStats* = nullptr) const`: early-exit any geometric hit. No alpha-aware material filtering yet.
- `bool surface(const Hit&, Surface&) const`: interpolate original mesh attributes; pass only a hit from the same BLAS/build. Returns false for invalid BLAS, out-of-range primitive or invalid barycentrics. Output unchanged on failure.

Example (storage sizing and allocation shown separately):

```cpp
#include "raytrace.hpp"
using namespace mvk;
using namespace mvk::rt;
// In application code, allocate these arrays in internal SRAM or PSRAM.
// nc = BLAS::nodeCapacity(indexCount/3); nt = indexCount/3;
BLAS mesh;
if (mesh.build({vertices, vertexCount}, {indices, indexCount}, nodes, nc, triangles, nt)) {
    Ray ray({0, 0, -4}, {0, 0, 1}, .1f, 20.f);
    Hit hit{};
    if (mesh.closest(ray, hit)) {
        Surface s{};
        if (mesh.surface(hit, s)) {
            uint16_t color = texture.sampleNearest565(s.uv);
            // Store color in your render target.
        }
    }
}
```

Keep original geometry and acceleration storage alive and immutable throughout all concurrent queries. The BLAS may be shared between cores for read-only traversal; use separate `Hit`, `Surface` and optional `QueryStats` per core. Rebuild after geometry changes; for rigid transformations, transform rays into object space instead. For world-distance comparisons with non-unit ray directions, preserve the original ray parameter through affine inverse transformation (do not normalize unless compensating for changed scale). Shadow rays need a bias or positive tMin to avoid self-intersection. FP32 intersections are not watertight and may be unreliable with extreme coordinates or near-degenerate geometry; no robust arbitrary-scale guarantee. BLAS queries are geometric: there is no alpha-tested AnyHit, procedural geometry or GPU acceleration. Instancing, TLAS queries and native callback dispatch are provided separately by `rt_pipeline.hpp` (section 15).

### RT diagnostic preview in firmware

Legacy modes 1/2, selected with `Y`, show primary-ray textured Teto and diffuse Teto with geometric self-shadow rays. The original mesh is unchanged. They render full native 160 × 128, one primary ray per pixel, with two-sided geometry and no rasterization or upscaling. The camera follows pause/rotation/pitch/zoom and UV flip controls. Only the framebuffer is written; raster depth is not populated. These two modes have no floor or reflections. Modes 3/4 add separate scenes (sections 15–16); `T` selects the current common renderers (section 10). `m` selects one/two cores and `g` controls adaptive band balancing. BVH resources are built lazily, prefer internal SRAM with PSRAM fallback and are released on return to raster. Entry logs report memory placement and build time.

`q` captures a normal frame and a counter-instrumented frame at identical camera and split, prints both times and color hashes plus per-core counters, and excludes the capture from FPS reporting. No per-node or per-triangle profiling checks in the non-profiled traversal (compile-time query specialization). Ordinary RT logs include FPS, render milliseconds, primary rays/s and per-core band times. Profiled rays/s includes primary and shadow queries and uses measured render wall time, not summed band times. These preview modes are diagnostic applications on top of BLAS; the native programmable pipeline is described in section 15.

Teto allocation: 1128 x 40 + 719 x 32 = 68,128 bytes (66.53 KiB), excluding borrowed original mesh and the existing framebuffer. BVH depth is bounded by the median split; traversal stack is local to each query. No BVH allocation while normal raster mode is active.

## 15. Native Ray Tracing Pipeline

Header `rt_pipeline.hpp`, namespace `mvk::rt`. The BLAS API from section 14 is unchanged; `BLAS::bounds(AABB&)` returns its root bounds. The new scene-level interface is independent of the rasterizer and MicroSPIR.

### Affine, instances and TLAS

`Affine::m[3][4]` is a row-major affine transform, initially identity. `point()` includes translation; `vector()` does not. `inverse(Affine&)` rejects singular or non-finite inverse matrices. Use well-conditioned, finite transforms. `Instance` contains `const BLAS* mesh`, `Affine transform`, 32-bit visibility `mask` (default all bits), and application-defined `material` (default zero).

`TLAS::nodeCapacity(n)` returns `2*n-1` for valid nonzero counts. Allocate `n` InstanceData entries, `nodeCapacity(n)` Nodes, and `n` uint32_t order entries. `build(instances,n,data,dataCapacity,nodes,nodeCapacity,order,orderCapacity)` copies instance descriptors into caller-owned storage, computes inverse transforms and conservative world bounds, builds a balanced median binary BVH. Each leaf holds one instance. All referenced BLAS and their backing arrays must outlive the TLAS and remain unchanged. `reset()` invalidates the borrowed references; does not free memory. Rebuild after changing instance transforms or BLAS bounds. No allocation, no refit yet. Queries and build must not overlap. Concurrent read-only queries are supported with distinct stats storage.

`closest(ray,SceneHit&,RayCull= None,mask=~0u,SceneStats*=nullptr)` and `occluded(ray,RayCull=None,mask=~0u,SceneStats*=nullptr)` test world-space rays. Instances with `(instance.mask & mask)==0` are skipped. Ray direction is not normalized during transformation, so local hit t equals world ray parameter even with nonuniform scale. `SceneHit.local` contains the BLAS hit, with frontFace adjusted for mirrored instances; `SceneHit.instance` is the original input array index. Ties choose the lower instance index then lower primitive ID. `surface(hit,Surface&)` resolves world position and normalized inverse-transpose normals, geometric normal flips with negative determinant; UV/color stay unchanged. `instance(index)` returns a borrowed pointer to the copied descriptor or null. `SceneStats.rays` counts scene queries including misses, `boxTests` TLAS box tests, `instanceTests` entered instances, and `blas` aggregates BLAS-level statistics (a scene ray may enter zero or multiple BLAS). Stats are additive; caller resets as desired.

### RayPipeline

```
Ray raygen(const Launch&, const void* uniforms);
Color closestHit(const Ray&, const SceneHit&, const Surface&,
                 const TraceContext&, const void* uniforms);
Color miss(const Ray&, const void* uniforms);
```

Launch has x,y,width,height. RayPipeline holds these three callback pointers, borrowed uniforms pointer, maxDepth (1..4; primary ray counts as depth 1), RayCull and instance mask. `TraceContext::trace(ray)` invokes a secondary ray with the same pipeline and increments depth; beyond limit returns black without querying. `TraceContext::occluded(ray,mask)` is an independent opaque shadow query (no recursive shader dispatch; explicit mask defaults to all bits). Miss callback is optional, otherwise black. Callbacks must be thread-safe for parallel rendering and not retain context references. No AnyHit, programmable intersection or shader binding table yet; material dispatch is done by the hit callback. Native C++ callbacks only.

`traceBand(scene,pipeline,RenderTarget,first,end,stats)` validates arguments and renders rows [first,end), using raygen, closest hit or miss and RGB565 pack. Only color attachment is written; depth and stencil are untouched. No raster viewport/scissor state is applied. Distinct bands can run on different cores, each with its own stats; synchronization and target lifetime are the caller's responsibility. The API does not allocate per ray. Recursion is bounded to 4 shader levels, but callbacks themselves must respect stack limits.

### Demo

Legacy mode 3, selected with `Y`, uses two BLAS (original Teto and two floor triangles), two instances and three TLAS nodes, native 160 × 128, one reflection bounce and directional shadow rays. Pitch with `i`/`k` to inspect reflections. `q` profiles TLAS and BLAS and prints paired color hashes. Modes 1/2 remain available for comparison. Mode 3 uses full ray tracing; fixed ray bias and FP32 intersections can cause edge artifacts. Device timing requires hardware measurement.

## 16. Teto RT Technology Demo

The core API is unchanged. `rt_demo.hpp` contains example application-level callbacks in `mvk::rt::demo`. `Settings` holds borrowed `const Texture* texture`, UV `flip`, `unlit`, `shadows`, `reflections`, `lightCount` (clamped to two by the shader), and `Light lights[2]` (position, RGB color, power). Keep settings and texture immutable and alive during parallel tracing. Use `RayPipeline::uniforms = &settings`, `closestHit = demo::shade`, `miss = demo::sky`, and `maxDepth = 2` for one secondary reflection. Supply your own RayGen. Instance material 0 is textured diffuse, 1 checker floor, 2 tinted reflective metal. The callbacks use world-space normals, finite-distance shadow rays, Schlick Fresnel, direct point lighting and simple specular highlights. RGB values are clamped before RGB565 output; this is not an energy-conserving PBR model. `demo::spawn` applies a fixed geometric-normal offset with sign chosen by outgoing direction; its tMax is a ray parameter (use normalized direction for world distances). No extra kernel requirements, no allocations in callbacks.

Legacy firmware mode 4, selected with `Y`, adds the sphere (86 vertices / 168 triangles) and two point lights. `U` cycles both effects on / shadows off / reflections off / both off. `q` profiles and prints paired hashes at a frozen camera. Mode 4 uses a wider camera than mode 3, so cross-mode performance is not an identical-workload benchmark. Use `U` at fixed pose for isolated effect cost. Sphere acceleration storage is allocated on demand and released with RT resources; the fixed TLAS descriptor arrays hold up to three instances and five nodes. No extra framebuffer. All RT modes retain the FP32 geometric limitations and fixed example ray offset. The same three-object scene is available in modes 5–7 using `J=2`; progressive accumulation is not implemented.

## 17. Hybrid visibility and ray shading

Header `hybrid.hpp` (`mvk::rt`), native callbacks. Opt-in visibility-buffer helpers share the rasterizer and native ray callbacks. The current firmware uses the indexed path in section 18; the expanded helpers below remain available as a reference implementation. `Settings::unlit` in `rt_demo.hpp` returns base material color before lighting, shadow or reflection work.

`HybridCamera` holds `origin`, orthogonal `right` and `up` vectors (world displacement per pixel at unit forward distance), unit `forward`, `width`, `height`, `nearZ` (default 0.1) and `farZ` (default 20). Its associated `RayGen` must return perspective rays with the same origin, direction `forward + right * (x+0.5-width/2) + up * (height/2-y-0.5)` and corresponding near/far t interval. No orthographic camera, arbitrary viewport or scissor in this helper.

`VisibilityPrimitive` maps a visibility ID to `{instance, primitive}` (original TLAS instance and BLAS triangle indices). `appendVisibilityMesh(vb, ib, transform, instance, vertices, indices, primitives, capacity, count)` appends world-space triangle vertices with one constant integer ID (red FP32 varying) and two barycentric weights (green/blue). `capacity` and in/out `count` are in triangles, initialized to zero. Allocate `3*capacity` Vertex records and uint16 indices, plus `capacity` mapping records. Returns false on invalid indices, pointers or capacity. Maximum 21,845 triangles because expanded indices are 16-bit. No allocation inside helper. Geometry must match corresponding TLAS instance exactly; regenerate after transform/mesh changes. No mask/cull/material-alpha support in this visibility helper; it is opaque and two-sided.

`rasterVisibilityBand(camera,vb,ib,target,bary,first,end)` rasterizes a disjoint row interval into existing color and depth attachments. Before calling, clear those rows to ID 0 and depth 1.0; color buffer temporarily holds raw uint16 IDs (zero = background), not RGB565. Extra `uint32_t bary[width*height]` contains two unsigned normalized 16-bit barycentric weights for each visible fragment. Ignore bary values for ID zero. Internal Device uses float-edge raster path with depth testing; raw FS565 callback records ID and barycentric weights. Does not use position-stream bins or fused opaque texture path. Returns false for invalid basic target/camera arguments; valid geometry, finite orthogonal camera basis and adequate arrays remain caller requirements.

`shadeVisibilityBand(scene,pipeline,target,bary,primitives,count,first,end,stats)` consumes visibility IDs and writes RGB565 back in place. Uses `TLAS::surface` for world position, interpolated normal/UV and geometric normal; recomputes frontFace and ray t from corresponding camera ray. Calls `ClosestHit` with `TraceContext.depth == 1`, or `Miss` for background. **No primary BVH query.** Callbacks may dispatch true shadow and reflection rays exactly as in full RT. SceneStats counts only those secondary queries. Input ID buffer is destroyed by shading, so rasterize again before re-shading. Caller ensures buffers are correctly sized; all original geometry, TLAS, pipeline, camera and uniforms must remain stable during both passes. Bands can render/shade concurrently if they own disjoint rows and independent stats. These helpers do not allocate during rendering. Barycentric quantization, raster top-left coverage and FP32 depth tie rules may differ from triangle RT at edges, so bitwise equivalence with Full RT is not guaranteed. Ray masks, any-hit, alpha and programmable intersection not implemented in visibility pass.

### Firmware behavior and validation

Current renderer, scene, lighting and legacy controls are listed in section 10. Modes 5/6/7 share scene selection and material callbacks. Mode 7 forces secondary rays off and maps nonzero lighting selections to direct lighting. Mode 6 with lighting 0/1 also issues no secondary queries; with lighting 0, the direct unlit shortcut normally bypasses visibility shading. Scene 0 has no reflective material, so reflection-enabled settings need not emit reflection rays.

The firmware uses indexed geometry, position caches and shared bins (section 18), rather than allocating the expanded triangle stream described by the reference helpers above. Packed barycentrics and mapping are allocated for modes 6/7; allocation failure falls back to Full RT (mode 5). Sphere BLAS is reused or released on scene changes. Approximate additional scene-2 memory with existing Teto caches is 139.3 KiB, including optional 40 KiB sky, 80 KiB barycentrics, mapping and indexed scene data. Fallback allocations may increase it. No extra RGB565 framebuffer is required.

Host reference tests cover overlapping triangles with exact RGB565 match, and a complete three-object scene with zero visible-instance disagreements, 2 RGB565 pixels differing out of 20,480, and scene queries reduced from 52,156 to 31,677 for a specific pose. Indexed float visibility matches expanded IDs/depth/barycentrics; fixed edges differ at 18 primitive IDs in that test, and direct/fixed-visibility unlit output differs at one RGB565 pixel. Profiled/unprofiled hybrid outputs match; the no-secondary-ray mode reports zero scene queries. These are host correctness results, not universal pixel equivalence or hardware FPS guarantees.

## 18. Unified indexed raster passes

The current firmware reuses indexed geometry and Device caches for scene raster and hybrid passes. The `appendVisibilityMesh` / `rasterVisibilityBand` reference helpers in section 17 remain available, but are not the current firmware path.

### `Pipeline::primitiveColor`, `Pipeline::primitiveBase`

Opt-in per-draw primitive attributes: `primitiveColor = true` replaces the color varying for each triangle in the bound index buffer, before clipping. At corners 0,1,2 the value is `(id,0,0)`, `(id,1,0)`, `(id,0,1)`. `id = primitiveBase + indexOffset/3 + 1`; ID zero reserved for background. Perspective-correct interpolated green/blue are the original triangle's barycentric weights u,v, including clipping. The red ID is constant, not a normalized RGB component. Set `attributes = AttrColor`, avoid fused texture state, and use an appropriate raw `FS565` or other fragment shader. To store IDs in a uint16 attachment, require `primitiveBase + indexCount/3 <= 65535` and round to nearest ID; general FP32 IDs must stay exactly representable. Existing color varyings are replaced, so do not simultaneously use them for material color. The new option is supported in legacy, prepared, position-stream and binned paths; ordinary pipelines default to false. With optimized fixed edges and a raw callback, a dedicated span path supplies the constant ID and two weights only. The raw callback has the same lifetime/thread-safety contract as other FS565 callbacks; no new per-pixel condition in ordinary fused texture loop.

### `mvk::IndexedPassCache` (microvk.hpp)

Non-owning convenience object that reuses the existing Device mechanisms. Caller provides `first` (unique-position first-vertex indices), `map` (one entry per index), `projected` (one Projected per unique position), `count`, optional compact `positions` (one Vertex per unique position in remap order) and `uv` (one Vec2 per original vertex). Build first/map once with `Device::buildPositionRemap`, rebuild after position/index topology changes. Use 16-bit compatible geometry. Cache does not allocate or own any buffer. Use a pass-through `positionVertex` pipeline, no AttrNormal, matching vertex/index buffers, target, viewport, uniforms and pipeline state on all Devices. Call `prepare` every frame after binding those states; call `classify` after all projection jobs complete. `bins[0/1]` need capacity for their respective non-overlapping triangle ranges; `binCount[0/1]` holds results. `bindDraw` binds the shared records and optional bin lists before each band; use false to disable bins. It clears any legacy prepared vertex cache binding. The two bin ranges must cover the desired triangles once in original order. Do not mix bins from another draw or change culling/viewport before drawing. Cache preparation and bin writes may run concurrently on separate Device objects with disjoint ranges and bin parts; finish preparation before classification and classification before rendering; no cache writes while rendering.

```cpp
// After building remap, assigning cache buffers and binding a compatible pipeline,
// geometry, uniforms and target to each Device:
cache.prepare(dev, 0, cache.count);
cache.classify(dev, 0, triangleCount / 2, 0);
cache.classify(dev, triangleCount / 2, triangleCount, 1);
cache.bindDraw(dev, true);
dev.drawBand(0, target.height);
```

### Indexed visibility / direct material rendering

`visibilityUniforms(camera,bary)` produces the borrowed camera state, clip basis and projection scale; initialize optional `texture`, `material`, `flip` for direct material helpers. `visibilityPosition` is a position-only VS; `visibilityVS` passes color/UV/normal unchanged. Camera and attachments must remain alive during rendering, with finite orthogonal camera basis as in section 17. `bindVisibilityPass(device,vb,ib,uniforms,fixed=false,base=0,cull=CullMode::None)` configures an optimized Device pipeline, automatic primitive color, depth testing and raw visibility writer. Geometry must be world-space and indexed. For each draw use `base` equal to the first mapping table index for its triangles; append `{instance,primitive}` in original triangle order. Clear color to ID 0 and depth 1 before drawing all objects, not between objects. `uniforms.bary` must be a writable packed `uint32_t` attachment matching the camera/target dimensions. Optional IndexedPassCache supports shared preparation/binning. Draw bands to disjoint rows. Fixed mode uses Q28.4 coverage (can differ from float coverage at edges); select float for comparison with the old reference. After all relevant draws in a band, call `shadeVisibilityBand` with the mapping. Its optional trailing `const uint16_t* background` (after stats) can point to an immutable target-sized RGB565 miss image; ID-zero pixels copy from it instead of invoking raygen/miss. Use only if the background matches the current camera/pipeline.

`bindDirectUnlitPass(device,vb,ib,uniforms,fixed,cull=CullMode::None)` is an example application material binding: material 0 nearest RGB565 texture (optional V flip, actual texture pointer required for fused path), material 1 checker using world XZ coordinates carried in UV, material 2 constant metal color. No visibility ID/barycentric attachment needed by this draw. Uses the normal optimized `Device` with `AttrUV` and position-only VS, and fused sampler for material 0 when fixed edges are active. It is not a replacement for arbitrary user FS or alpha materials. Clear depth to 1 before drawing. For the demo, initialize color with cached sky before drawing; alternatively use `shadeRasterBackground(pipeline,target,first,end,background=nullptr)` after drawing, which fills only untouched depth pixels. Generic background fallback invokes raygen/miss when available, or black. Requires normal Less depth test/write and far clear value 1; not for arbitrary depth state.

### Firmware / benchmark

Modes 6/7 use indexed position caches and shared triangle binning, SIMD clear and fixed edges by default. `C` toggles backface culling for scene raster/visibility only (default off, matching two-sided RT visibility), `D` toggles direct unlit path (default on). `I=0` is Unlit; `I=1` is actual direct lighting, and mode 7 maps I=2..4 to direct without BVH queries. Mode 6 unlit also uses the direct path. `v`,`9`,`p`,`e`,`o` allow isolated A/B tests; `o` in scene passes disables position-cache use, while optimized fragment selection remains enabled. `f` only affects direct UV texture interpolation and is approximate/off by default. Mode 0 uses the original fast raster camera, culling and flat background; do not assume same workload as scene raster. Lit mode retains generic surface reconstruction and shader arithmetic; no new shader compiler or optimized RT BVH in this version. All scene buffers borrowed for the frame and freed/reused at renderer/scene change. Sky is an application-specific 40 KiB optional cache, not a generic RT optimization; canonical-yaw gradient is mathematically azimuth invariant but FP32 rounding may differ from actual-yaw sky. Additional memory normally about 139.3 KiB for scene 2 including existing-position-cache reuse; fallback allocations can increase it.

Profiler fields `prep`, `bins`, `sky` in ms are separate from band timings; `direct` indicates forward unlit path. Cache update performed before diagnostic paired timings to avoid contaminating overhead; regular frame render time includes sky update. The portable test suite covers indexed rendering and hybrid reference comparisons. It does not compile the firmware demo, driver or Xtensa assembly. Validate target compilation, RT/scene FPS and dual-core scheduling separately; see [development notes](DEVELOPMENT.md).
