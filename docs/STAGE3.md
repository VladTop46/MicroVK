# Stage 3 — Persistent desktop scheduler

Apply on top of Stage 2. Existing ESP32 firmware and rasterizer sources are untouched. Runtime owns a persistent synchronous pool; one caller participates and N-1 threads wait for work. A draw completes before the next draw begins, preserving depth, blending and stencil ordering. Single-submitter only. Work is divided into disjoint horizontal bands; dynamic mode queues up to 2*N bands, static mode N. This is not a two-dimensional tile binning implementation: triangle setup/clipping can still be repeated per band. Clear runs in parallel. Shared prepared varying/projection arrays are rebuilt once per draw and reused across frames. No new vertex shader functionality is introduced. Scratch is charged against the logical budget and discarded when it cannot fit; this is not full residency accounting. Thread stacks, transient allocator overhead and other live application assets remain excluded.

SDL3Display is a presentation-only RAII wrapper. It owns a single SDL video session and uploads RGB565 pixels; GPU acceleration of presentation is possible, but the 3D rasterizer is CPU-only.

## Build

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
bash tools/test_host.sh
```

## Benchmark

```sh
for t in 1 2 4 6 8 12 16 24; do
  ./build/microvk-demo --headless --width 1920 --height 1080 --threads "$t" --frames 1000
 done
for s in geometry drawcalls fillrate overdraw texture; do
  ./build/microvk-demo --headless --width 640 --height 480 --threads 12 --scene "$s" --frames 100
 done
./build/microvk-demo --headless --profile esp32s3 --scene drawcalls --frames 100
```

Add `--static-bands` for a controlled scheduling comparison. Default scene `cube` matches the previous demo's geometry and headless time steps. Stress scenes are synthetic: geometry = 8192 triangles (one draw); drawcalls = 256 separate quads (512 triangles); fillrate = fullscreen textured quad; overdraw = eight fullscreen layers back-to-front in depth; texture = fullscreen quad with repeating 1024² texture (256² in Strict). Final output reports clear, prep (validation and projection), raster+sync (includes worker dispatch/wait), draw and job counts. Timings are wall-clock, not sums of worker CPU times. PPM output is last frame. Strict still does not simulate Xtensa speed or memory bus.

Tests: pool repeated submissions and exception propagation/reuse; cached and unprepared color comparison, depth tolerance and stencil comparison, static/dynamic comparison, six stress scenes in Strict, existing host regression suite. SDL3 and Xtensa execution not verified in authoring environment. Next: MicroRW compatibility implementation; resource residency, portable vertex stages and draw batching still outstanding.
