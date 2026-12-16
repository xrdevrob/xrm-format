# Open Spatial Cinema Format (`.xrm`) v1.0 Specification

## Container
A `.xrm` file is an uncompressed ZIP archive (`ZIP_STORED`) enabling zero-copy `mmap` and HTTP byte-range streaming.

```text
Movie.xrm
├── manifest.json            # Master metadata, cadence hints, tier flags, chunk index
├── sync/audio.afp           # Binary spectrogram landmark hashes for real-TV mic sync
├── tracks/lighting.lgt      # Binary perimeter RGB + avg luma + bass energy @ video fps
├── tracks/haptics.json      # Optional tactile/controller cues
├── chunks/chunk_*.json      # Time-sliced 3D spatial events & room-anchor cues
└── assets/
    ├── openxr/*.glb         # glTF 2.0 + KTX2 ASTC 4x4/6x6
    └── visionos/*.usdz      # RealityKit-optimized OpenUSD
```

## Conformance Tiers
* **Tier 1 (Ambient & Haptics):** `manifest.json`, `tracks/lighting.lgt`, `tracks/haptics.json`
* **Tier 2 (3D Props & Environments):** Tier 1 + `chunks/*.json` + `assets/*`
* **Tier 3 (Interactive MR + Real-TV Sync):** Tier 2 + `sync/audio.afp` + room mesh/hand triggers

## Binary Headers (Little-Endian)
* **`.lgt` (24 bytes):** `magic="XRML"`, `u16 version=1`, `u16 flags`, `f32 fps`, `u32 frame_count`, `u8 top, bottom, left, right`, `u32 reserved`. Followed by `frame_count * (total_zones * 3 + 2)` bytes.
* **`.afp` (24 bytes):** `magic="XRMA"`, `u16 version=1`, `u16 sample_rate=16000`, `u16 fft_size=1024`, `u16 hop_size=512`, `u32 duration_ms`, `u32 landmark_count`, `u32 reserved`. Followed by `landmark_count` sorted 8-byte `(u32 hash, u32 time_ms)` records.
