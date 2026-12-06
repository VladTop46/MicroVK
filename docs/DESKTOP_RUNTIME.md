# Desktop Runtime — Stage 2

Software-first. Stage 1 is required. The legacy rasterizer and ESP32 firmware remain unchanged. The portable interface now also accepts a built-in textured fragment path (vertex color modulation, RGB565/A8, sampler, explicit LOD 0), culling and extended fragment state. The original MicroSPIR fragment path remains available. MicroSPIR texture instructions and a programmable portable vertex stage are not implemented. SDL3 displays the completed software framebuffer; SDL may use GPU acceleration for presentation only.

## Build and run (Arch Linux)

```sh
sudo pacman -S --needed sdl3 cmake ninja
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/microvk-demo --profile native --width 640 --height 480 --threads 12
./build/microvk-demo --profile esp32s3 --scale 5
./build/microvk-demo --headless --profile esp32s3 --frames 120 --output preview.ppm
```

SDL3 is optional at configure time. Without it only headless mode works. Escape or window close exits. `--frames N` runs a finite number of frames. Headless output uses deterministic animation steps. `--scale` changes initial window size, not the render target. FPS includes presentation; render average measures clear and synchronous draw. The cube is generated procedurally and uses no external assets.

| Limit | Native | ESP32 Strict |
|---|---|---|
| Render target | up to 32767 per dimension (demo cap 8192) | up to 160x128 |
| Texture dimensions | up to 32767 | up to 256x256 |
| Logical live draw budget | size_t maximum | 6 MiB |
| Vertices per draw | 65536 | 65536 |
| Indices per draw | size_t maximum | 196608 |
| Worker bands | up to target height (demo cap 128) | 2 |
| MicroSPIR instructions | 128 | 128 |

Strict limits are configurable engineering choices, not physical hardware limits. The 6 MiB budget leaves a nominal 2 MiB of the 8 MiB PSRAM for other uses; it is not a measurement of free PSRAM. Accounting includes the owned RGB565/D32/S8 target, current borrowed vertex/index/uniform data, shader bytecode or texture levels including alpha. It does NOT include all application allocations, other live borrowed resources, allocator overhead, scratch buffers, thread stacks, Flash storage or internal SRAM. Full resource residency accounting requires a future resource manager. Strict mode does not emulate Xtensa clocks, cache, DMA or PSRAM bandwidth. Test performance on real hardware. Both profiles use the same CPU rasterizer and RGB565 quantization. No Vulkan rendering yet.

The host runtime renders disjoint row bands with separate Device instances sharing attachments. Each draw is synchronous; workers are created and joined per draw, so this is not yet a persistent thread pool or optimal for many small draws. Existing ESP32 dual-core scheduling is untouched. The test verifies identical 1/2-worker color output with alpha test. Tests do not yet cover every pipeline state.

## Next

Persistent worker pool and prepared geometry sharing, resource ownership and complete budget accounting, portable vertex transform/texture instructions, then MicroRW integration. Vulkan remains deferred. Stage 1 GLSL/SPIR-V tests still run when glslangValidator is installed. SDL3 window execution and Xtensa builds were not verified in the authoring environment.
