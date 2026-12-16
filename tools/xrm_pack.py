#!/usr/bin/env python3
"""
xrm_pack.py — Open Spatial Cinema Format (.xrm) v1.0 Pack Compiler

Ingests any video file (via FFmpeg/FFprobe) and compiles an uncompressed
ZIP_STORED .xrm sidecar containing:
  - manifest.json        (metadata, recommended refresh rates, chunk index)
  - tracks/lighting.lgt  (26-zone clockwise border RGB + avg luma + bass energy)
  - tracks/haptics.json  (auto-detected sub-bass tactile peaks)
  - sync/audio.afp       (constellation audio-fingerprint index via xrm-afp-index)
  - chunks/chunk_*.json  (time-sliced 3D spatial events & room-anchor cues)

Zero third-party Python dependencies (pure stdlib + ffmpeg + xrm-afp-index).
"""

import argparse
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path


def run(cmd: list[str], capture: bool = False) -> bytes:
    proc = subprocess.run(
        cmd,
        stdout=subprocess.PIPE if capture else subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        check=False,
    )
    if proc.returncode != 0:
        raise RuntimeError(
            f"Command failed ({proc.returncode}): {' '.join(cmd)}\n"
            f"{proc.stderr.decode('utf-8', errors='replace')}"
        )
    return proc.stdout if capture else b""


def generate_demo_video(out_mp4: Path) -> None:
    """Generate a 15s 24fps vibrant color-changing test movie with distinct polyphonic audio."""
    # 3 distinct visual & acoustic chapters (0-5s: red/orange pulse, 5-10s: deep cyan underwater, 10-15s: violet/gold burst)
    vf = (
        "geq="
        "r='if(lt(T,5),240,if(lt(T,10),20,210))':"
        "g='if(lt(T,5),70,if(lt(T,10),190,45))':"
        "b='if(lt(T,5),20,if(lt(T,10),245,235))'"
    )
    # Time-varying chirps, melodies, and percussive beats so every timestamp has a unique acoustic signature
    af = (
        "aevalsrc="
        "'0.25*sin(2*PI*(220+180*t)*t)"
        "+0.20*sin(2*PI*(440+95*sin(2.3*t))*t)"
        "+0.18*sin(2*PI*(880+310*cos(1.7*t))*t)"
        "+0.15*sin(2*PI*(1420+420*sin(3.1*t))*t)"
        "+0.22*sin(2*PI*75*t)*(0.5+0.5*sin(2*PI*2*t))':s=48000:d=15"
    )
    run([
        "ffmpeg", "-y",
        "-f", "lavfi", "-i", "color=c=black:s=640x360:r=24:d=15",
        "-f", "lavfi", "-i", af,
        "-vf", vf,
        "-c:v", "libx264", "-pix_fmt", "yuv420p", "-r", "24",
        "-c:a", "aac", "-b:a", "192k",
        str(out_mp4),
    ])


def has_audio_stream(video_path: Path) -> bool:
    raw = run([
        "ffprobe", "-v", "error",
        "-select_streams", "a:0",
        "-show_entries", "stream=codec_type",
        "-of", "json",
        str(video_path),
    ], capture=True)
    info = json.loads(raw.decode("utf-8"))
    return len(info.get("streams", [])) > 0


def probe_video(video_path: Path) -> tuple[float, int]:
    raw = run([
        "ffprobe", "-v", "error",
        "-select_streams", "v:0",
        "-show_entries", "stream=r_frame_rate,duration",
        "-show_entries", "format=duration",
        "-of", "json",
        str(video_path),
    ], capture=True)
    info = json.loads(raw.decode("utf-8"))
    stream = info["streams"][0]
    num, den = stream["r_frame_rate"].split("/")
    fps = float(num) / max(1.0, float(den))
    dur_s = float(info.get("format", {}).get("duration") or stream.get("duration") or 0.0)
    return fps, int(round(dur_s * 1000.0))


def recommend_hz(fps: float) -> dict[str, int]:
    if abs(fps - 24.0) < 0.5 or abs(fps - 23.976) < 0.5:
        return {"visionos": 96, "quest": 72, "androidxr": 72, "pico": 72}
    if abs(fps - 30.0) < 0.5 or abs(fps - 29.97) < 0.5:
        return {"visionos": 90, "quest": 90, "androidxr": 90, "pico": 90}
    return {"visionos": 120, "quest": 120, "androidxr": 90, "pico": 120}


def extract_lighting_and_haptics(
    video_path: Path,
    fps: float,
    work_dir: Path,
) -> tuple[Path, list[dict]]:
    """
    Sample 8x5 border RGB grid (26 perimeter zones clockwise: 8 top, 5 right, 8 bottom, 5 left)
    plus low-pass 20-150Hz bass energy per video frame.
    """
    w, h = 8, 5
    rgb_path = work_dir / "frames_8x5.rgb24"
    run([
        "ffmpeg", "-y", "-i", str(video_path),
        "-vf", f"scale={w}:{h}:flags=area",
        "-pix_fmt", "rgb24", "-f", "rawvideo",
        str(rgb_path),
    ])

    # Extract low-passed bass envelope (20-150Hz) at 4000Hz f32le for fast energy computation
    bass_samples: tuple[float, ...] = ()
    if has_audio_stream(video_path):
        bass_pcm_path = work_dir / "bass_4khz.f32"
        run([
            "ffmpeg", "-y", "-i", str(video_path),
            "-vn", "-af", "lowpass=f=150,highpass=f=20",
            "-ac", "1", "-ar", "4000", "-f", "f32le",
            str(bass_pcm_path),
        ])
        bass_raw = bass_pcm_path.read_bytes()
        bass_samples = struct.unpack(f"<{len(bass_raw) // 4}f", bass_raw)

    rgb_bytes = rgb_path.read_bytes()
    frame_bytes = w * h * 3
    frame_count = len(rgb_bytes) // frame_bytes
    if frame_count == 0:
        raise RuntimeError("No video frames extracted")

    samples_per_frame = 4000.0 / fps

    # Precompute clockwise perimeter pixel coordinates: top (8), right (5), bottom (8), left (5)
    coords = (
        [(x, 0) for x in range(w)] +
        [(w - 1, y) for y in range(h)] +
        [(x, h - 1) for x in range(w - 1, -1, -1)] +
        [(0, y) for y in range(h - 1, -1, -1)]
    )

    lgt_path = work_dir / "lighting.lgt"
    header = struct.pack(
        "<4sHHfIBBBBI",
        b"XRML", 1, 0, float(fps), frame_count,
        8, 8, 5, 5, 0,
    )

    payload = bytearray(header)
    haptic_events: list[dict] = []
    last_haptic_ms = -1000

    for f in range(frame_count):
        base = f * frame_bytes
        luma_sum = 0
        for (cx, cy) in coords:
            idx = base + (cy * w + cx) * 3
            r, g, b = rgb_bytes[idx], rgb_bytes[idx + 1], rgb_bytes[idx + 2]
            payload.extend((r, g, b))
            luma_sum += int(0.299 * r + 0.587 * g + 0.114 * b)
        avg_luma = min(255, luma_sum // len(coords))

        s0 = int(f * samples_per_frame)
        s1 = min(len(bass_samples), max(s0 + 1, int((f + 1) * samples_per_frame)))
        if s0 < len(bass_samples):
            rms = math.sqrt(sum(v * v for v in bass_samples[s0:s1]) / max(1, s1 - s0))
            bass_u8 = min(255, int(rms * 420.0))
        else:
            bass_u8 = 0

        payload.append(avg_luma)
        payload.append(bass_u8)

        t_ms = int(round((f / fps) * 1000.0))
        if bass_u8 >= 170 and (t_ms - last_haptic_ms) >= 600:
            haptic_events.append({
                "t_ms": t_ms,
                "duration_ms": 180,
                "intensity": round(bass_u8 / 255.0, 3),
                "source": "auto_bass",
            })
            last_haptic_ms = t_ms

    lgt_path.write_bytes(bytes(payload))
    return lgt_path, haptic_events


def build_default_chunks(duration_ms: int) -> list[tuple[dict, dict]]:
    """Create starter Tier 2/3 spatial cinema events scaled to the video duration."""
    chunk_meta = {
        "id": "chunk_0000",
        "start_ms": 0,
        "end_ms": duration_ms,
        "uri": "chunks/chunk_0000.json",
    }
    t_crack_start = min(2000, duration_ms // 5)
    t_crack_end   = min(4800, duration_ms // 2)
    t_critter_start = min(5000, duration_ms // 3)
    t_critter_end   = min(10000, (duration_ms * 2) // 3)
    t_env_start = min(10000, (duration_ms * 2) // 3)
    t_env_end   = duration_ms

    chunk_body = {
        "chunk_id": "chunk_0000",
        "preload_assets": [],
        "events": [
            {
                "id": "evt_wall_shockwave",
                "type": "surface_projection",
                "anchor": "screen_wall",
                "start_ms": t_crack_start,
                "end_ms": t_crack_end,
                "params": {
                    "effect": "radial_fracture_ripple",
                    "origin_screen_uv": [0.15, -0.05],
                    "color_rgb": [245, 118, 52],
                    "intensity": 0.85,
                    "passthrough_opacity": 0.65,
                },
            },
            {
                "id": "evt_ember_field",
                "type": "atmospheric_field",
                "anchor": "room_bounds",
                "start_ms": t_crack_start,
                "end_ms": t_critter_end,
                "params": {
                    "sprite_kind": "embers",
                    "color_rgb": [255, 148, 68],
                    "velocity": [0.12, 0.35, 0.08],
                    "density": 0.65,
                    "turbulence": 0.4,
                    "intensity": 0.8,
                },
            },
            {
                "id": "evt_hero_breakout",
                "type": "entity_spawn",
                "asset_id": "hero_prop",
                "anchor": "screen_frame",
                "start_ms": t_critter_start,
                "end_ms": t_critter_end,
                "keyframes": [
                    {"t_ms": t_critter_start, "pos": [0.0, 0.0, 0.0], "scale": 0.25},
                    {"t_ms": (t_critter_start + t_critter_end) // 2, "pos": [0.1, -0.05, 1.1], "scale": 1.0},
                    {"t_ms": t_critter_end, "pos": [0.0, 0.0, 0.0], "scale": 0.2},
                ],
                "interaction": {
                    "trigger": "viewer_palm_open",
                    "max_distance_m": 0.8,
                },
            },
            {
                "id": "evt_portal_cosmos",
                "type": "portal_world",
                "anchor": "screen_wall",
                "start_ms": t_env_start,
                "end_ms": t_env_end,
                "params": {
                    "preset": "orbital_cosmos",
                    "spz_uri": "assets/worlds/orbital_cosmos.spz",
                    "color_rgb": [88, 175, 255],
                    "step_inside_scale": 4.2,
                    "intensity": 0.9,
                    "passthrough_opacity": 0.2,
                },
            },
        ],
    }
    return [(chunk_meta, chunk_body)]


def compile_xrm(
    video_path: Path,
    out_xrm: Path,
    afp_indexer: Path,
    pack_id: str,
    title: str,
    export_pcm: Path | None = None,
) -> None:
    fps, duration_ms = probe_video(video_path)
    print(f"[xrm_pack] Probed {video_path.name}: {fps:.3f} fps, {duration_ms} ms")

    with tempfile.TemporaryDirectory(prefix="xrm_build_") as tmp:
        work = Path(tmp)

        # 1. Extract 16kHz mono float32 PCM & build binary audio.afp via native libxrmcore CLI (if audio exists)
        has_audio = has_audio_stream(video_path)
        afp_path: Path | None = None
        if has_audio:
            pcm_path = work / "audio_16khz.f32"
            run([
                "ffmpeg", "-y", "-i", str(video_path),
                "-vn", "-ac", "1", "-ar", "16000", "-f", "f32le",
                str(pcm_path),
            ])
            if export_pcm is not None:
                export_pcm.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(pcm_path, export_pcm)

            afp_path = work / "audio.afp"
            afp_out = run([str(afp_indexer), str(pcm_path), str(duration_ms), str(afp_path)], capture=True)
            print(f"[xrm_pack] {afp_out.decode('utf-8').strip()}")
        else:
            print("[xrm_pack] Source video has no audio stream; omitting sync/audio.afp")

        # 2. Extract binary lighting.lgt & auto-bass haptics.json
        lgt_path, haptics = extract_lighting_and_haptics(video_path, fps, work)
        print(f"[xrm_pack] Extracted lighting.lgt ({lgt_path.stat().st_size} bytes), {len(haptics)} haptic cues")

        # 3. Build chunks & manifest
        chunks = build_default_chunks(duration_ms)
        media_block: dict = {
            "duration_ms": duration_ms,
            "nominal_fps": round(fps, 3),
            "recommended_refresh_hz": recommend_hz(fps),
        }
        if afp_path is not None:
            media_block["audio_fingerprint"] = "sync/audio.afp"

        manifest = {
            "format": "xrm",
            "version": "1.1.0",
            "id": pack_id,
            "title": title,
            "media": media_block,
            "modes_supported": ["real_tv_mr", "virtual_screen_mr", "full_immersive_vr"],
            "global_tracks": {
                "lighting": {
                    "uri": "tracks/lighting.lgt",
                    "fps": round(fps, 3),
                    "perimeter_zones": {"top": 8, "bottom": 8, "left": 5, "right": 5},
                },
                "haptics": {"uri": "tracks/haptics.json"},
            },
            "chunks": [c[0] for c in chunks],
        }

        # 4. Write uncompressed ZIP_STORED .xrm archive for zero-copy streaming
        out_xrm.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(out_xrm, mode="w", compression=zipfile.ZIP_STORED) as zf:
            zf.writestr("manifest.json", json.dumps(manifest, indent=2).encode("utf-8"))
            if afp_path is not None:
                zf.write(afp_path, "sync/audio.afp")
            zf.write(lgt_path, "tracks/lighting.lgt")
            zf.writestr("tracks/haptics.json", json.dumps({"events": haptics}, indent=2).encode("utf-8"))
            for meta, body in chunks:
                zf.writestr(meta["uri"], json.dumps(body, indent=2).encode("utf-8"))

        print(f"[xrm_pack] Packed uncompressed .xrm archive -> {out_xrm} ({out_xrm.stat().st_size} bytes)")


def main() -> int:
    parser = argparse.ArgumentParser(description="Compile any video into an Open Spatial Cinema (.xrm) pack")
    parser.add_argument("--input", type=Path, help="Path to source MP4/MKV/MOV video")
    parser.add_argument("--generate-demo", type=Path, help="Generate a 15s 24fps demo video at this path first")
    parser.add_argument("--output", type=Path, required=True, help="Output .xrm archive path")
    parser.add_argument("--afp-indexer", type=Path, default=Path("build/xrm-afp-index"), help="Path to xrm-afp-index binary")
    parser.add_argument("--id", default="demo-spatial-pack-v1", help="Pack ID")
    parser.add_argument("--title", default="Spatial Cinema Demo", help="Pack Title")
    parser.add_argument("--export-pcm", type=Path, help="Optional: also save raw 16kHz f32 PCM for sync testing")
    args = parser.parse_args()

    if not args.afp_indexer.exists():
        print(f"Error: xrm-afp-index not found at {args.afp_indexer}. Build with CMake first.", file=sys.stderr)
        return 1

    video = args.input
    if args.generate_demo:
        args.generate_demo.parent.mkdir(parents=True, exist_ok=True)
        print(f"[xrm_pack] Generating 15s 24fps demo movie -> {args.generate_demo}")
        generate_demo_video(args.generate_demo)
        video = args.generate_demo

    if not video or not video.exists():
        print("Error: provide --input <video> or --generate-demo <out.mp4>", file=sys.stderr)
        return 1

    compile_xrm(video, args.output, args.afp_indexer, args.id, args.title, args.export_pcm)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
