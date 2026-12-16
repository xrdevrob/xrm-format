# `xrm-format` — Open Spatial Cinema Format (`.xrm`) & `libxrmcore`

Open-source (MIT) specification, zero-GC C++20 playback/sync SDK (`libxrmcore`), Swift 6 package (`XrmKit`), and FFmpeg pack compiler for **`.xrm` Spatial Cinema sidecars**—designed to be as easy for media players to adopt as `.srt` subtitles.

## Features
* **Single-File Uncompressed `.xrm` Container (`ZIP_STORED`)** — drop `Movie.xrm` next to `Movie.mkv` or stream byte-ranges over HTTPS.
* **3-Tier Conformance** — adopt Tier 1 (pre-baked Room Ambilight & haptics) in a day, Tier 2 (`.glb`/`.usdz` 3D cues) in a week, or Tier 3 (hand interactions + real-TV audio-fingerprint sync).
* **Drop-In Integration** — CMake (`xrmcore`), Swift Package Manager (`XrmKit` for visionOS / macOS / iOS), and clean C-ABI (`core/include/xrm/xrm.h`) for OpenXR, RealityKit, Unity, or WASM.

## Quickstart

### C++ / CMake
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
python3 tools/xrm_pack.py --generate-demo demo_out/demo.mp4 --output demo_out/demo.xrm --afp-indexer build/xrm-afp-index --export-pcm demo_out/demo_16khz.f32
./build/test_xrmcore demo_out/demo.xrm demo_out/demo_16khz.f32
```

### Swift 6 / visionOS (SwiftPM)
```bash
swift test
```
