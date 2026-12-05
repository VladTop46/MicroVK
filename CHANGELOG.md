# Changelog

Historical release notes, newest version first. Commands, memory figures and validation statements describe each release at the time; use the [README](README.md) and [current API reference](docs/API.md) for this snapshot. API section numbers in these notes refer to the original documents.

## 0.6.3.1 — Unified Raster Performance

- Core `Pipeline::primitiveColor` and `primitiveBase` supply primitive IDs and original perspective-correct barycentrics via the color varying, including clipped triangles. No expanded per-triangle mesh is necessary. A fixed-edge span specialization skips outside pixels and interpolates only the required weights.
- Public `mvk::IndexedPassCache` binds the existing position/projection/UV streams and shared triangle bins for any compatible pass-through pipeline. Modes 6/7 now use the same Device paths as the original rasterizer. Original Teto vertex/index data and existing position/UV/projection/bin allocations are reused; the floor and sphere have small transformed indexed vertex buffers. Projection and classification are split across the two cores when available, with a synchronization point before band rendering.
- Scene raster and hybrid with lighting 0 (unlit) draw direct RGB565 using the ordinary fused texture loop, avoiding the visibility buffer, material reconstruction, and per-pixel ray generation. The floor uses procedural world XZ UV and the sphere a constant color. Lit scene raster and hybrid use optimized visibility and the existing shared hit shader. No BVH queries in raster-only mode.
- The demo's azimuth-invariant gradient sky is cached at canonical yaw zero, regenerated on pitch/FOV/scene changes. Direct raster copies sky into the band before geometry; visibility shading reads cached pixels for misses. Optional PSRAM sky allocation failure falls back to the original miss shader. Small floating-point differences from actual-yaw sky are possible. No approximation to perspective UV unless `f` is explicitly enabled.
- Mode 0 and old RT modes are preserved. No BLAS/TLAS changes. Scene raster/visibility defaults to two-sided materials, unlike the default mode-0 backface culling. New controls (uppercase): `C` scene cull on/off, `D` direct unlit on/off for A/B (off restores visibility+shade, not the old expanded mesh). Existing `v` projection, `9` bins, `p` parallel projection, `e` fixed/float edges, `o` cache optimization, `m` cores and `g` balance also affect scene passes as applicable. `f` approximate affine UV applies only to direct texture mode. Original RT modes and mode 5 are unaffected by C/D.
- New log fields: `prep` shared projection preparation, `bins` shared binning, `direct` forward unlit path, `sky` sky cache update (all times in ms except direct). Band times include drawing and shading; visibility times include clear/draw, not shading. `q` prepares sky once before normal/instrumented capture, excludes sky update from the overhead comparison; ordinary Render includes sky time. Geometry timings are wall time, not summed core times.
- Typical additional scene-2 memory with existing Teto caches: about 139.3 KiB (including 40 KiB optional sky, 80 KiB bary attachment, 10.14 KiB mapping, indexed floor/sphere data and caches). Previously 280.28 KiB. No per-frame allocations. Caches prefer internal SRAM and fall back to PSRAM; unavailable mesh cache/bins use uncached/unbinned indexed rendering. Bary/map allocation failure retains the Full RT fallback. Lit mode still reconstructs surfaces and does real point-light/specular work, so is not expected to match unlit FPS.
- Host validation: all 20 test executables pass; 108 indexed/expanded comparisons exact ID, depth, barycentric data (fixed/float, clipping, base IDs, bands); actual full scene 772 unique positions, float path exactly matches old visibility; fixed edges change 18 primitive IDs vs float, direct unlit vs fixed visibility changes one RGB565 pixel at test pose. Mode-0 hash remains `4b4ed954cfc8b303`. Single-core firmware smoke test with Arduino/DMA stubs covers scenes 0..2, modes 6/7, all lighting selections, capture hashes, mode switching. No ESP32 target compilation or device FPS claim.

## 0.6.3 — Hybrid Rendering / independent scene controls

| Key | Action |
| --- | --- |
| `T` | 0 original raster -> 5 Full RT -> 6 Hybrid -> 7 scene raster (secondary rays off) -> 0 |
| `J` | Scene 0 Teto, 1 mirror floor, 2 technology demo (modes 5–7) |
| `I` | Lighting 0 unlit, 1 direct, 2 shadows, 3 reflections, 4 both (default) |
| `Y` | Original modes 1–4 -> 0, preserved for comparisons |
| `U` | Original mode 4 shadows/reflections toggle |
| `q` | Profile identical pose, split and settings; visibility and RT timings, query counters, hashes |
| `w` | Common FPS overlay (including all RT and target/stencil modes); one decimal below 10 FPS |

Modes 5/6 use same camera, geometry and material callback. Hybrid renders opaque two-sided visibility IDs and packed barycentric weights using existing rasterizer, then reconstructs only winning surfaces and invokes native RT shader; only shadow/reflection rays enter BVH. Mode 7 forces those rays off. Scene selection independent in modes 5–7; normal fast raster mode 0 remains for original benchmark. No modifications to raster, BLAS or TLAS kernel sources. Existing RT algorithms remain accessible via Y. No upscaling or lowered resolution. CPU remains 240 MHz (logged at boot), no overclock.

Memory: visibility buffers and expanded triangle stream allocated in PSRAM only in modes 6/7, approximately 254–280 KiB additional memory. Color/depth reused; failure falls back to Full RT. Sphere storage reused or released on scene switches. Visibility pass is initial float-edge implementation, not fused fast texture path. Barycentric quantization and coverage can cause slight differences relative to Full RT; no bit-identical guarantee, alpha-aware visibility or arbitrary raygen support.

Host validation: overlapping triangles exact RGB565 match, zero primary queries; three-object scene 0 visibility instance disagreements, 2 RGB565 pixels differ out of 20,480, 52,156 -> 31,677 scene queries, profile/no-profile equality, no-secondary-ray mode emits zero queries. Opaque baseline hash `4b4ed954cfc8b303`. See section 23 of [API.md](docs/API.md). No Xtensa firmware build or hardware FPS validation in this environment.

## 0.6.2 — Teto RT Technology Demo

- `T` cycles modes 0..4; modes 0..3 retain the 0.6.1 rendering algorithms. New mode 4 is a full ray-traced scene with the original textured Teto, checker floor and a 168-triangle smooth-normal metal sphere, each with its own BLAS. Three instances, five TLAS nodes. The demo camera is framed wider and slightly elevated by default; `r` resets it and normal orbit/zoom keys still work.
- Two colored point lights with distance attenuation, finite-length geometric shadow rays, Blinn-Phong highlights, Schlick Fresnel reflection weighting on floor/sphere, tinted metal reflections and a gradient environment. This is illustrative direct lighting, not a physically complete PBR or path tracer. One reflection bounce, full 160x128, no rasterization or upscaling in mode 4.
- `U` cycles shadows/reflections: both on, shadows off, reflections off (shadows on), both off. Only mode 4 uses these flags. Compare at fixed camera with `q`, which reports TLAS and BLAS counters and both color hashes. These modes change image quality; not equivalent optimizations.
- Sphere BLAS arrays allocated on entering mode 4 (internal SRAM preferred, PSRAM fallback), released on returning to mode 0. No extra full-frame buffers; the small expanded TLAS arrays and shader settings are static. Build/allocation failure returns to raster and frees RT resources.
- `include/rt_demo.hpp` provides example native material callbacks; `include/rt_sphere.hpp` is the static demo mesh. No changes to rasterizer, BLAS or TLAS kernel. No alpha-aware RT, soft shadows, GI or hybrid rendering yet. Firmware build and actual board speed unverified.
- Host verification: all 18 test suites passed, then the demo test was strengthened and rerun at the exact default mode-4 camera. All three instances are visible (1231/9651/271 primary-hit pixels); profiled split-band output matches unprofiled full-band output, with 52,156 scene queries. Turning off shadows changes 2,173 pixels; turning off reflections changes 9,777. Opaque raster hash remains `4b4ed954cfc8b303`.

## 0.6.1 — TLAS and native ray tracing pipeline

`rt_pipeline.hpp` / `rt_pipeline.cpp`: caller-owned instance BVH, affine transforms (including nonuniform scale and mirrors), visibility masks, world-space closest/occlusion queries and surface reconstruction. Native programmable RayGen, ClosestHit, Miss callbacks, bounded secondary rays (1–4 total shader levels), RGB565 render-target band dispatch. Optional independent TLAS and BLAS counters. See docs/API.md section 21.

`T` adds mode 3: Teto + reflective checkerboard floor, full RT with one reflection bounce and directional shadow rays, two cores and adaptive split. Original modes 1/2 and raster remain unchanged for comparison. No AnyHit, path tracing, hybrid rendering or refit yet. No target build or real FPS measurements here. Host suite: all 17 test programs passed, including affine inversion, shared BLAS, mirrored winding, masks, near-hit selection, recursion limit and split/profile color equivalence. Raster core source unchanged; opaque hash `4b4ed954cfc8b303`.

## 0.6.0 — native ray query / BLAS

First real triangle RT implementation in MicroVK. `include/raytrace.hpp`, `src/raytrace.cpp`; see `docs/API.md` section 20. Caller-owned compact 32-byte AABB BVH nodes, 40-byte precomputed triangles, median split <=4 triangles/leaf, iterative near-first traversal, nearest hit / early-exit occlusion, barycentric surface interpolation, front/back culling and opt-in per-core counters. No heap allocation by BLAS, no modifications to rasterizer or mesh. Teto BVH: 719 nodes, 1128 triangles, 68128 bytes (66.53 KiB). `T` cycles raster / primary-ray textured Teto / lit Teto with real self-shadow rays / raster. Native 160x128, no upscaling. `q` profiles identical pose twice (color hashes, rays, box and triangle tests, stack peak); `m` and `g` control core count and adaptive split. BVH allocations lazy, prefer internal SRAM with PSRAM fallback; release when leaving preview. The preview is not a full programmable RT pipeline. TLAS/instances and raygen/hit/miss dispatch come next. FP32 triangle intersections are not watertight; no alpha-aware occlusion or reflection/path tracing yet.

Host `bash tools/test_host.sh`: all 16 suites passed; unchanged opaque hash `4b4ed954cfc8b303`. RT test compares 6000 deterministic rays against independent FP64 brute force on Teto, includes nearest/any, front/back, interval, invalid input, tie, barycentrics, counter/no-counter equivalence. 2278 hit rays, 42740 triangle tests for 6000 closest queries (vs 6768000 brute force candidates), max observed stack 9. These are CPU host correctness results, not ESP32 performance. ESP32 target toolchain/hardware not available here; board build, demo FPS and watchdog behavior still to be verified.

## 0.5.2 — Texture & Sampler Update

Opt-in `SamplerState`, `TextureView`, `MipLevel` API in `include/sampler.hpp`: independent Repeat/Clamp/Mirror/Border addressing, nearest/bilinear, explicit LOD and supplied-gradient LOD, nearest or linear mip selection, RGB565/A8 mip builder (caller-owned storage). Legacy fused opaque rendering unchanged. `M` cycles legacy, clamp, mirror, mip nearest, trilinear; `L/K` adjust LOD. Teto mips (43690 bytes) allocated lazily in PSRAM and freed when returning to legacy. Generic sampling is not optimized for the ESP32 yet. See docs/API.md sections 18–19. Native RT/BVH work is now planned immediately after this release; SPIR-V integration later. No implicit raster derivatives or RT in this version. Host tests via tools/test_host.sh; ESP32 firmware build and performance not verified here.

## 0.5.1 — render targets, viewport, stencil

- Borrowed `RenderTarget` attachments: RGB565, FP32 depth, optional A8 stencil. Switch dimensions and storage without copying; sample an offscreen color attachment as a regular Texture after rendering.
- `Viewport`: inset rectangle and configurable (including reversed) depth range. Both projection cache paths and clipped geometry use the mapping; changing target/viewport invalidates projection/bin bindings. Default mapping preserves old arithmetic.
- Stencil compare/read/write masks and all eight operations, separate fail/depthFail/pass actions. Opt-in extended path uses late tests to preserve alpha discard semantics. Single shared front/back stencil state. `clearStencil()` and `clear()` support attached stencil.
- Demo `V`: viewport inset; `R`: normal / render-to-texture / stencil mask. R demos single-core, lazy PSRAM allocation, no normal FPS/profiler samples.
- Host regression: `bash tools/test_host.sh`. Opaque hash unchanged (`4b4ed954cfc8b303`). New `test_targets` covers all geometry paths and fixed/float edges. Board compilation and FPS still require verification.
- Updated [API reference](docs/API.md), section 17.

## 0.5.0 — programmable fragment state

Based on the user-supplied final 0.4.8-dev (4) archive, not the older 0.4.8 release.

- Explicit `CullMode` and `FrontFace`, preserving legacy `cullBack` behavior by default in every geometry path, including bins and clipped triangles.
- Opt-in `FragmentState`: independent depth writes, eight depth comparisons, color-write control, alpha test, source-alpha and additive blending. `FSRGBA` may replace the RGB shader; a depth-only draw may omit its fragment shader entirely. Rejected alpha fragments modify neither color nor depth.
- `AlphaTexture`: RGB565 + optional A8 plane, Repeat, nearest/bilinear. No additional framebuffer required. All blending is into RGB565; destination alpha is not stored.
- Scissor intersected with framebuffer and band; independent `clearColor()` and `clearDepth(value)`.
- The legacy opaque path uses a separate compile-time specialization with the original fused loop; extended fragment state uses the general rasterizer instead. No claim of identical device timing until measured. Approximate affine/incremental and experimental edge SIMD paths are disabled for extended state.
- Demo keys `A` cycle opaque/cutout/alpha/additive (shader 3), `S` toggle scissor, `F` reverse front winding. Existing `c` remains cull on/off. Alpha modes default off; blending demo intentionally does not sort triangles.
- Fixed an inherited one-core triangle-bin capacity bug: bin both halves into their existing half-sized lists instead of writing all survivors into list A.
- Documentation: [docs/API.md](docs/API.md). Host suite: `bash tools/test_host.sh`.
- Source archive excludes stale `.pio` and generated IDE metadata. Flash using the supplied PlatformIO config. Firmware build and actual board FPS are not verified here.

## 0.4.8-dev: position stream

- Position-only vertex stage: `Pipeline::positionVertex` (must return exactly `vertex(v,u).clip`, depend only on position and uniforms, and the VS must pass color/uv/normal through). `Device::buildPositionRemap` deduplicates positions bit-exactly (Teto: 682 unique of 2185) and renumbers them by first use in the index buffer. `preparePositionRange` fuses VS, outcode and projection into one 20-byte record per unique position. The rasterizer reads color/uv from the vertex buffer, so no Varying cache is needed.
- Used when `o` (optimized) and `v` (projection cache) are on, scene 8, and the shader does not need normals (shaders 0-3, 7). Lit/normal/VM shaders and scenes 1/2/7 use the previous Varying cache, which is now allocated lazily on first use (about 149 KB of internal SRAM stay free otherwise). Startup log line: `Position stream: ...`.
- Clipped triangles recompute clip positions through `positionVertex`; accepted triangles are culled (area, degenerate, band rows) from cached positions before any attribute is touched.
- `raster()` split into `raster()` (projection from Varying) and `rasterScreen()`. Front faces are `area>0` in y-down screen space (clockwise in y-up clip space); `cullBack` removes `area<=0`.
- Tests: `test_posstream` compares 3072 renders (cull on/off, fixed/float edges, clipping, four band splits) bit-for-bit against the Varying-cache path, plus the cull convention. All suites also pass under ASan/UBSan. `main.cpp` was run on the host against stubbed Arduino/FreeRTOS/SPI: position-stream and legacy frames hash identically at four poses (single-core fallback; the dual-core `JobPreparePos` branch is untested). Xtensa build and board timing unverified.
- Risk to watch: per-triangle attribute reads now hit the vertex buffer in flash instead of the SRAM cache. If Project/Setup time rises on the board, add a compact SRAM attribute stream (uv only, 8 bytes per vertex).

## 0.4.8-dev (2): UV stream and fused textured loop

- `bindUVStream`: with the position stream and `attributes==AttrUV`, triangle setup reads UV from a 17.5 KB SRAM array instead of the 48-byte `Vertex` in flash (the 0.4.8 profile showed Projection at 800-870 cycles/call after the position stream removed the SRAM `Varying` cache). Clipped triangles still read the vertex buffer.
- `Pipeline::texture565` / `textureFlipV`: fused loop for UV-only, nearest, RGB565 pipelines (`optimized`, fixed edges). Same arithmetic as the generic path but no `Fragment` initialisation, no indirect shader call and no libm `floor` (integer-conversion `fastFloor`, exact for |x|<1e9). Bit-identical to the `fragment565` path in 864 host renders (flip on/off, cull on/off, clipping, bands). Under profiling the fused loop reports the whole fragment as `Shade` (Interp/Depth/Store show zero calls except Store count).
- `f` / `Device::affineUV`: in triangles whose max/min 1/w is at most `affineRatio` (1.05) UV is interpolated linearly: no per-pixel divide. Approximate: 0.26% of all pixels differ from exact in the host test (mostly one-texel shifts). Default off.
- Log: `proj` replaced by `path pos|legacy` and `affine`.
- Not verified: Xtensa build, board timing, whether the compiler fuses multiply-add differently from the generic path (would give rare 1-ulp differences on the board only).

## 0.4.8-dev (3)

- Culling is on by default (key `8` no longer turns it off).
- Unique-position vertices (682 x 48 B ≈ 32 KB) are copied to SRAM (`Device::bindPositionVertices`) so the VS stage stops reading the flash cache.
- `include/fastmath.hpp`: exact `fastFloor/fastCeil/fastRound` (identical to libm, tested on 20M values) in setup and band reject.
- Band reject/cull/`iw` checks are now one branch without libm calls; new profile stage `Reject`.
- Fused loop leaves a row after the first inside→outside transition; Coverage is now row time minus Shade ticks.
- Tests: `tests/test_fastmath.cpp`; all earlier suites, ASan/UBSan and the legacy hash `3b175e118d508253` unchanged.

## 0.4.8-dev (3b)

- Default SPI clock 60 MHz (artifacts start at 61 on the reference display).
- Fused loop: the inside span of every row is computed exactly from the three edge half-lines with integer division (`spanEdge`) instead of scanning pixels; bit-identical to the previous loop (864 renders).

## 0.4.8-dev (3c)

- Triangles that need clipping but whose screen-space hull (all w>0) misses the current band are skipped before `clipPolygon`; exact, because clipped points stay inside the projected hull. Profile prints full-clip / skipped counts per band.

## 0.4.8-dev (4): triangle bins and FPS overlay

- `Device::binTriangles` / `bindTriangleBins`: one per-frame pre-pass classifies triangles (outcode reject, `iw`, degenerate/cull, screen hull) and keeps only survivors, in order. The two cores bin half of the triangles each in parallel; band drawing then visits only survivors (hundreds instead of 1128 per core). Bit-identical to the unbinned path (`tests/test_bins.cpp`, 3840 renders). Key `9` toggles bins. Cost: 2 x 6.8 KB SRAM lists.
- Profile: Fetch/Clip/Reject now measure the bin pre-pass; Triangle setup/Coverage/Shader stay in the band pass.
- FPS overlay (`include/overlay.hpp`, 3x5 font, top-left, updated every 250 ms): key `w` toggles it. It is drawn into the framebuffer before submit, so it costs a few microseconds.

## 0.4.7: adaptive bands and projection cache

- `g`: adaptive split on/off (resets to row 64). Each normal dual-core frame measures the two band durations; the next split moves by at most 3 rows, with a 0.5 ms deadband and limits 16..112. The diagnostic pair freezes the split. No per-pixel instrumentation added.
- `v`: projection/outcode cache on/off. A separate 20-byte record per vertex (43,700 bytes for Teto) is allocated in internal SRAM if possible, otherwise PSRAM. If unavailable, the old path is used. Cache preparation runs on both cores when parallel VS is enabled; VS cache timing includes projection preparation. Clipped primitives use the old projection path for newly generated vertices. Fixed-point rounding stays in triangle setup.
- Both features enabled by default; `g` and `v` off restores the previous rendering algorithm. SIMD clear/swap defaults and profiler retained. No shared triangle buffer.
- Log: `proj`, `balance`, `nextSplit`, `band0`, `band1`; band times are last-frame values, not averages. Band times are relevant in dual-core render mode. Profile reports the actual split used.
- Exact binary32 comparison of all 12 vertex components found 2185 unique vertices out of 2185. Teto asset unchanged (including indices and texture).
- Host tests: all previous five suites and new projection test passed. New test compares full-frame baseline against cached split-band rendering for 48 combinations of split, pose, zoom and edge mode, including clipping; RGB565, depth and fragment counts match exactly. Firmware and FreeRTOS scheduling not tested on hardware.
- For A/B: pause rotation, reset pose, turn `g` and `v` off, capture baseline, turn `g` on and wait for split to settle, then capture; turn `v` on and repeat. Compare total Render, VS cache and raster normal. PSRAM fallback may be slower; see startup allocation log.

## 0.4.6 — one-shot profiler

`q` captures a diagnostic frame (outside bandwidth mode). It first draws the ordinary raster path, then clears and repeats the same geometry, uniforms, and camera with instrumented rasterization. Vertex cache is reused. The two paths are separate template instantiations; normal pixel loops have no profiling reads/counters. Diagnostic frame excluded from FPS reporting, and animation clock reset after printing. Each band has independent cycle totals, call counts and bounding-box area histogram. Times assume 240 MHz; per-core totals must not be added as wall time. Coverage includes row setup; depth includes barycentric weights; shader includes texture sampling and packing. Stage timings include instrumentation and interruptions; unattributed time includes counter updates, loop control and other overhead. Texture sampling not independently timed. Clock delta calibration is a lower bound, not a correction. For profiling, turn off experimental h/a paths; they remain available for normal rendering. SIMD clear and byte swap enabled at boot if self-tests pass. No changes to geometry or resolution. Host regression tests including exact frame/depth comparison of instrumented and normal paths pass. ESP32 build and real overhead unverified.

## 0.4.5 — SIMD experiments
Based on 0.4.4, no shared triangle setup. Native 160x128, original mesh and texture.

- `n`: clear, byte swap, edge row microbenchmarks and self-tests. Discard the first FPS report afterwards (benchmark time affects it).
- `x`: PIE clear; `u`: PIE RGB565 byte swap; `h`: PIE edge row generation; `a`: incremental perspective-correct UV/depth (FP32, fixed edges, UV-only pipelines). All default off. New PIE modes enable only after self-test passes.
- `space`: freeze model rotation; `r`: reset camera; `e`: fixed/float edges; `8`: Teto.
- Edge batch only for rows >=16 and <=160 pixels. PIE generates signed 32-bit edge values; coverage and shading remain scalar. Additional memory traffic may outweigh vector arithmetic.
- Incremental UV/depth computes gradients for U/W, V/W, 1/W and depth and still divides per fragment. FP32 rounding changes are possible; host test observed 1 different RGB565 pixel out of 20480, max depth delta 1.97e-6 and 8 additional passing fragments.
- Byte swap uses 16-pixel aligned blocks, scalar fallback. DMA staging allocated with 15 spare bytes for alignment and lives for the lifetime of the display.
- Host regression tests and scalar emulation passed. Xtensa assembly and firmware not compiled on host; self-tests on the board are necessary. No full coverage SIMD or SIMD FP32 claimed.
- PIE instruction reference: https://github.com/espressif/esp-dl/blob/master/tools/agents/skills/esp32s3-pie-simd/references/pie_instruction_set.md
