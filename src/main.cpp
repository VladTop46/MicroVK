#include <Arduino.h>
#include <algorithm>
#include <cstring>
#include <esp_heap_caps.h>
#include "st7735_dma.hpp"
#include "microvk.hpp"
#include "simd.hpp"
#include "model.hpp"
#include "teto.hpp"
#include "shader_vm.hpp"
#include "overlay.hpp"
#include "raytrace.hpp"
#include "rt_pipeline.hpp"
#include "rt_demo.hpp"
#include "hybrid.hpp"
#include "rt_sphere.hpp"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
using namespace mvk;
constexpr int W = 160, H = 128;
ST7735DMA tft;
alignas(16) uint16_t fb[W * H];
alignas(16) float depth[W * H];
Device gpu(W, H, fb, depth), worker(W, H, fb, depth);
static TaskHandle_t renderTask = nullptr, mainTask = nullptr;
static bool dual = true;
static bool profileRequested = false;
static bool balance = true, projectionEnabled = true;
static int splitRow = H / 2;
static uint32_t workerRasterUs = 0, mainRasterUs = 0;
static Projected *projectionCache = nullptr;
// Position stream for Teto: one projected record per unique position (682 of 2185 vertices); legacy Varying/Projected caches are lazy.
static Projected *posProjection = nullptr;
static uint16_t *posFirst = nullptr, *posMap = nullptr;
static size_t posCount = 0;
static bool posReady = false;
static Vec2 *posUV = nullptr;
static Vertex *posVerts = nullptr;
static bool usedPosPath = false, affineMode = false;
static bool prepareProjection = false;
enum WorkerJob { JobRaster, JobPrepare, JobPreparePos, JobBin, JobRT, JobRTPrepare, JobRTBin };
static void drawRTWorker();
static void prepareRTGeometry(int);
static void binRTGeometry(int);
static TriBin *binListA = nullptr, *binListB = nullptr;
static size_t workerBinFirst = 0, workerBinEnd = 0, workerBinCount = 0;
static bool binMode = true, overlayOn = true;
static volatile WorkerJob workerJob = JobRaster;
static Varying *workerPrepDst = nullptr;
static size_t workerPrepBegin = 0, workerPrepEnd = 0;
static bool fast = true;
static Varying *vertexCache = nullptr;
static size_t cacheCapacity = 0;
static void renderWorker(void *) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (workerJob == JobRT) {
            drawRTWorker();
        } else if (workerJob == JobRTPrepare) {
            prepareRTGeometry(1);
        } else if (workerJob == JobRTBin) {
            binRTGeometry(1);
        } else if (workerJob == JobBin) {
            workerBinCount = worker.binTriangles(workerBinFirst, workerBinEnd, binListB);
        } else if (workerJob == JobPreparePos) {
            worker.preparePositionRange(posFirst, posProjection, workerPrepBegin, workerPrepEnd);
        } else if (workerJob == JobPrepare) {
            worker.prepareVerticesRange(workerPrepDst, workerPrepBegin, workerPrepEnd);
            if (prepareProjection)
                worker.prepareProjectionRange(workerPrepDst, projectionCache, workerPrepBegin,
                                              workerPrepEnd);
        } else {
            worker.stats = {};
            uint32_t t = micros();
            worker.drawBand(splitRow, H);
            workerRasterUs = micros() - t;
        }
        xTaskNotifyGive(mainTask);
    }
}
struct Uniforms {
    float ca, sa, cb, sb, time, zoom, centerY, centerZ;
};
int scene = 8;
// Position math is shared: the position-only stage must return exactly vertexShader(...).clip.
static inline Vec4 vsClip(const Vertex &v, const Uniforms &u) {
    auto p = v.position;
    p.y -= u.centerY;
    p.z -= u.centerZ;
    float x = p.x * u.ca - p.z * u.sa, z = p.x * u.sa + p.z * u.ca, y = p.y * u.cb - z * u.sb;
    z = p.y * u.sb + z * u.cb + 4.f;
    return {x * u.zoom * H / W, y * u.zoom, (z - .1f) * 20.f / 19.9f, z};
}
Vec4 vertexPosition(const Vertex &v, const void *ptr) {
    return vsClip(v, *static_cast<const Uniforms *>(ptr));
}
Varying vertexShader(const Vertex &v, const void *ptr) {
    auto &u = *static_cast<const Uniforms *>(ptr);
    return {vsClip(v, u),
            v.color,
            v.uv,
            {v.normal.x * u.ca - v.normal.z * u.sa,
             v.normal.y * u.cb - (v.normal.x * u.sa + v.normal.z * u.ca) * u.sb,
             v.normal.y * u.sb + (v.normal.x * u.sa + v.normal.z * u.ca) * u.cb}};
}
Color basicShader(const Fragment &f, const void *) {
    return f.color;
}
Color waveShader(const Fragment &f, const void *ptr) {
    auto &u = *static_cast<const Uniforms *>(ptr);
    float a = .55f + .45f * cosf(f.x * .16f + f.y * .11f - u.time * 4.f);
    return {f.color.r * a, f.color.g * a, f.color.b * a};
}
Color gridShader(const Fragment &f, const void *) {
    float a = ((int(f.x) / 4 + int(f.y) / 4) & 1) ? .55f : 1.f;
    return {f.color.r * a, f.color.g * a, f.color.b * a};
}
// Same wave as native shader 1, expressed in VM instructions.
static const Instr waveCode[] = {
    {Op::Input, 0, 0, 0, 0},    {Op::Input, 1, 1, 0, 0},    {Op::Uniform, 2, 0, 0, 0},
    {Op::Const, 3, 0, 0, .16f}, {Op::Const, 4, 0, 0, .11f}, {Op::Const, 5, 0, 0, 4.f},
    {Op::Mul, 0, 0, 3, 0},      {Op::Mul, 1, 1, 4, 0},      {Op::Mul, 2, 2, 5, 0},
    {Op::Add, 0, 0, 1, 0},      {Op::Sub, 0, 0, 2, 0},      {Op::Cos, 0, 0, 0, 0},
    {Op::Const, 3, 0, 0, .45f}, {Op::Const, 4, 0, 0, .55f}, {Op::Mul, 0, 0, 3, 0},
    {Op::Add, 0, 0, 4, 0},      {Op::Input, 1, 3, 0, 0},    {Op::Input, 2, 4, 0, 0},
    {Op::Input, 3, 5, 0, 0},    {Op::Mul, 1, 1, 0, 0},      {Op::Mul, 2, 2, 0, 0},
    {Op::Mul, 3, 3, 0, 0},      {Op::Output, 1, 2, 3, 0},   {Op::End, 0, 0, 0, 0}};
static const Program waveProgram{waveCode, sizeof(waveCode) / sizeof(*waveCode)};
Color vmShader(const Fragment &f, const void *ptr) {
    auto &u = *static_cast<const Uniforms *>(ptr);
    return waveProgram.run(f, &u.time, 1);
}
const Vertex triangle[] = {{{-1, -1, 0, 1}, {1, 0, 0}, {0, 1}, {0, 0, -1}},
                           {{1, -1, 0, 1}, {0, 1, 0}, {1, 1}, {0, 0, -1}},
                           {{0, 1, 0, 1}, {0, 0, 1}, {.5f, 0}, {0, 0, -1}}};
const uint16_t triIdx[] = {0, 1, 2};
const Vertex cube[] = {{{-1, -1, -1, 1}, {1, 0, 0}}, {{1, -1, -1, 1}, {0, 1, 0}},
                       {{1, 1, -1, 1}, {0, 0, 1}},   {{-1, 1, -1, 1}, {1, 1, 0}},
                       {{-1, -1, 1, 1}, {1, 0, 1}},  {{1, -1, 1, 1}, {0, 1, 1}},
                       {{1, 1, 1, 1}, {1, 1, 1}},    {{-1, 1, 1, 1}, {.2f, .4f, 1}}};
const uint16_t cubeIdx[] = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
                            3, 7, 6, 3, 6, 2, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5};
static uint16_t texels[64 * 64];
static Texture texture{texels, 64, 64};
static bool linearFilter = false, flipV = false;
static int samplerDemo = 0;
static float samplerLod = 2.f;
static MipLevel demoLevels[9];
static TextureView demoView{demoLevels, 0};
static uint16_t *demoMipStorage = nullptr;
static void cycleSampler() {
    int next = (samplerDemo + 1) % 5;
    if (next && !demoView.count) {
        size_t n = mipStoragePixels(tetoTexture.width, tetoTexture.height);
        demoMipStorage =
            (uint16_t *)heap_caps_malloc(n * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!demoMipStorage) {
            Serial.println("Sampler allocation failed");
            return;
        }
        if (!buildMipChain(tetoTexture, nullptr, demoLevels, 9, demoMipStorage, n)) {
            heap_caps_free(demoMipStorage);
            demoMipStorage = nullptr;
            return;
        }
        demoView.count = mipLevelCount(tetoTexture.width, tetoTexture.height);
    }
    samplerDemo = next;
    scene = 8;
    Serial.printf(
        "Sampler demo %d (0 legacy, 1 clamp, 2 mirror, 3 mip nearest, 4 trilinear), LOD %.1f\n",
        samplerDemo, samplerLod);
    if (!samplerDemo && demoMipStorage) {
        demoView.count = 0;
        heap_caps_free(demoMipStorage);
        demoMipStorage = nullptr;
    }
}
static Color samplerShader(const Fragment &f) {
    SamplerState st;
    Vec2 uv{f.uv.x, flipV ? 1.f - f.uv.y : f.uv.y};
    float lod = 0.f;
    if (samplerDemo == 1 || samplerDemo == 2) {
        st.u = st.v = samplerDemo == 1 ? AddressMode::ClampToEdge : AddressMode::MirroredRepeat;
        uv = {uv.x * 2.f - .5f, uv.y * 2.f - .5f};
    } else {
        lod = samplerLod;
        st.mipmap = samplerDemo == 3 ? MipmapMode::Nearest : MipmapMode::Linear;
    }
    st.minFilter = st.magFilter = samplerDemo == 4 ? Filter::Linear : Filter::Nearest;
    RGBA c = demoView.sample(uv, st, lod);
    return {c.r, c.g, c.b};
}

static int alphaDemo = 0;
static bool scissorDemo = false, reverseFront = false;
static void makeTexture() {
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            int row = y / 16;
            int bx = (x + (row & 1) * 16) % 32;
            float a = (y % 16 < 2 || bx < 2) ? .19f : .75f + float((x * 13 + y * 7) & 7) * .025f;
            texels[y * 64 + x] = Device::pack({a, a * .58f, a * .32f});
        }
}
Color textureShader(const Fragment &f, const void *) {
    if (samplerDemo && scene == 8)
        return samplerShader(f);
    return (scene == 8 ? tetoTexture : texture)
        .sample({f.uv.x, (scene == 8 && flipV) ? 1.f - f.uv.y : f.uv.y}, linearFilter);
}
// Procedural coverage/opacity, without modifying the original texture or mesh.
RGBA alphaDemoShader(const Fragment &f, const void *ptr) {
    Color c = textureShader(f, ptr);
    float a = alphaDemo == 1 ? (((int(f.x) / 4 + int(f.y) / 4) & 1) ? 0.f : 1.f) : .55f;
    return {c.r, c.g, c.b, a};
}
uint16_t textureShader565(const Fragment &f, const void *) {
    return (scene == 8 ? tetoTexture : texture)
        .sampleNearest565({f.uv.x, (scene == 8 && flipV) ? 1.f - f.uv.y : f.uv.y});
}
Color litShader(const Fragment &f, const void *) {
    Color c = (scene == 8 ? tetoTexture : texture)
                  .sample({f.uv.x, (scene == 8 && flipV) ? 1.f - f.uv.y : f.uv.y}, linearFilter);
    auto n = f.normal;
    float len = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
    float d = len > 0 ? fmaxf(0.f, (-.35f * n.x + .60f * n.y - .7194f * n.z) / len) : 0.f;
    float a = .18f + .82f * d;
    return {c.r * a, c.g * a, c.b * a};
}
Color normalShader(const Fragment &f, const void *) {
    return {.5f + .5f * f.normal.x, .5f + .5f * f.normal.y, .5f + .5f * f.normal.z};
}
Color uvShader(const Fragment &f, const void *) {
    return {f.uv.x - floorf(f.uv.x), f.uv.y - floorf(f.uv.y), .25f};
}
static Vertex mesh[24];
static uint16_t meshIndices[36];
static void makeMesh() {
    const Vec3 normals[] = {{0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}};
    const Vec3 axes[] = {{-1, 0, 0}, {1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {1, 0, 0}};
    for (int f = 0; f < 6; f++) {
        auto n = normals[f], u = axes[f];
        Vec3 v{n.y * u.z - n.z * u.y, n.z * u.x - n.x * u.z, n.x * u.y - n.y * u.x};
        for (int k = 0; k < 4; k++) {
            float a = (k == 1 || k == 2) ? 1.f : -1.f, b = k >= 2 ? 1.f : -1.f;
            mesh[f * 4 + k] = {
                {n.x + a * u.x + b * v.x, n.y + a * u.y + b * v.y, n.z + a * u.z + b * v.z, 1},
                {1, 1, 1},
                {(a + 1) * .5f, (b + 1) * .5f},
                n};
        }
        int ix[] = {0, 1, 2, 0, 2, 3};
        for (int k = 0; k < 6; k++)
            meshIndices[f * 6 + k] = f * 4 + ix[k];
    }
}

static bool legacyTried = false;
static void ensureLegacyCaches() {
    if (legacyTried)
        return;
    legacyTried = true;
    vertexCache = (Varying *)heap_caps_malloc(cacheCapacity * sizeof(Varying),
                                              MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
    bool cacheInternal = vertexCache;
    if (!vertexCache)
        vertexCache = (Varying *)heap_caps_malloc(cacheCapacity * sizeof(Varying),
                                                  MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    Serial.printf("Vertex cache (lazy): %u bytes (%s)\n", unsigned(cacheCapacity * sizeof(Varying)),
                  vertexCache ? (cacheInternal ? "internal" : "psram") : "unavailable");
    projectionCache = (Projected *)heap_caps_malloc(cacheCapacity * sizeof(Projected),
                                                    MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
    bool projectionInternal = projectionCache != nullptr;
    if (!projectionCache)
        projectionCache = (Projected *)heap_caps_malloc(cacheCapacity * sizeof(Projected),
                                                        MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    Serial.printf("Projection cache (lazy): %u bytes (%s)\n",
                  unsigned(cacheCapacity * sizeof(Projected)),
                  projectionCache ? (projectionInternal ? "internal" : "psram") : "unavailable");
}
int shader = 3, mhz = 60;
bool asyncMode = true, bench = false, prepared = false;
bool animate = true, depthOn = true, cull = true, parallelVS = true;
float angle = 0, zoom = 4.0f, pitch = 0.f;
void setup() {
    Serial.begin(115200);
    setCpuFrequencyMhz(240);
    Serial.printf("CPU: %u MHz\n", unsigned(getCpuFrequencyMhz()));
    tft.begin(mhz);
    makeTexture();
    makeMesh();
    simdEnabled = simdTest();
    swapSIMD = extraSIMDTest();
    cacheCapacity = sizeof(tetoVertices) / sizeof(*tetoVertices);
    if (cacheCapacity < modelVertexCount)
        cacheCapacity = modelVertexCount;
    {
        const size_t nv = sizeof(tetoVertices) / sizeof(*tetoVertices),
                     ni = sizeof(tetoIndices) / sizeof(*tetoIndices);
        posFirst = (uint16_t *)heap_caps_malloc(nv * sizeof(uint16_t),
                                                MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
        posMap = (uint16_t *)heap_caps_malloc(ni * sizeof(uint16_t),
                                              MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
        if (posFirst && posMap) {
            posCount =
                Device::buildPositionRemap(tetoVertices, nv, tetoIndices, ni, posFirst, posMap);
            posProjection = (Projected *)heap_caps_malloc(posCount * sizeof(Projected),
                                                          MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
            bool posInternal = posProjection;
            if (!posProjection)
                posProjection = (Projected *)heap_caps_malloc(posCount * sizeof(Projected),
                                                              MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
            posUV =
                (Vec2 *)heap_caps_malloc(nv * sizeof(Vec2), MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
            if (posUV)
                for (size_t i = 0; i < nv; ++i)
                    posUV[i] = tetoVertices[i].uv;
            posVerts = (Vertex *)heap_caps_malloc(posCount * sizeof(Vertex),
                                                  MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
            if (posVerts)
                for (size_t i = 0; i < posCount; ++i)
                    posVerts[i] = tetoVertices[posFirst[i]];
            {
                const size_t cap = ni / 3 / 2 + 2;
                binListA = (TriBin *)heap_caps_malloc(cap * sizeof(TriBin),
                                                      MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
                binListB = (TriBin *)heap_caps_malloc(cap * sizeof(TriBin),
                                                      MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
                if (!binListA || !binListB) {
                    if (binListA)
                        heap_caps_free(binListA);
                    if (binListB)
                        heap_caps_free(binListB);
                    binListA = binListB = nullptr;
                }
                Serial.printf("Triangle bins: %u bytes (%s)\n", unsigned(2 * cap * sizeof(TriBin)),
                              binListA ? "internal" : "unavailable");
            }
            gpu.bindPositionVertices(posVerts);
            worker.bindPositionVertices(posVerts);
            posReady = posProjection && posCount > 0;
            Serial.printf(
                "Position stream: %u unique positions of %u vertices, records %u bytes (%s); map %u bytes\n",
                unsigned(posCount), unsigned(nv), unsigned(posCount * sizeof(Projected)),
                posReady ? (posInternal ? "internal" : "psram") : "unavailable",
                unsigned(ni * sizeof(uint16_t)));
            Serial.printf("Position vertices: %u bytes (%s)\n", unsigned(posCount * sizeof(Vertex)),
                          posVerts ? "internal" : "flash");
            Serial.printf("UV stream: %u bytes (%s)\n", unsigned(nv * sizeof(Vec2)),
                          posUV ? "internal" : "unavailable (vertex buffer)");
        } else
            Serial.println("Position stream: allocation failed, legacy path");
    }
    mainTask = xTaskGetCurrentTaskHandle();
    if (xTaskCreatePinnedToCore(renderWorker, "mvk", 8192, nullptr, 2, &renderTask,
                                xPortGetCoreID() == 0 ? 1 : 0) != pdPASS)
        dual = false;
    Serial.println(
        "Legacy vertex/projection caches: allocated lazily on first non-position-stream draw");
    Serial.println(
        "MicroVK 0.6.3.1 DMA | T renderer | C scene cull | D direct unlit | J scene | I lighting | Y legacy RT | U legacy RT effects | M sampler demo | L/K LOD | V viewport | R target/stencil demo | A alpha demo | S scissor | F reverse front | f affine UV (small tris) | g adaptive split | v projection cache | q profile one frame | u SIMD swap | h SIMD edge | a incremental UV | x SIMD clear | n clear benchmark | p parallel VS | o optimized | b bandwidth, d async, 3/4/5 SPI 20/40/60, 1 triangle, 2 cube, 7 torus, 8 Teto, m dual core, e fixed edges, s shader, t filter, z depth, c cull, space pause, j/l rotate, i/k pitch, [/ ] zoom, r reset view, y flip V, +/- SPI");
}
static void clearBenchmark() {
    tft.wait();
    bool old = simdEnabled;
    if (!simdTest()) {
        Serial.println("SIMD self-test FAILED");
        simdEnabled = false;
        return;
    }
    Serial.println("SIMD self-test OK");
    for (int mode = 0; mode < 2; ++mode) {
        simdEnabled = mode;
        gpu.clear({.1f, .2f, .3f});
        uint32_t t = micros();
        for (int i = 0; i < 200; ++i)
            gpu.clear({.1f, .2f, .3f});
        Serial.printf("Clear %s: %.3f us/frame\n", mode ? "PIE" : "scalar", (micros() - t) / 200.f);
    }
    simdEnabled = old;
}
static void extraBenchmark() {
    tft.wait();
    bool old = swapSIMD;
    if (!extraSIMDTest()) {
        Serial.println("Extra SIMD self-test FAILED");
        return;
    }
    Serial.println("Extra SIMD self-test OK");
    alignas(16) static uint16_t a[1024], b[1024];
    alignas(16) static int32_t e[160];
    volatile uint32_t checksum = 0;
    for (int i = 0; i < 1024; i++)
        a[i] = i * 7919;
    const int lengths[] = {8, 16, 32, 64, 160};
    for (int mode = 0; mode < 2; mode++) {
        swapSIMD = mode;
        uint32_t t = micros();
        for (int i = 0; i < 1000; i++) {
            swap565(b, a, 1024);
            checksum += b[i & 1023];
        }
        Serial.printf("Swap %s: %.3f us/1024 pixels\n", mode ? "PIE" : "scalar",
                      (micros() - t) / 1000.f);
        for (int n : lengths) {
            t = micros();
            for (int i = 0; i < 1000; i++) {
                edgeRow(e, i - 500, 37, n, mode);
                checksum += e[i % n];
            }
            Serial.printf("Edge row %s %d: %.3f us\n", mode ? "PIE" : "scalar", n,
                          (micros() - t) / 1000.f);
        }
    }
    swapSIMD = old;
    Serial.printf("checksum %u\n", unsigned(checksum));
}
// Independent two-pass examples. Allocate attachments only while these demos are active.
static int targetDemo = 0;
static bool viewportDemo = false;
static uint16_t *offColor = nullptr;
static float *offDepth = nullptr;
static uint8_t *demoStencil = nullptr;
static void freeTargetDemo() {
    if (offColor)
        heap_caps_free(offColor);
    if (offDepth)
        heap_caps_free(offDepth);
    if (demoStencil)
        heap_caps_free(demoStencil);
    offColor = nullptr;
    offDepth = nullptr;
    demoStencil = nullptr;
}
static void cycleTargetDemo() {
    freeTargetDemo();
    targetDemo = (targetDemo + 1) % 3;
    if (targetDemo == 1) {
        offColor = (uint16_t *)heap_caps_malloc(64 * 64 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        offDepth = (float *)heap_caps_malloc(64 * 64 * 4, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!offColor || !offDepth) {
            freeTargetDemo();
            targetDemo = 0;
        }
    }
    if (targetDemo == 2) {
        demoStencil = (uint8_t *)heap_caps_malloc(W * H, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!demoStencil) {
            freeTargetDemo();
            targetDemo = 0;
        }
    }
    Serial.printf("Target demo %d (0 normal, 1 render-to-texture, 2 stencil mask)\n", targetDemo);
}
static Varying demoVS(const Vertex &v, const void *) {
    return {v.position, v.color, v.uv, v.normal};
}
static Color demoTexture(const Fragment &f, const void *ptr) {
    return static_cast<const Texture *>(ptr)->sample(f.uv);
}
static void drawTargetDemo(float a) {
    Device d(W, H, fb, depth);
    Pipeline p(demoVS, basicShader);
    p.attributes = AttrColor;
    Vertex tri[3];
    for (int i = 0; i < 3; i++) {
        float t = a + i * 2.0943951f;
        tri[i] = {{.86f * cosf(t), .86f * sinf(t), .3f, 1},
                  {i == 0 ? 1.f : 0.f, i == 1 ? 1.f : 0.f, i == 2 ? 1.f : 0.f},
                  {0, 0},
                  {0, 0, 1}};
    }
    const Vertex quad[] = {{{-1, -1, .5f, 1}, {.2f, .8f, 1}, {0, 1}},
                           {{1, -1, .5f, 1}, {1, .3f, .6f}, {1, 1}},
                           {{1, 1, .5f, 1}, {1, .8f, .2f}, {1, 0}},
                           {{-1, 1, .5f, 1}, {.2f, .3f, 1}, {0, 0}}};
    const uint16_t qi[] = {0, 1, 2, 0, 2, 3};
    d.optimized = true;
    if (targetDemo == 1) {
        d.bindRenderTarget({64, 64, offColor, offDepth});
        d.clear({.06f, .09f, .14f});
        d.bindVertexBuffer({tri, 3});
        d.bindIndexBuffer({triIdx, 3});
        d.bindPipeline(p);
        d.drawIndexed();
        Texture rt{offColor, 64, 64};
        d.bindRenderTarget({W, H, fb, depth});
        d.clear({.025f, .035f, .055f});
        d.setViewport({16, 0, 128, 128});
        p.fragment = demoTexture;
        p.attributes = AttrUV;
        d.bindPipeline(p);
        d.bindUniforms(&rt);
        d.bindVertexBuffer({quad, 4});
        d.bindIndexBuffer({qi, 6});
        d.drawIndexed();
    } else {
        d.bindRenderTarget({W, H, fb, depth, demoStencil});
        d.clear({.025f, .035f, .055f});
        p.state.enabled = true;
        p.state.colorWrite = false;
        p.state.depthWrite = false;
        p.depthTest = false;
        p.state.stencil.enabled = true;
        p.state.stencil.reference = 1;
        p.state.stencil.pass = StencilOp::Replace;
        d.bindPipeline(p);
        d.bindVertexBuffer({tri, 3});
        d.bindIndexBuffer({triIdx, 3});
        d.drawIndexed();
        p.state.colorWrite = true;
        p.state.stencil.compare = CompareOp::Equal;
        p.state.stencil.pass = StencilOp::Keep;
        d.bindPipeline(p);
        d.bindVertexBuffer({quad, 4});
        d.bindIndexBuffer({qi, 6});
        d.drawIndexed();
    }
}
// Diagnostic ray-query preview, separate from the raster pipeline. A static object-space
// BLAS is reused across camera poses. RT mode owns its allocations only while enabled.
static rt::BLAS rtMesh, rtFloor, rtSphere;
static rt::Node *rtSphereNodes = nullptr;
static rt::Triangle *rtSphereTriangles = nullptr;
static rt::demo::Settings rtDemo;
static unsigned rtEffects = 0, rtSceneChoice = 0, rtLighting = 4;
struct SceneRasterMesh {
    VertexBuffer vb{};
    IndexBuffer ib{};
    IndexedPassCache cache;
    Vertex *owned = nullptr;
    uint16_t *first = nullptr;
    uint16_t *map = nullptr;
    Projected *proj = nullptr;
    TriBin *bins[2] = {nullptr, nullptr};
    rt::VisibilityUniforms uniforms{};
    uint32_t base = 0;
    unsigned material = 0;
};
static SceneRasterMesh rasterMeshes[3];
static unsigned rasterMeshCount = 0;
static uint32_t *hybridBary = nullptr;
static rt::VisibilityPrimitive *hybridPrimitives = nullptr;
static size_t hybridCount = 0;
static rt::HybridCamera hybridCamera{};
static uint16_t *skyCache = nullptr;
static bool skyCacheValid = false;
static float skyPitch = 0, skyZoom = 0;
static unsigned skyScene = 0;
static uint32_t hybridRasterUs[2]{}, hybridPrepUs = 0, hybridBinUs = 0;
static bool rtCullBack = false, directSceneEnabled = true;
static void freeHybrid() {
    for (auto &mesh : rasterMeshes) {
        if (mesh.owned)
            heap_caps_free(mesh.owned);
        if (mesh.first)
            heap_caps_free(mesh.first);
        if (mesh.map)
            heap_caps_free(mesh.map);
        if (mesh.proj)
            heap_caps_free(mesh.proj);
        for (auto p : mesh.bins)
            if (p)
                heap_caps_free(p);
        mesh = SceneRasterMesh{};
    }
    if (hybridBary)
        heap_caps_free(hybridBary);
    if (hybridPrimitives)
        heap_caps_free(hybridPrimitives);
    hybridBary = nullptr;
    hybridPrimitives = nullptr;
    hybridCount = 0;
    rasterMeshCount = 0;
    if (skyCache)
        heap_caps_free(skyCache);
    skyCache = nullptr;
    skyCacheValid = false;
}
static bool buildHybrid();
static rt::TLAS rtScene;
static rt::InstanceData rtInstances[3];
static rt::Node rtSceneNodes[5], rtFloorNodes[1];
static rt::Triangle rtFloorTriangles[2];
static uint32_t rtOrder[3];
static const Vertex rtFloorVertices[] = {{{-8, 0, -8, 1}, {1, 1, 1}, {0, 0}, {0, 1, 0}},
                                         {{-8, 0, 8, 1}, {1, 1, 1}, {0, 1}, {0, 1, 0}},
                                         {{8, 0, 8, 1}, {1, 1, 1}, {1, 1}, {0, 1, 0}},
                                         {{8, 0, -8, 1}, {1, 1, 1}, {1, 0}, {0, 1, 0}}};
static const uint16_t rtFloorIndices[] = {0, 1, 2, 0, 2, 3};
static rt::SceneStats rtSceneStats[2];
static rt::RayPipeline rtPipe;

static rt::Node *rtNodes = nullptr;
static rt::Triangle *rtTriangles = nullptr;
static int rtMode = 0, rtSplit = H / 2;
static bool rtProfile = false;
static uint32_t rtBandUs[2]{}, rtReport = 0, rtFrames = 0;
static uint64_t rtRenderSum = 0;
static rt::QueryStats rtStats[2];
struct RTView {
    Vec3 origin, right, up, forward;
    bool flip, shadows;
};
static RTView rtView{};
static void releaseRT() {
    freeHybrid();
    rtScene.reset();
    rtFloor.reset();
    rtMesh.reset();
    rtSphere.reset();
    if (rtSphereNodes)
        heap_caps_free(rtSphereNodes);
    if (rtSphereTriangles)
        heap_caps_free(rtSphereTriangles);
    rtSphereNodes = nullptr;
    rtSphereTriangles = nullptr;
    if (rtNodes)
        heap_caps_free(rtNodes);
    if (rtTriangles)
        heap_caps_free(rtTriangles);
    rtNodes = nullptr;
    rtTriangles = nullptr;
}
static void *rtAlloc(size_t bytes, bool &external) {
    void *p = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    external = !p;
    if (!p)
        p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p;
}
static void setRTMode(int next) {
    freeHybrid();
    const unsigned choice = next >= 5 ? rtSceneChoice : next == 4 ? 2 : next == 3 ? 1 : 0;
    if (choice != 2 && rtSphere.valid()) {
        rtScene.reset();
        rtSphere.reset();
        heap_caps_free(rtSphereNodes);
        heap_caps_free(rtSphereTriangles);
        rtSphereNodes = nullptr;
        rtSphereTriangles = nullptr;
    }
    if (next && !rtMesh.valid()) {
        const size_t nv = sizeof(tetoVertices) / sizeof(*tetoVertices),
                     ni = sizeof(tetoIndices) / sizeof(*tetoIndices), nt = ni / 3,
                     nc = rt::BLAS::nodeCapacity(nt);
        bool nodesExternal = false, triExternal = false;
        rtNodes = static_cast<rt::Node *>(rtAlloc(nc * sizeof(rt::Node), nodesExternal));
        rtTriangles = static_cast<rt::Triangle *>(rtAlloc(nt * sizeof(rt::Triangle), triExternal));
        uint32_t t = micros();
        if (!rtMesh.build({tetoVertices, nv}, {tetoIndices, ni}, rtNodes, nc, rtTriangles, nt)) {
            releaseRT();
            next = 0;
            Serial.println("RT allocation/build failed");
        } else
            Serial.printf(
                "RT BLAS: %u triangles, %u nodes, %u bytes, build %.3f ms | nodes %s | triangles %s\n",
                unsigned(nt), unsigned(rtMesh.nodeCount()),
                unsigned(nc * sizeof(rt::Node) + nt * sizeof(rt::Triangle)),
                (micros() - t) / 1000.f, nodesExternal ? "PSRAM" : "internal",
                triExternal ? "PSRAM" : "internal");
    }
    if (next >= 3) {
        rt::Instance instances[3];
        instances[0].mesh = &rtMesh;
        instances[1].mesh = &rtFloor;
        instances[1].material = 1;
        float minY = tetoVertices[0].position.y;
        for (const auto &v : tetoVertices)
            minY = fminf(minY, v.position.y);
        instances[1].transform.m[1][3] = minY - .015f;
        bool ok = rtFloor.build({rtFloorVertices, 4}, {rtFloorIndices, 6}, rtFloorNodes, 1,
                                rtFloorTriangles, 2);
        size_t count = choice ? 2 : 1;
        if (choice == 2 && ok) {
            const size_t nv = sizeof(rtSphereVertices) / sizeof(*rtSphereVertices),
                         ni = sizeof(rtSphereIndices) / sizeof(*rtSphereIndices), nt = ni / 3,
                         nc = rt::BLAS::nodeCapacity(nt);
            bool ext = false;
            if (!rtSphere.valid()) {
                rtSphereNodes = static_cast<rt::Node *>(rtAlloc(nc * sizeof(rt::Node), ext));
                rtSphereTriangles =
                    static_cast<rt::Triangle *>(rtAlloc(nt * sizeof(rt::Triangle), ext));
                ok = rtSphere.build({rtSphereVertices, nv}, {rtSphereIndices, ni}, rtSphereNodes,
                                    nc, rtSphereTriangles, nt);
            }
            instances[2].mesh = &rtSphere;
            instances[2].material = 2;
            for (int k = 0; k < 3; k++)
                instances[2].transform.m[k][k] = .40f;
            instances[2].transform.m[0][3] = 1.20f;
            instances[2].transform.m[1][3] = minY + .385f;
            instances[2].transform.m[2][3] = .25f;
            count = 3;
        }
        if (!ok || !rtScene.build(instances, count, rtInstances, 3, rtSceneNodes, 5, rtOrder, 3)) {
            Serial.println("RT scene build failed");
            next = 0;
        }
    }
    if (next >= 6 && !buildHybrid()) {
        Serial.println("Hybrid allocation failed; using Full RT");
        next = 5;
    }
    if (!next)
        releaseRT();
    rtMode = next;
    rtSplit = H / 2;
    rtReport = millis();
    rtFrames = 0;
    rtRenderSum = 0;
    Serial.printf(
        "RT mode %d | scene %u | lighting %u (5 full, 6 hybrid, 7 scene raster; 1-4 legacy)\n",
        rtMode, rtSceneChoice, rtLighting);
}
static unsigned activeRTScene() {
    return rtMode >= 5 ? rtSceneChoice : rtMode == 4 ? 2 : rtMode == 3 ? 1 : 0;
}
static unsigned activeRTLighting() {
    if (rtMode >= 5)
        return rtMode == 7 ? (rtLighting ? 1 : 0) : rtLighting;
    if (rtMode == 4)
        return rtEffects == 0 ? 4 : rtEffects == 1 ? 3 : rtEffects == 2 ? 2 : 1;
    return rtMode == 3 ? 4 : rtMode == 2 ? 2 : 0;
}
static void resetRTReport() {
    rtReport = millis();
    rtFrames = 0;
    rtRenderSum = 0;
}
static void cycleRT() {
    setRTMode(rtMode == 5 ? 6 : rtMode == 6 ? 7 : rtMode == 7 ? 0 : 5);
}
static bool buildHybrid() {
    const size_t cap = 1128 + (rtSceneChoice ? 2 : 0) + (rtSceneChoice == 2 ? 168 : 0);
    auto alloc = [](size_t n) {
        bool ext = false;
        return rtAlloc(n, ext);
    };
    hybridBary = (uint32_t *)alloc(W * H * sizeof(uint32_t));
    hybridPrimitives = (rt::VisibilityPrimitive *)alloc(cap * sizeof(rt::VisibilityPrimitive));
    if (!hybridBary || !hybridPrimitives) {
        freeHybrid();
        return false;
    }
    skyCache =
        (uint16_t *)heap_caps_malloc(W * H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    VertexBuffer vb[] = {{tetoVertices, sizeof(tetoVertices) / sizeof(*tetoVertices)},
                         {rtFloorVertices, 4},
                         {rtSphereVertices, sizeof(rtSphereVertices) / sizeof(*rtSphereVertices)}};
    IndexBuffer ib[] = {{tetoIndices, sizeof(tetoIndices) / sizeof(*tetoIndices)},
                        {rtFloorIndices, 6},
                        {rtSphereIndices, sizeof(rtSphereIndices) / sizeof(*rtSphereIndices)}};
    rasterMeshCount = rtSceneChoice + 1;
    for (unsigned i = 0; i < rasterMeshCount; i++) {
        auto &m = rasterMeshes[i];
        const auto *inst = rtScene.instance(i);
        if (!inst) {
            freeHybrid();
            return false;
        }
        m.vb = vb[i];
        m.ib = ib[i];
        m.base = hybridCount;
        m.material = inst->material;
        if (i != 0) {
            m.owned = (Vertex *)alloc(m.vb.count * sizeof(Vertex));
            if (!m.owned) {
                freeHybrid();
                return false;
            }
            for (size_t k = 0; k < m.vb.count; k++) {
                m.owned[k] = m.vb.data[k];
                auto p = m.owned[k].position;
                auto w = inst->transform.point({p.x, p.y, p.z});
                m.owned[k].position = {w.x, w.y, w.z, 1};
                if (m.material == 1)
                    m.owned[k].uv = {w.x, w.z};
            }
            m.vb.data = m.owned;
        }
        for (size_t k = 0; k < m.ib.count / 3; k++)
            hybridPrimitives[hybridCount++] = {i, uint32_t(k)};
        auto &c = m.cache;
        if (i == 0 && posReady) {
            c.first = posFirst;
            c.map = posMap;
            c.projected = posProjection;
            c.positions = posVerts;
            c.uv = posUV;
            c.count = posCount;
            c.bins[0] = binListA;
            c.bins[1] = binListB;
        } else {
            m.first = (uint16_t *)alloc(m.vb.count * sizeof(uint16_t));
            m.map = (uint16_t *)alloc(m.ib.count * sizeof(uint16_t));
            if (m.first && m.map) {
                c.count = Device::buildPositionRemap(m.vb.data, m.vb.count, m.ib.data, m.ib.count,
                                                     m.first, m.map);
                m.proj = (Projected *)alloc(c.count * sizeof(Projected));
                if (m.proj) {
                    c.first = m.first;
                    c.map = m.map;
                    c.projected = m.proj;
                }
            }
            const size_t nt = m.ib.count / 3, mid = nt / 2;
            m.bins[0] = (TriBin *)alloc((mid ? mid : 1) * sizeof(TriBin));
            m.bins[1] = (TriBin *)alloc((nt - mid) * sizeof(TriBin));
            c.bins[0] = m.bins[0];
            c.bins[1] = m.bins[1];
        }
        Serial.printf(
            "Scene mesh %u: %u vertices, %u unique positions, %u triangles | cache %s | bins %s\n",
            i, unsigned(m.vb.count), unsigned(c.count), unsigned(m.ib.count / 3),
            c.projected ? "ready" : "fallback", c.bins[0] && c.bins[1] ? "ready" : "off");
    }
    return true;
}
static bool directScene() {
    return directSceneEnabled && rtMode >= 6 && rtLighting == 0;
}
static bool useRasterCache(const SceneRasterMesh &m) {
    return fast && projectionEnabled && m.cache.projected && m.cache.map;
}
static bool useRasterBins(const SceneRasterMesh &m) {
    return useRasterCache(m) && binMode && m.cache.bins[0] && m.cache.bins[1];
}
static void bindSceneRaster(Device &d, SceneRasterMesh &m) {
    auto c = rtCullBack ? CullMode::Back : CullMode::None;
    if (directScene())
        rt::bindDirectUnlitPass(d, m.vb, m.ib, m.uniforms, gpu.fixedEdges, c);
    else
        rt::bindVisibilityPass(d, m.vb, m.ib, m.uniforms, gpu.fixedEdges, m.base, c);
    d.affineUV = directScene() && affineMode;
}
static void prepareRTGeometry(int core) {
    for (unsigned i = 0; i < rasterMeshCount; i++) {
        auto &m = rasterMeshes[i];
        if (!useRasterCache(m))
            continue;
        Device d(W, H, fb, depth);
        bindSceneRaster(d, m);
        size_t mid = dual && parallelVS ? m.cache.count / 2 : m.cache.count;
        size_t begin = core ? mid : 0, end = core ? m.cache.count : mid;
        m.cache.prepare(d, begin, end);
    }
}
static void binRTGeometry(int core) {
    for (unsigned i = 0; i < rasterMeshCount; i++) {
        auto &m = rasterMeshes[i];
        if (!useRasterBins(m))
            continue;
        Device d(W, H, fb, depth);
        bindSceneRaster(d, m);
        size_t nt = m.ib.count / 3, mid = nt / 2;
        m.cache.classify(d, core ? mid : 0, core ? nt : mid, core);
    }
}
static Vec3 rtAdd(Vec3 a, Vec3 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
static Vec3 rtScale(Vec3 a, float f) {
    return {a.x * f, a.y * f, a.z * f};
}
static float rtDot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
static Vec3 rtUnit(Vec3 a) {
    float n = rtDot(a, a);
    return n > 0 ? rtScale(a, 1.f / sqrtf(n)) : Vec3{0, 0, 0};
}
static void prepareRTView() {
    bool tech = rtMode == 4 || (rtMode >= 5 && rtSceneChoice == 2);
    float demoPitch = tech ? fmaxf(-1.4f, fminf(1.4f, pitch - .22f)) : pitch;
    float ca = cosf(angle), sa = sinf(angle), cb = cosf(demoPitch), sb = sinf(demoPitch);
    auto inverse = [&](float x, float y, float z) -> Vec3 {
        float yy = y * cb + z * sb, zz = -y * sb + z * cb;
        return {x * ca + zz * sa, yy, -x * sa + zz * ca};
    };
    rtView.origin = rtAdd(inverse(0, 0, -4), {0, .967896f, -.0313213f});
    rtView.right = rtScale(inverse(1, 0, 0), 2.f / (H * zoom));
    rtView.up = rtScale(inverse(0, 1, 0), 2.f / (H * zoom));
    rtView.forward = inverse(0, 0, 1);
    rtView.flip = flipV;
    rtView.shadows = rtMode == 2;
    if (tech) {
        rtView.origin = inverse(0, 0, -5);
        rtView.right = rtScale(rtView.right, 2.f);
        rtView.up = rtScale(rtView.up, 2.f);
    }
}
static rt::Ray rtGenerate(const rt::Launch &l, const void *) {
    Vec3 row = rtAdd(rtView.forward, rtScale(rtView.up, l.height * .5f - l.y - .5f));
    return rt::Ray(rtView.origin, rtAdd(row, rtScale(rtView.right, l.x + .5f - l.width * .5f)), .1f,
                   20.f);
}
static Color rtMiss(const rt::Ray &, const void *) {
    return {.025f, .035f, .055f};
}
static Color rtHit(const rt::Ray &ray, const rt::SceneHit &hit, const rt::Surface &surf,
                   const rt::TraceContext &ctx, const void *) {
    const Vec3 light = {-.424264f, .707107f, -.565685f};
    Vec3 gn = surf.geometricNormal, n = surf.normal;
    if (!hit.local.frontFace)
        gn = rtScale(gn, -1.f);
    if (rtDot(n, gn) < 0)
        n = rtScale(n, -1.f);
    if (rtDot(n, n) == 0)
        n = gn;
    float lam = fmaxf(0.f, rtDot(n, light));
    if (lam > 0 &&
        ctx.occluded(rt::Ray(rtAdd(surf.position, rtScale(gn, .0005f)), light, .0001f, 20.f)))
        lam = 0;
    float a = .24f + .76f * lam;
    const auto *inst = ctx.scene.instance(hit.instance);
    if (inst && inst->material == 1) {
        int parity = (int(floorf(surf.position.x * 2)) + int(floorf(surf.position.z * 2))) & 1;
        float base = parity ? .22f : .52f;
        Color c{base * a, base * a, base * a};
        if (ctx.depth < ctx.pipeline.maxDepth) {
            Vec3 d = rtUnit(ray.direction);
            Vec3 reflected = rtAdd(d, rtScale(gn, -2.f * rtDot(d, gn)));
            Color r = ctx.trace(
                rt::Ray(rtAdd(surf.position, rtScale(gn, .0005f)), reflected, .0001f, 20.f));
            return {.35f * c.r + .65f * r.r, .35f * c.g + .65f * r.g, .35f * c.b + .65f * r.b};
        }
        return c;
    }
    Color c = tetoTexture.sample({surf.uv.x, rtView.flip ? 1.f - surf.uv.y : surf.uv.y});
    return {c.r * a, c.g * a, c.b * a};
}
static void drawRTBand(int core, int first, int end) {
    uint32_t t = micros();
    rtStats[core] = {};
    rt::QueryStats *stats = rtProfile ? &rtStats[core] : nullptr;
    if (rtMode >= 6) {
        rtSceneStats[core] = {};
        const bool direct = directScene();
        if (direct && skyCacheValid)
            std::memcpy(fb + first * W, skyCache + first * W,
                        size_t(end - first) * W * sizeof(uint16_t));
        else
            fill16(fb + first * W, size_t(end - first) * W, 0);
        fillDepth(depth + first * W, size_t(end - first) * W);
        for (unsigned i = 0; i < rasterMeshCount; i++) {
            auto &m = rasterMeshes[i];
            Device d(W, H, fb, depth);
            bindSceneRaster(d, m);
            if (useRasterCache(m))
                m.cache.bindDraw(d, useRasterBins(m));
            d.drawBand(first, end);
        }
        hybridRasterUs[core] = micros() - t;
        if (direct) {
            if (!skyCacheValid)
                rt::shadeRasterBackground(rtPipe, {W, H, fb, depth}, first, end);
        } else
            rt::shadeVisibilityBand(rtScene, rtPipe, {W, H, fb, depth}, hybridBary,
                                    hybridPrimitives, hybridCount, first, end,
                                    rtProfile ? &rtSceneStats[core] : nullptr,
                                    skyCacheValid ? skyCache : nullptr);
        rtStats[core] = rtSceneStats[core].blas;
        rtBandUs[core] = micros() - t;
        return;
    }
    if (rtMode >= 3) {
        rtSceneStats[core] = {};
        rt::traceBand(rtScene, rtPipe, {W, H, fb, depth}, first, end,
                      rtProfile ? &rtSceneStats[core] : nullptr);
        rtStats[core] = rtSceneStats[core].blas;
        rtBandUs[core] = micros() - t;
        return;
    }
    const Vec3 light = {-.424264f, .707107f, -.565685f};
    const uint16_t bg = Device::pack({.025f, .035f, .055f});
    for (int y = first; y < end; y++) {
        Vec3 row = rtAdd(rtView.forward, rtScale(rtView.up, H * .5f - y - .5f));
        for (int x = 0; x < W; x++) {
            Vec3 dir = rtAdd(row, rtScale(rtView.right, x + .5f - W * .5f));
            rt::Ray ray(rtView.origin, dir, .1f, 20.f);
            rt::Hit h{};
            uint16_t out = bg;
            if (rtMesh.closest(ray, h, rt::RayCull::None, stats)) {
                rt::Surface surf{};
                rtMesh.surface(h, surf);
                Vec2 uv{surf.uv.x, rtView.flip ? 1.f - surf.uv.y : surf.uv.y};
                if (!rtView.shadows)
                    out = tetoTexture.sampleNearest565(uv);
                else {
                    Vec3 gn = rtUnit(surf.geometricNormal), n = rtUnit(surf.normal);
                    if (!h.frontFace)
                        gn = rtScale(gn, -1.f);
                    if (rtDot(n, gn) < 0)
                        n = rtScale(n, -1.f);
                    if (rtDot(n, n) == 0)
                        n = gn;
                    float lam = fmaxf(0.f, rtDot(n, light));
                    if (lam > 0.f) {
                        Vec3 bias = rtScale(gn, rtDot(gn, light) >= 0 ? .0005f : -.0005f);
                        if (rtMesh.occluded(
                                rt::Ray(rtAdd(surf.position, bias), light, .0001f, 20.f),
                                rt::RayCull::None, stats))
                            lam = 0.f;
                    }
                    Color c = tetoTexture.sample(uv);
                    float a = .24f + .76f * lam;
                    out = Device::pack({c.r * a, c.g * a, c.b * a});
                }
            }
            fb[y * W + x] = out;
        }
    }
    rtBandUs[core] = micros() - t;
}
static void drawRTWorker() {
    drawRTBand(1, rtSplit, H);
}
static uint32_t updateSceneSky() {
    if (rtMode < 6)
        return 0;
    uint32_t t = micros();
    // The demo sky is azimuth invariant; camera pitch and FOV determine the image.
    if (skyCache &&
        (!skyCacheValid || skyPitch != pitch || skyZoom != zoom || skyScene != rtSceneChoice)) {
        const bool tech = rtSceneChoice == 2;
        const float a = tech ? fmaxf(-1.4f, fminf(1.4f, pitch - .22f)) : pitch, cb = cosf(a),
                    sb = sinf(a), scale = (tech ? 4.f : 2.f) / (H * zoom);
        for (int y = 0; y < H; y++) {
            float dy = scale * (H * .5f - y - .5f);
            Vec3 row{0, sb + cb * dy, cb - sb * dy};
            for (int x = 0; x < W; x++) {
                Vec3 dir{scale * (x + .5f - W * .5f), row.y, row.z};
                skyCache[y * W + x] = Device::pack(
                    rtPipe.miss(rt::Ray(rtView.origin, dir, .1f, 20.f), rtPipe.uniforms));
            }
        }
        skyPitch = pitch;
        skyZoom = zoom;
        skyScene = rtSceneChoice;
        skyCacheValid = true;
    }
    return micros() - t;
}
static uint32_t renderRT(bool prof) {
    rtProfile = prof;
    uint32_t t = micros();
    hybridPrepUs = hybridBinUs = 0;
    if (rtMode >= 6) {
        for (unsigned i = 0; i < rasterMeshCount; i++) {
            auto &m = rasterMeshes[i];
            m.uniforms = rt::visibilityUniforms(hybridCamera, hybridBary);
            m.uniforms.material = m.material;
            m.uniforms.texture = &tetoTexture;
            m.uniforms.flip = flipV;
        }
        uint32_t p = micros();
        if (dual && parallelVS) {
            workerJob = JobRTPrepare;
            xTaskNotifyGive(renderTask);
            prepareRTGeometry(0);
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        } else
            prepareRTGeometry(0);
        hybridPrepUs = micros() - p;
        p = micros();
        if (dual) {
            workerJob = JobRTBin;
            xTaskNotifyGive(renderTask);
            binRTGeometry(0);
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        } else {
            binRTGeometry(0);
            binRTGeometry(1);
        }
        hybridBinUs = micros() - p;
    }
    if (dual) {
        workerJob = JobRT;
        xTaskNotifyGive(renderTask);
        drawRTBand(0, 0, rtSplit);
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    } else {
        drawRTBand(0, 0, H);
        rtBandUs[1] = 0;
        hybridRasterUs[1] = 0;
        rtStats[1] = {};
        rtSceneStats[1] = {};
    }
    return micros() - t;
}
static uint32_t rtHash() {
    uint32_t h = 2166136261u;
    for (int i = 0; i < W * H; i++) {
        h ^= fb[i];
        h *= 16777619u;
    }
    return h;
}
// Shared frame-rate display for all render paths. Measure complete frame intervals, not shader time.
static void drawFPSOverlay(int mode, bool diagnostic = false) {
    static int old = -1;
    static uint32_t prev = 0;
    static float avgUs = 0;
    uint32_t now = micros();
    if (old != mode) {
        old = mode;
        prev = now;
        avgUs = 0;
    } else if (!diagnostic && prev) {
        uint32_t dt = now - prev;
        if (dt)
            avgUs = avgUs > 0 ? avgUs * .7f + dt * .3f : float(dt);
    }
    prev = now;
    if (overlayOn) {
        if (avgUs > 0)
            overlayFps(fb, W, H, 1e6f / avgUs);
        else
            overlayText(fb, W, H, 0, 0, "-- FPS");
    }
}
static void drawRTFrame() {
    prepareRTView();
    rtPipe.raygen = rtGenerate;
    rtPipe.closestHit = rtHit;
    rtPipe.miss = rtMiss;
    rtPipe.maxDepth = 2;
    rtPipe.uniforms = nullptr;
    if (rtMode == 4) {
        rtDemo.texture = &tetoTexture;
        rtDemo.flip = flipV;
        rtDemo.shadows = (rtEffects & 1) == 0;
        rtDemo.reflections = (rtEffects & 2) == 0;
        rtPipe.closestHit = rt::demo::shade;
        rtPipe.miss = rt::demo::sky;
        rtPipe.uniforms = &rtDemo;
    }
    if (rtMode >= 5) {
        rtDemo.texture = &tetoTexture;
        rtDemo.flip = flipV;
        rtDemo.unlit = rtLighting == 0;
        rtDemo.shadows = rtMode != 7 && (rtLighting == 2 || rtLighting == 4);
        rtDemo.reflections = rtMode != 7 && (rtLighting == 3 || rtLighting == 4);
        rtPipe.closestHit = rt::demo::shade;
        rtPipe.miss = rt::demo::sky;
        rtPipe.uniforms = &rtDemo;
        hybridCamera.origin = rtView.origin;
        hybridCamera.right = rtView.right;
        hybridCamera.up = rtView.up;
        hybridCamera.forward = rtView.forward;
        hybridCamera.width = W;
        hybridCamera.height = H;
    } else
        rtDemo.unlit = false;
    uint32_t skyUs = updateSceneSky();
    uint32_t plain = renderRT(false);
    bool diagnostic = profileRequested;
    profileRequested = false;
    if (diagnostic) {
        uint32_t hash = rtHash(), prof = renderRT(true), hash2 = rtHash();
        Serial.printf(
            "RT PROFILE | mode %d | scene %u | lighting %u | pose %.4f | split %d | normal %.3f ms | instrumented %.3f ms | overhead %.3f ms | color hash %08x/%08x\n",
            rtMode, activeRTScene(), activeRTLighting(), angle, rtSplit, plain / 1000.f,
            prof / 1000.f, (int32_t(prof) - int32_t(plain)) / 1000.f, unsigned(hash),
            unsigned(hash2));
        uint64_t rays = 0;
        for (int core = 0; core < (dual ? 2 : 1); core++) {
            auto &s = rtStats[core];
            rays += rtMode >= 3 ? rtSceneStats[core].rays : s.rays;
            if (rtMode >= 3)
                Serial.printf(
                    " TLAS core %d | scene rays %llu | boxes %llu | instance tests %llu\n", core,
                    (unsigned long long)rtSceneStats[core].rays,
                    (unsigned long long)rtSceneStats[core].boxTests,
                    (unsigned long long)rtSceneStats[core].instanceTests);
            Serial.printf(
                " RT core %d | %.3f ms | rays %llu | hit rays %llu | AABB tests %llu | node visits %llu | triangle tests %llu | max stack %u\n",
                core, rtBandUs[core] / 1000.f, (unsigned long long)s.rays,
                (unsigned long long)s.hits, (unsigned long long)s.boxTests,
                (unsigned long long)s.nodeVisits, (unsigned long long)s.triangleTests,
                unsigned(s.maxStack));
        }
        Serial.printf(
            " RT profiled rays/s %.0f | visibility band0 %.3f band1 %.3f ms | prep %.3f bins %.3f | direct %d | sky %.3f\n",
            prof ? double(rays) * 1e6 / prof : 0.0, rtMode >= 6 ? hybridRasterUs[0] / 1000.f : 0.f,
            rtMode >= 6 ? hybridRasterUs[1] / 1000.f : 0.f, hybridPrepUs / 1000.f,
            hybridBinUs / 1000.f, int(directScene()), skyUs / 1000.f);
    } else if (dual && balance) {
        int diff = int(rtBandUs[1]) - int(rtBandUs[0]);
        if (diff > 500 || diff < -500) {
            int step = diff / 1200;
            if (!step)
                step = diff > 0 ? 1 : -1;
            rtSplit = std::max<int>(
                16, std::min<int>(H - 16, rtSplit + std::max<int>(-3, std::min<int>(3, step))));
        }
    }
    drawFPSOverlay(rtMode * 100 + activeRTScene() * 10 + activeRTLighting(), diagnostic);
    tft.submit(fb);
    if (!asyncMode)
        tft.wait();
    uint32_t now = millis();
    if (diagnostic) {
        rtReport = now;
        rtFrames = 0;
        rtRenderSum = 0;
        return;
    }
    rtFrames++;
    rtRenderSum += plain + skyUs;
    if (now - rtReport >= 1000) {
        Serial.printf(
            "MicroVK RT | mode %d | scene %u | lighting %u | FPS %.2f | Render %.3f ms | primary rays/s %.0f | cores %d | nextSplit %d | band0 %.3f | band1 %.3f | visibility0 %.3f | visibility1 %.3f | prep %.3f | bins %.3f | direct %d | sky %.3f\n",
            rtMode, activeRTScene(), activeRTLighting(), rtFrames * 1000.f / (now - rtReport),
            rtRenderSum / (rtFrames * 1000.f),
            rtMode >= 6 ? 0.0 : double(W * H) * rtFrames * 1000 / (now - rtReport), dual ? 2 : 1,
            rtSplit, rtBandUs[0] / 1000.f, rtBandUs[1] / 1000.f,
            rtMode >= 6 ? hybridRasterUs[0] / 1000.f : 0.f,
            rtMode >= 6 ? hybridRasterUs[1] / 1000.f : 0.f, hybridPrepUs / 1000.f,
            hybridBinUs / 1000.f, int(directScene()), skyUs / 1000.f);
        rtReport = now;
        rtFrames = 0;
        rtRenderSum = 0;
    }
}
void loop() {
    static uint32_t last = micros(), report = millis(), count = 0;
    static uint64_t rt = 0, st = 0, fr = 0, cp = 0, qu = 0, wt = 0, prepSum = 0;
    while (Serial.available()) {
        switch (Serial.read()) {
        case 'D':
            directSceneEnabled = !directSceneEnabled;
            resetRTReport();
            Serial.printf("Direct unlit: %d\n", directSceneEnabled);
            break;
        case 'C':
            rtCullBack = !rtCullBack;
            resetRTReport();
            Serial.printf("Scene raster cull: %d\n", rtCullBack);
            break;
        case 'T':
            cycleRT();
            break;
        case 'Y':
            setRTMode(rtMode >= 1 && rtMode < 4 ? rtMode + 1 : rtMode == 4 ? 0 : 1);
            break;
        case 'J':
            rtSceneChoice = (rtSceneChoice + 1) % 3;
            if (rtMode >= 5)
                setRTMode(rtMode);
            Serial.printf("Scene %u (0 Teto, 1 mirror floor, 2 tech demo)\n", rtSceneChoice);
            break;
        case 'I':
            rtLighting = (rtLighting + 1) % 5;
            if (rtMode >= 5)
                resetRTReport();
            Serial.printf(
                "Lighting selected %u, active %u (0 unlit, 1 direct, 2 shadows, 3 reflections, 4 both)\n",
                rtLighting, activeRTLighting());
            break;
        case 'U':
            rtEffects = (rtEffects + 1) % 4;
            if (rtMode == 4)
                resetRTReport();
            Serial.printf("RT demo shadows %d reflections %d\n", (rtEffects & 1) == 0,
                          (rtEffects & 2) == 0);
            break;
        case 'M':
            cycleSampler();
            shader = 3;
            break;
        case 'L':
            samplerLod = fminf(8.f, samplerLod + .5f);
            Serial.printf("LOD %.1f\n", samplerLod);
            break;
        case 'K':
            samplerLod = fmaxf(0.f, samplerLod - .5f);
            Serial.printf("LOD %.1f\n", samplerLod);
            break;
        case 'R':
            cycleTargetDemo();
            break;
        case 'V':
            viewportDemo = !viewportDemo;
            if (viewportDemo) {
                gpu.setViewport({20, 16, W - 40, H - 32});
                worker.setViewport({20, 16, W - 40, H - 32});
            } else {
                gpu.resetViewport();
                worker.resetViewport();
            }
            Serial.printf("Viewport: %d\n", viewportDemo);
            break;
        case 'A':
            alphaDemo = (alphaDemo + 1) % 4;
            shader = 3;
            Serial.printf("Alpha demo %d (0 opaque, 1 cutout, 2 alpha, 3 additive)\n", alphaDemo);
            break;
        case 'S':
            scissorDemo = !scissorDemo;
            Serial.printf("Scissor: %d\n", scissorDemo);
            break;
        case 'F':
            reverseFront = !reverseFront;
            Serial.printf("Front face: %s\n", reverseFront ? "CCW" : "CW");
            break;
        case 'q':
            profileRequested = true;
            break;
        case '9':
            binMode = !binMode;
            Serial.printf("Triangle bins: %d\n", binMode);
            break;
        case 'w':
            overlayOn = !overlayOn;
            Serial.printf("FPS overlay: %d\n", overlayOn);
            break;
        case 'f':
            affineMode = !affineMode;
            Serial.printf("Affine UV for small triangles: %d\n", affineMode);
            break;
        case 'g':
            balance = !balance;
            splitRow = H / 2;
            Serial.printf("Adaptive split: %d\n", balance);
            break;
        case 'v':
            projectionEnabled = !projectionEnabled;
            Serial.printf("Projection cache: %d\n", projectionEnabled && projectionCache);
            break;
        case 'n':
            clearBenchmark();
            extraBenchmark();
            break;
        case 'u':
            swapSIMD = !swapSIMD && extraSIMDTest();
            Serial.printf("SIMD swap: %d\n", swapSIMD);
            break;
        case 'h':
            edgeSIMD = !edgeSIMD && extraSIMDTest();
            Serial.printf("SIMD edges: %d\n", edgeSIMD);
            break;
        case 'a':
            incrementalUV = !incrementalUV;
            Serial.printf("Incremental UV: %d\n", incrementalUV);
            break;
        case 'x':
            if (simdEnabled)
                simdEnabled = false;
            else
                simdEnabled = simdTest();
            Serial.printf("SIMD clear: %d\n", simdEnabled);
            break;
        case 'o':
            fast = !fast;
            Serial.printf("Optimized: %d\n", fast);
            break;
        case 'p':
            parallelVS = !parallelVS;
            Serial.printf("Parallel VS: %d\n", parallelVS);
            break;
        case 'b':
            bench = !bench;
            break;
        case 'd':
            tft.wait();
            asyncMode = !asyncMode;
            break;
        case '3':
            mhz = 20;
            tft.setClock(mhz);
            break;
        case '4':
            mhz = 40;
            tft.setClock(mhz);
            break;
        case '5':
            mhz = 60;
            tft.setClock(mhz);
            break;
        case '6':
            mhz = 80;
            tft.setClock(mhz);
            break;
        case 'm':
            dual = renderTask && !dual;
            break;
        case '8':
            scene = 8;
            shader = 3;
            break;
        case '7':
            scene = 7;
            break;
        case '1':
            scene = 1;
            break;
        case '2':
            scene = 2;
            break;
        case 'e':
            gpu.fixedEdges = !gpu.fixedEdges;
            worker.fixedEdges = gpu.fixedEdges;
            Serial.printf("Edges: %s\n", gpu.fixedEdges ? "fixed" : "float");
            break;
        case 's':
            shader = (shader + 1) % 8;
            break;
        case 't':
            linearFilter = !linearFilter;
            Serial.printf("Filter: %s\n", linearFilter ? "bilinear" : "nearest");
            break;
        case 'z':
            depthOn = !depthOn;
            break;
        case 'c':
            cull = !cull;
            break;
        case ' ':
            animate = !animate;
            break;
        case '[':
            zoom = fmaxf(.5f, zoom / 1.15f);
            Serial.printf("Zoom %.2f\n", zoom);
            break;
        case ']':
            zoom = fminf(16.f, zoom * 1.15f);
            Serial.printf("Zoom %.2f\n", zoom);
            break;
        case 'i':
            pitch = fminf(1.4f, pitch + .12f);
            break;
        case 'k':
            pitch = fmaxf(-1.4f, pitch - .12f);
            break;
        case 'r':
            zoom = 4.f;
            pitch = 0;
            angle = 0;
            flipV = false;
            break;
        case 'y':
            flipV = !flipV;
            Serial.printf("Flip V %d\n", flipV);
            break;
        case 'j':
            angle -= .15f;
            break;
        case 'l':
            angle += .15f;
            break;
        case '+':
            mhz = min(80, mhz + 1);
            tft.setClock(mhz);
            break;
        case '-':
            mhz = max(5, mhz - 1);
            tft.setClock(mhz);
            break;
        }
    }
    uint32_t start = micros();
    float dt = (start - last) * 1e-6f;
    last = start;
    if (animate)
        angle += dt;
    if (rtMode) {
        bool capture = profileRequested;
        drawRTFrame();
        if (capture)
            last = micros();
        report = millis();
        count = 0;
        rt = st = fr = cp = qu = wt = prepSum = 0;
        return;
    }
    if (targetDemo) {
        drawTargetDemo(angle);
        drawFPSOverlay(1000 + targetDemo);
        tft.submit(fb);
        if (!asyncMode)
            tft.wait();
        profileRequested = false;
        report = millis();
        count = 0;
        rt = st = fr = cp = qu = wt = prepSum = 0;
        return;
    }
    Uniforms u{cosf(angle),
               sinf(angle),
               cosf(scene == 8 ? pitch : angle * .71f + pitch),
               sinf(scene == 8 ? pitch : angle * .71f + pitch),
               angle,
               scene == 8 ? zoom : zoom * .4f,
               scene == 8 ? .967896f : 0.f,
               scene == 8 ? -.0313213f : 0.f};
    uint32_t prepUs = 0;
    bool diagnostic = false;
    if (bench) {
        if (!prepared) {
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const uint16_t colors[] = {0xf800, 0x07e0, 0x001f, 0xffe0, 0xf81f, 0x07ff};
                    fb[y * W + x] = (y > 96 && ((x / 4 + y / 4) & 1)) ? 0 : colors[x * 6 / W];
                }
            prepared = true;
        }
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < W; ++x)
                fb[y * W + x] = ((x < W / 2) == ((millis() / 250) & 1)) ? 0xffff : 0;
        gpu.stats = {};
    } else {
        prepared = false;
        gpu.clear({.025f, .035f, .055f});
        Pipeline p{vertexShader,
                   shader == 0   ? basicShader
                   : shader == 1 ? waveShader
                   : shader == 2 ? gridShader
                   : shader == 3 ? textureShader
                   : shader == 4 ? litShader
                   : shader == 5 ? normalShader
                   : shader == 6 ? vmShader
                                 : uvShader,
                   depthOn, cull};
        p.attributes = shader == 3 || shader == 7 ? AttrUV
                       : shader == 4              ? (AttrUV | AttrNormal)
                       : shader == 5              ? AttrNormal
                       : shader == 6              ? AttrAll
                                                  : AttrColor;
        p.fragment565 = shader == 3 && !linearFilter && !(samplerDemo && scene == 8)
                            ? textureShader565
                            : nullptr;
        p.positionVertex = vertexPosition;
        if (shader == 3 && !linearFilter && !(samplerDemo && scene == 8)) {
            p.texture565 = scene == 8 ? &tetoTexture : &texture;
            p.textureFlipV = scene == 8 && flipV;
        }
        if (reverseFront) {
            p.cullMode = cull ? CullMode::Back : CullMode::None;
            p.frontFace = FrontFace::CCW;
        }
        if (alphaDemo && shader == 3) {
            p.state.enabled = true;
            p.fragmentRGBA = alphaDemoShader;
            p.state.alphaTest = alphaDemo == 1;
            p.state.blend = alphaDemo == 2   ? BlendMode::Alpha
                            : alphaDemo == 3 ? BlendMode::Additive
                                             : BlendMode::Opaque;
            p.state.depthWrite = alphaDemo == 1;
        }
        if (scissorDemo) {
            gpu.setScissor(20, 16, W - 40, H - 32);
            worker.setScissor(20, 16, W - 40, H - 32);
        } else {
            gpu.resetScissor();
            worker.resetScissor();
        }
        gpu.affineUV = worker.affineUV = affineMode;
        gpu.optimized = worker.optimized = fast;
        gpu.bindPipeline(p);
        gpu.bindUniforms(&u);
        VertexBuffer vb;
        IndexBuffer ib;
        if (scene == 1) {
            vb = {triangle, 3};
            ib = {triIdx, 3};
        } else if (scene == 8) {
            vb = {tetoVertices, sizeof(tetoVertices) / sizeof(*tetoVertices)};
            ib = {tetoIndices, sizeof(tetoIndices) / sizeof(*tetoIndices)};
        } else if (scene == 7) {
            vb = {modelVertices, modelVertexCount};
            ib = {modelIndices, modelIndexCount};
        } else {
            vb = {mesh, 24};
            ib = {meshIndices, 36};
        }
        gpu.bindVertexBuffer(vb);
        gpu.bindIndexBuffer(ib);
        worker.bindPipeline(p);
        worker.bindUniforms(&u);
        worker.bindVertexBuffer(vb);
        worker.bindIndexBuffer(ib);
        uint32_t ps = micros();
        const Varying *cached = nullptr;
        const bool posPath =
            fast && projectionEnabled && scene == 8 && posReady && (p.attributes & AttrNormal) == 0;
        usedPosPath = posPath;
        if (posPath) {
            if (dual && parallelVS && renderTask && posCount > 64) {
                size_t mid = posCount / 2;
                workerJob = JobPreparePos;
                workerPrepBegin = mid;
                workerPrepEnd = posCount;
                xTaskNotifyGive(renderTask);
                gpu.preparePositionRange(posFirst, posProjection, 0, mid);
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            } else
                gpu.preparePositionRange(posFirst, posProjection, 0, posCount);
            gpu.bindPrepared(nullptr);
            worker.bindPrepared(nullptr);
            gpu.bindProjection(posProjection);
            worker.bindProjection(posProjection);
            gpu.bindPositionStream(posMap);
            worker.bindPositionStream(posMap);
            gpu.bindUVStream(posUV);
            worker.bindUVStream(posUV);
        } else {
            gpu.bindPositionStream(nullptr);
            worker.bindPositionStream(nullptr);
            gpu.bindUVStream(nullptr);
            worker.bindUVStream(nullptr);
            if (fast)
                ensureLegacyCaches();
            prepareProjection = projectionEnabled && projectionCache;
            if (fast && vertexCache && vb.count <= cacheCapacity) {
                if (dual && parallelVS && renderTask && vb.count > 64) {
                    size_t mid = vb.count / 2;
                    workerJob = JobPrepare;
                    workerPrepDst = vertexCache;
                    workerPrepBegin = mid;
                    workerPrepEnd = vb.count;
                    xTaskNotifyGive(renderTask);
                    gpu.prepareVerticesRange(vertexCache, 0, mid);
                    if (prepareProjection)
                        gpu.prepareProjectionRange(vertexCache, projectionCache, 0, mid);
                    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                } else {
                    gpu.prepareVertices(vertexCache);
                    if (prepareProjection)
                        gpu.prepareProjectionRange(vertexCache, projectionCache, 0, vb.count);
                }
                cached = vertexCache;
            }
            gpu.bindPrepared(cached);
            worker.bindPrepared(cached);
            gpu.bindProjection(cached && prepareProjection ? projectionCache : nullptr);
            worker.bindProjection(cached && prepareProjection ? projectionCache : nullptr);
        }
        prepUs = micros() - ps;
        auto draw = [&]() {
            const bool bins = posPath && binMode && binListA && binListB;
            if (bins) {
                const size_t nt = vb.count ? ib.count / 3 : 0;
                if (dual) {
                    const size_t mid = nt / 2;
                    workerJob = JobBin;
                    workerBinFirst = mid;
                    workerBinEnd = nt;
                    xTaskNotifyGive(renderTask);
                    const size_t na = gpu.binTriangles(0, mid, binListA);
                    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                    gpu.bindTriangleBins(binListA, na, binListB, workerBinCount);
                    worker.bindTriangleBins(binListA, na, binListB, workerBinCount);
                } else {
                    const size_t mid = nt / 2;
                    const size_t na = gpu.binTriangles(0, mid, binListA);
                    const Profile firstProfile = gpu.profile;
                    const size_t nb = gpu.binTriangles(mid, nt, binListB);
                    if (gpu.profiling) {
                        for (int k = 0; k < StageCount; k++) {
                            gpu.profile.ticks[k] += firstProfile.ticks[k];
                            gpu.profile.calls[k] += firstProfile.calls[k];
                        }
                        gpu.profile.total += firstProfile.total;
                        gpu.profile.clipped += firstProfile.clipped;
                        gpu.profile.clipSkipped += firstProfile.clipSkipped;
                    }
                    gpu.bindTriangleBins(binListA, na, binListB, nb);
                }
            } else {
                gpu.bindTriangleBins(nullptr, 0, nullptr, 0);
                worker.bindTriangleBins(nullptr, 0, nullptr, 0);
            }
            if (dual) {
                workerJob = JobRaster;
                xTaskNotifyGive(renderTask);
                uint32_t t = micros();
                gpu.drawBand(0, splitRow);
                mainRasterUs = micros() - t;
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                gpu.stats.fragments += worker.stats.fragments;
            } else
                gpu.drawBand(0, H);
        };
        if (profileRequested) {
            profileRequested = false;
            diagnostic = true;
            if (edgeSIMD || incrementalUV) {
                Serial.println("PROFILE: disable h/a experimental modes first");
                draw();
            } else {
                uint32_t plain = micros();
                draw();
                plain = micros() - plain;
                auto plainFragments = gpu.stats.fragments;
                gpu.clear({.025f, .035f, .055f});
                gpu.profiling = worker.profiling = true;
                uint32_t prof = micros();
                draw();
                prof = micros() - prof;
                gpu.profiling = worker.profiling = false;
                Serial.printf(
                    "PROFILE pose angle %.4f | split %d | VS wall %.3f ms | raster normal %.3f ms | instrumented %.3f ms | overhead %.3f ms | fragments %u/%u\n",
                    angle, splitRow, prepUs / 1000.f, plain / 1000.f, prof / 1000.f,
                    (int32_t(prof) - int32_t(plain)) / 1000.f, unsigned(plainFragments),
                    unsigned(gpu.stats.fragments));
                static const char *names[] = {"Fetch (+ uncached VS)",    "Clip/outcodes",
                                              "Cull/band reject",         "Projection",
                                              "Triangle setup",           "Coverage (+ row setup)",
                                              "Depth (+ barycentrics)",   "Interpolation",
                                              "Shader (+ sampling/pack)", "Store"};
                for (int core = 0; core < (dual ? 2 : 1); ++core) {
                    const auto &pr = core ? worker.profile : gpu.profile;
                    uint64_t sum = 0;
                    Serial.printf("PROFILE band %d | total %.3f ms\n", core, pr.total / 240000.f);
                    for (int k = 0; k < StageCount; k++) {
                        sum += pr.ticks[k];
                        Serial.printf("  %-25s %9.3f ms | %u calls | %.1f cycles/call\n", names[k],
                                      pr.ticks[k] / 240000.0, unsigned(pr.calls[k]),
                                      pr.calls[k] ? double(pr.ticks[k]) / pr.calls[k] : 0.0);
                    }
                    Serial.printf("  Clipped triangles: %u full clips, %u skipped by band hull\n",
                                  unsigned(pr.clipped), unsigned(pr.clipSkipped));
                    Serial.printf("  Unattributed (incl instrumentation): %.3f ms\n",
                                  (double(pr.total) - double(sum)) / 240000.0);
                    Serial.printf(
                        "  bbox area per band <=4/16/64/256/1024/>1024: %u %u %u %u %u %u\n",
                        pr.hist[0], pr.hist[1], pr.hist[2], pr.hist[3], pr.hist[4], pr.hist[5]);
                }
                uint32_t best = 0xffffffffu;
                for (int j = 0; j < 128; j++) {
                    uint32_t a = profileClock(), b = profileClock();
                    if (b - a < best)
                        best = b - a;
                }
                Serial.printf(
                    "  Minimum back-to-back clock delta: %u cycles (not full instrumentation overhead)\n",
                    best);
            }
        } else {
            draw();
            if (dual && balance) {
                int32_t diff = int32_t(workerRasterUs) - int32_t(mainRasterUs);
                if (diff > 500 || diff < -500) {
                    int step = diff / 1200;
                    if (step == 0)
                        step = diff > 0 ? 1 : -1;
                    splitRow = std::max<int>(
                        16, std::min<int>(H - 16,
                                          splitRow + std::max<int>(-3, std::min<int>(3, step))));
                }
            }
        }
    }
    drawFPSOverlay(0, diagnostic);
    uint32_t rendered = micros();
    tft.submit(fb);
    uint32_t wait = tft.waitUs;
    if (!asyncMode) {
        tft.wait();
        wait += tft.waitUs;
    }
    cp += tft.copyUs;
    qu += tft.queueUs;
    wt += wait;
    uint32_t done = micros();
    if (diagnostic) {
        last = done;
        report = millis();
        count = 0;
        rt = st = fr = cp = qu = wt = prepSum = 0;
        return;
    }
    prepSum += prepUs;
    rt += rendered - start;
    st += done - rendered;
    fr += gpu.stats.fragments;
    count++;
    uint32_t now = millis();
    if (now - report >= 1000) {
        Serial.printf(
            "%s %s | FPS %.2f | Render %.3f ms | Submit+wait %.3f ms | Swap %.3f | Queue %.3f | Wait %.3f | triangles %u | fragments/frame %.0f | shader %d | depth %d | cull %d | SPI req %d MHz | cores %d | opt %d | pvs %d | simd %d | swapSIMD %d | edgeSIMD %d | incUV %d | VS cache %.3f ms | path %s | affine %d | balance %d | nextSplit %d | band0 %.3f | band1 %.3f | alpha %d | scissor %d | front %s\n",
            bench ? "BENCH" : "MicroVK", asyncMode ? "ASYNC" : "SYNC",
            count * 1000.f / (now - report), rt / (count * 1000.f), st / (count * 1000.f),
            cp / (count * 1000.f), qu / (count * 1000.f), wt / (count * 1000.f),
            gpu.stats.triangles, float(fr) / count, shader, depthOn, cull, mhz, dual ? 2 : 1, fast,
            parallelVS, simdEnabled, swapSIMD, edgeSIMD, incrementalUV, prepSum / (count * 1000.f),
            usedPosPath ? "pos" : "legacy", int(affineMode), int(balance), splitRow,
            mainRasterUs / 1000.f, workerRasterUs / 1000.f, alphaDemo, int(scissorDemo),
            reverseFront ? "CCW" : "CW");
        report = now;
        count = 0;
        rt = st = fr = cp = qu = wt = prepSum = 0;
    }
}
