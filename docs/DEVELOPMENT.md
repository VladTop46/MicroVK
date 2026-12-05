# Development

Run commands from the project root. The portable core uses C++14; the firmware additionally needs the Arduino ESP32-S3 toolchain through PlatformIO.

## Format C++

```sh
bash tools/format.sh
bash tools/format.sh --check
```

The first command updates files; `--check` reports formatting differences without writing. Both use `.clang-format`. The style uses 4-space indentation, a 100-column target and attached braces. Include order, string literals and comment text are preserved. Formatting was applied with **clang-format 23.1.5**; use the same release for reproducible checks. Select a different executable with `CLANG_FORMAT=/path/to/clang-format`.

The script includes C++ implementation files, public headers and tests. Generated/static numeric tables in `include/model.hpp`, `include/teto.hpp` and `include/rt_sphere.hpp` are excluded, also through `.clang-format-ignore`. Assembly and utility scripts retain their existing formatting. No code generation or refactoring is performed by the formatter.

## Test the portable core

```sh
bash tools/test_host.sh
CXX=clang++ bash tools/test_host.sh
```

Before running the full suite, supply the local `include/teto.hpp` described in the [README](../README.md#build-and-run); it is excluded from Git.

The runner compiles with `-std=c++14 -O2`, links the portable sources and runs each test executable. It stops on a compilation failure or nonzero test exit status. Assertions are active; do not add `-DNDEBUG` when using these regression tests. Build artifacts live in an automatically cleaned temporary directory.

`test_opaque_hash` prints a baseline rather than asserting it. Compare its output (`4b4ed954cfc8b303` for the default host build) when changing the opaque raster path. Compiler and floating-point differences may affect checksums.

Host tests omit `src/main.cpp`, `src/st7735_dma.cpp` and Xtensa assembly. A passing host suite does not verify firmware compilation, FreeRTOS synchronization or hardware SIMD/DMA behavior.

## Build the firmware

```sh
pio run -e esp32-s3
```

The environment currently uses an unpinned `espressif32` platform. Record the platform/toolchain versions with firmware measurements; the locally installed version is not a dependency lock for other contributors. See [`platformio.ini`](../platformio.ini) and the [README hardware section](../README.md#hardware) before flashing.

On the board, SIMD self-tests run at startup. Serial key `n` runs additional self-tests/benchmarks; `q` captures a fixed pose with normal/instrumented timings and hashes. Compare the same camera, scene and lighting, and separate correctness from FPS measurements. Validate both one-core and two-core operation after changing worker jobs or shared state.

## Regenerate the torus mesh

```sh
python3 tools/obj2header.py assets/torus.obj include/model.hpp
```

The converter normalizes OBJ geometry, triangulates polygon faces and emits indexed C++ arrays. Keep generated numeric data out of formatting-only changes. The Teto mesh/texture is a local-only dependency in `include/teto.hpp`, excluded from Git. The RT sphere is a bundled static table; this snapshot has no regeneration workflow for either header.

## Documentation

- Keep current behavior and contracts in [`API.md`](API.md).
- Keep hardware setup and common controls in [`README.md`](../README.md).
- Put historical behavior and release-specific measurements in [`CHANGELOG.md`](../CHANGELOG.md).
- The root [`API.md`](../API.md) is a navigation link, not a second reference copy.

## Validation of this snapshot

After the formatting/documentation cleanup:

- `bash tools/format.sh --check` passes with clang-format 23.1.5.
- All 20 host test programs pass; the opaque raster checksum remains `4b4ed954cfc8b303`.
- `pio run -e esp32-s3` succeeds with Espressif32 9.0.0, Arduino 4.0.0 and Xtensa GCC 15.2.0.
- The firmware build reports 163,840 bytes static RAM and 760,125 bytes program size. These do not include runtime SRAM/PSRAM allocations.
- Existing warnings concern an enum/integer conditional in the rasterizer and `%u` arguments whose target type is `unsigned long` in demo logging. They are outside this formatting change.

This verification did not upload firmware or test physical display output, board FPS or dual-core behavior on hardware. Original source code is preserved apart from whitespace and macro line continuations; the three numeric asset headers and assembly are byte-identical to their pre-formatting versions.
