# Open Spatial Cinema Format (`.xrm`) v1.1 Specification

## Container
A `.xrm` file is an uncompressed ZIP archive (`ZIP_STORED`) enabling zero-copy `mmap` and HTTP byte-range streaming.

```text
Movie.xrm
├── manifest.json            # Master metadata, cadence hints, tier flags, chunk index
├── sync/audio.afp           # Binary spectrogram landmark hashes for real-TV mic sync
├── tracks/lighting.lgt      # Binary perimeter RGB + avg luma + bass energy @ video fps
├── tracks/haptics.json      # Optional tactile/controller cues
├── chunks/chunk_*.json      # Time-sliced 6-primitive spatial events
└── assets/
    ├── openxr/*.glb         # glTF 2.0 + KTX2 ASTC 4x4/6x6
    ├── visionos/*.usdz      # RealityKit-optimized OpenUSD
    └── worlds/*.spz         # 3D Gaussian Splat worlds for stencil portals & Step Inside
```

## v1.1 Composable Spatial Primitive Grammar
1. `ambient_light` (`tracks/lighting.lgt`) — continuous 26-zone room bounce lighting.
2. `atmospheric_field` — parametric GPU weather/particle system (`rain`, `snow`, `embers`, `bubbles`, `starfield`, `ash`, `dust`, with `velocity`, `density`, `turbulence`, `color_rgb`).
3. `surface_projection` — light/caustic/foliage/shockwave gobo projected onto `screen_wall`, `nearest_floor`, or `ceiling`.
4. `portal_world` — `.spz` 3D Gaussian Splat stencil portal window + `step_inside_scale` & `passthrough_opacity`.
5. `breakout_entity` / `entity_spawn` — `.glb`/`.usdz` hero prop with room-relative keyframes + optional `viewer_palm_open` interaction.
6. `environment_transition` / `room_shader` / `haptic` — full-room passthrough blends & tactile pulses.

## Validation
Run `python3 tools/xrm_validate.py movie.xrm` to verify `ZIP_STORED` alignment, binary headers, sorted `.afp` hashes, and event restraint budgets.
