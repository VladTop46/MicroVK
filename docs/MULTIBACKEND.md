# Multibackend foundation (stage 1)

The legacy `mvk::Device` and firmware are unchanged. `mvk::portable::Backend` is a new, deliberately small synchronous interface for backend-independent applications. `Software` wraps the existing rasterizer. `Draw` accepts indexed clip-space vertices and MicroSPIR fragment programs, no native callback pointers. All inputs are borrowed until draw returns. Target coordinates are +Y up, depth 0..1, RGB565 readback is top-row first. Clear resets color and depth. Only opaque triangle lists, optional depth test, and the existing scalar fragment ISA are in this first contract. No texture, programmable vertex stage, resource handles, blending or GPU backend yet.

## Host build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The portable test renders a triangle, checks its coverage and color, tests invalid inputs, and writes `build/portable.vert` and `build/portable.frag`. If `glslangValidator` is present at configure time, CTest also compiles both to SPIR-V. On Arch install `glslang`, `vulkan-headers`, `vulkan-icd-loader`, `vulkan-radeon` (AMD) and optionally `vulkan-validation-layers` and `spirv-tools` before reconfiguring. The GLSL compiler is host-only and never included in the ESP32 build. The generated shader ABI uses a 64-byte push-constant array (zero-fill missing uniforms), vertex attributes position/color/UV/normal, and fragment varyings color/UV/normal. Use a positive-height Vulkan viewport with the emitted Y flip. Floating-point exceptional values and quantization differences are not guaranteed identical. No Vulkan draw has been implemented or verified in this stage.

## Next

1. Offscreen Vulkan implementation of the same Backend contract: device/queue, render target and depth, staging/readback, shader modules and pipeline, draw indexed. Convert readback to RGB565 with CPU semantics. Validate against the CPU triangle and depth/coverage tests.
2. Add texture/sampler and state contracts, vertex transform shader, then compare textured meshes. Keep legacy fused paths intact.
3. Device capability profiles, resource budgets and capture/replay. Then MicroRW integration.

The legacy host suite still requires the local `include/teto.hpp` excluded by the repository. This change does not add it to Git.

**Stage 2 update:** software-first development is now the priority. See [Desktop Runtime](DESKTOP_RUNTIME.md) for the extended portable draw contract, host runtime and strict profile. Vulkan work is deferred.
