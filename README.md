# MicroVK

Experimental C++14 software renderer for ESP32-S3, with a portable rendering core and a 160 × 128 ST7735 display demo. Current version: **0.6.3.1**.

MicroVK provides programmable rasterization, native triangle ray tracing and hybrid rendering on the CPU. The ESP32-S3 demo uses two CPU cores, optional PIE SIMD helpers and SPI DMA display transfers. This is a custom graphics API, not a Vulkan implementation.

Created by **VladTop46**.

[API reference](docs/API.md) · [Development and formatting](docs/DEVELOPMENT.md) · [Changelog](CHANGELOG.md)

![MicroVK demo with Teto, checker floor and sphere on an ST7735 display](photo.png)

## Features

- Indexed triangles, homogeneous clipping, perspective-correct interpolation, depth testing and backface culling.
- Native C++ vertex/fragment callbacks and an experimental scalar shader VM.
- RGB565 textures, nearest/bilinear sampling, explicit sampler addressing and mip levels.
- Alpha testing/blending, scissor, viewport, stencil and borrowed render targets.
- Position/projection caches, triangle bins and a specialized opaque texture loop.
- Triangle BLAS, instance TLAS, ray generation/hit/miss callbacks, shadows and bounded reflections.
- Hybrid visibility rendering with secondary ray queries, plus a raster-only scene mode.
- Serial profiling, FPS overlay and host regression tests.

## Hardware

The supplied PlatformIO environment targets `esp32-s3-devkitc-1`, with **16 MB Flash and octal PSRAM** (`qio_opi`). Match these settings to your actual module; the generic board identifier alone does not guarantee this memory configuration. The demo sets the CPU to 240 MHz and uses Arduino with ESP-IDF SPI/FreeRTOS APIs.

The display driver is configured for a **160 × 128 ST7735 RGB565 panel**, landscape orientation and zero pixel offsets. Other panel variants may require initialization, color-order or offset changes in [`src/st7735_dma.cpp`](src/st7735_dma.cpp).

| Display signal | ESP32-S3 GPIO |
| --- | --- |
| CS | 10 |
| DC / A0 | 9 |
| RST / RES | 8 |
| MOSI / SDA | 11 |
| SCK / SCL | 12 |

Connect common ground and power/backlight according to your display module's requirements; the driver does not control backlight. MISO is unused. The driver owns SPI2_HOST.

SPI starts at a requested 60 MHz. Panel limits vary; if the image is unstable, select 20 MHz with Serial key `3`, or lower the initial `mhz` value in `src/main.cpp`.

## Build and run

The demo requires a local `include/teto.hpp` containing `tetoVertices`, `tetoIndices` and `tetoTexture`. This mesh/texture header is excluded from Git and must be supplied separately after cloning. The source model is [Low-poly Kasane Teto](https://sketchfab.com/3d-models/low-poly-kasane-teto-f6523103b1254b808bfa8ec5136dd3c5). This snapshot does not include a converter that generates the complete textured header.

Install PlatformIO Core, or open this directory in VS Code with the PlatformIO extension. From the project root:

```sh
pio run -e esp32-s3
pio run -e esp32-s3 -t upload
pio device monitor -b 115200
```

If automatic port selection fails, pass `--upload-port` to the upload command and `--port` to the monitor. The configuration enables USB CDC at boot; select the port exposed by the board.

The default view is textured Teto in the original raster mode, with depth testing, backface culling, two-core rendering when available, triangle bins and the FPS overlay enabled. Send case-sensitive keys through the serial terminal.

## Demo controls

| Key | Action |
| --- | --- |
| `T` | Cycle original raster (0) → Full RT (5) → Hybrid (6) → scene raster (7) → original raster |
| `J` | In modes 5–7: cycle Teto / Teto + floor / Teto + floor + sphere |
| `I` | In modes 5–7: cycle unlit / direct / shadows / reflections / both; default both |
| `Y` | Cycle legacy RT modes 1–4, then return to original raster |
| `U` | Toggle shadow/reflection combinations in legacy RT mode 4 |
| `space`, `r` | Pause rotation / reset camera |
| `j` / `l`, `i` / `k` | Rotate / adjust pitch |
| `[` / `]`, `y` | Zoom out/in / flip texture V |
| `q`, `w` | Capture profiling frame / toggle FPS overlay |
| `m`, `g` | Toggle one/two cores / adaptive band split |
| `1` / `2` / `7` / `8` | Original raster mesh: triangle / cube / torus / Teto |
| `s`, `t`, `z`, `c` | Original raster: shader / filter / depth / culling |
| `C`, `D` | Scene raster/hybrid: culling / direct unlit shortcut |
| `e`, `o`, `v`, `9`, `p` | Toggle fixed edges / caches / projection / bins / parallel preparation |
| `M`, `L` / `K` | Sampler demo / increase or decrease explicit LOD |
| `A`, `S`, `F` | Alpha demo / scissor / reverse front winding |
| `V`, `R` | Inset viewport / render-target and stencil demos |
| `3` / `4` / `5` / `6`, `+` / `-` | Requested SPI 20/40/60/80 MHz / adjust by 1 MHz |
| `b`, `d` | Bandwidth diagnostic / asynchronous or synchronous display submit |
| `x`, `u`, `h`, `a`, `f`, `n` | SIMD clear / swap / experimental edges / incremental UV / approximate affine UV / self-tests and benchmarks |

Scene raster mode 7 uses unlit or direct lighting with no BVH queries. In modes 6/7, lighting 0 uses the direct unlit path by default; `D` switches it back to visibility shading for comparison. Original raster and scene renderers use different camera/culling settings, so their FPS values are not an identical-workload comparison. See the [API reference](docs/API.md) for profiling and state contracts.

## Host tests

Requirements: Bash and a C++14 compiler (`g++` by default). No board or Arduino installation is needed for these tests.

```sh
bash tools/test_host.sh
# Choose another compiler if needed:
CXX=clang++ bash tools/test_host.sh
```

The script builds into a temporary directory, runs all `tests/*.cpp` programs and removes its build files. The full suite requires the same local `include/teto.hpp`; it is not included in a fresh clone. The current 20 programs cover raster paths, clipping, render state, sampling, caches, profiling, BLAS/TLAS queries and hybrid rendering. The opaque raster checksum is `4b4ed954cfc8b303` with the current default host flags; the checksum program prints its value for comparison and does not enforce that value automatically. Results can depend on compiler and floating-point settings.

All 20 host programs passed after formatting, and `pio run -e esp32-s3` built successfully with the local Espressif32 9.0.0 / Arduino 4.0.0 environment. Existing type/printf compiler warnings remain. Host tests use scalar SIMD fallbacks and do not exercise ESP32 scheduling, real PIE instructions, SPI DMA or display output. Hardware operation and FPS still require board validation; see [development notes](docs/DEVELOPMENT.md).

## Project layout

| Path | Contents |
| --- | --- |
| `include/`, `src/` | Rendering API, implementation, demo and display driver |
| `tests/` | Portable host regression programs |
| `tools/test_host.sh` | Host build and test runner |
| `tools/format.sh`, `.clang-format` | Automated C++ formatting and style check |
| `tools/obj2header.py` | OBJ → normalized indexed C++ mesh converter |
| `assets/torus.obj` | Source mesh for `include/model.hpp` |
| `docs/API.md` | Current API contracts and examples |
| `CHANGELOG.md` | Historical release notes |

## Limitations

The API is experimental. It does not implement Vulkan compatibility, SPIR-V parsing/JIT, compute shaders, MSAA or a full physically based/path-traced renderer. Native RT uses FP32 triangle intersections that are not watertight, fixed example ray biases and opaque geometric occlusion; alpha-aware AnyHit and procedural intersections are not implemented. Applications own buffers, cache invalidation and synchronization.

Affine UV and incremental UV are optional approximations and default off. Real board performance depends on scene, memory placement, lighting and panel bandwidth; host results are correctness checks, not ESP32 FPS claims.

## License

MicroVK code is licensed under the [BSD 3-Clause License](LICENSE).

Copyright (c) 2026 **VladTop46**.

Source redistributions must retain the copyright notice, license conditions and disclaimer. Binary redistributions must reproduce them in the accompanying documentation or other materials. This preserves attribution; a visible credit in the application UI is not required. The author's name may not be used to endorse derived products without permission. See `LICENSE` for the full terms.

## Experimental multibackend work

See [Multibackend foundation](docs/MULTIBACKEND.md) for the portable interface and host shader compiler.

Desktop software runtime (Native / ESP32 Strict): [build and profile documentation](docs/DESKTOP_RUNTIME.md).

Desktop scheduler Stage 3: see [docs/STAGE3.md](docs/STAGE3.md).
