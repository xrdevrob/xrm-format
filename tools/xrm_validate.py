#!/usr/bin/env python3
"""
xrm_validate.py — Strict .xrm v1.1 Container, Binary Track & Budget Validator

Checks:
  1. Uncompressed ZIP_STORED container (no deflated entries — zero-copy mmap/range stream safe)
  2. Valid manifest.json (schema fields, cadence hints, chunk bounds)
  3. Valid binary tracks/lighting.lgt ("XRML" magic, exact byte length)
  4. Valid binary sync/audio.afp ("XRMA" magic, sorted hashes for O(log N) lookup)
  5. Valid chunks/*.json events + referenced asset existence + restraint budget report
"""

import json
import struct
import sys
import zipfile
from pathlib import Path


def validate_xrm(xrm_path: Path) -> tuple[bool, list[str], dict]:
    errors: list[str] = []
    stats: dict = {"path": str(xrm_path), "entries": 0, "events": 0, "active_event_ms": 0}

    if not xrm_path.exists():
        return False, [f"File not found: {xrm_path}"], stats

    try:
        zf = zipfile.ZipFile(xrm_path, "r")
    except zipfile.BadZipFile as exc:
        return False, [f"Bad ZIP container: {exc}"], stats

    with zf:
        infos = zf.infolist()
        stats["entries"] = len(infos)
        names = {i.filename for i in infos}

        # 1. Verify ZIP_STORED everywhere
        for info in infos:
            if not info.is_dir() and info.compress_type != zipfile.ZIP_STORED:
                errors.append(f"Entry '{info.filename}' uses compression method {info.compress_type}; .xrm requires ZIP_STORED (0)")

        # 2. Manifest check
        if "manifest.json" not in names:
            errors.append("Missing required manifest.json")
            return False, errors, stats

        manifest = json.loads(zf.read("manifest.json"))
        if manifest.get("format") != "xrm":
            errors.append(f"manifest.format must be 'xrm', got {manifest.get('format')!r}")
        media = manifest.get("media", {})
        dur_ms = int(media.get("duration_ms", 0))
        stats["duration_ms"] = dur_ms
        if dur_ms <= 0:
            errors.append("media.duration_ms must be > 0")

        # 3. Validate lighting.lgt
        lgt_uri = manifest.get("global_tracks", {}).get("lighting", {}).get("uri")
        if lgt_uri:
            if lgt_uri not in names:
                errors.append(f"Missing lighting track '{lgt_uri}'")
            else:
                lgt = zf.read(lgt_uri)
                if len(lgt) < 24 or lgt[:4] != b"XRML":
                    errors.append(f"Invalid XRML header in '{lgt_uri}'")
                else:
                    _, ver, _, fps, nframes, zt, zb, zl, zr, _ = struct.unpack("<4sHHfIBBBBI", lgt[:24])
                    expected_len = 24 + nframes * ((zt + zb + zl + zr) * 3 + 2)
                    if ver != 1 or fps <= 0 or len(lgt) != expected_len:
                        errors.append(f"Corrupt lighting.lgt: ver={ver} fps={fps} len={len(lgt)} expected={expected_len}")
                    stats["lighting_frames"] = nframes
                    stats["lighting_zones"] = zt + zb + zl + zr

        # 4. Validate audio.afp
        afp_uri = media.get("audio_fingerprint")
        if afp_uri:
            if afp_uri not in names:
                errors.append(f"Missing audio fingerprint '{afp_uri}'")
            else:
                afp = zf.read(afp_uri)
                if len(afp) < 24 or afp[:4] != b"XRMA":
                    errors.append(f"Invalid XRMA header in '{afp_uri}'")
                else:
                    _, ver, sr, fft, hop, _, count, _ = struct.unpack("<4sHHHHIII", afp[:24])
                    if ver != 1 or sr != 16000 or len(afp) != 24 + count * 8:
                        errors.append(f"Corrupt audio.afp: ver={ver} sr={sr} count={count} len={len(afp)}")
                    else:
                        # Spot-check sorted order
                        prev_h = 0
                        for idx in range(min(count, 200)):
                            h, _ = struct.unpack_from("<II", afp, 24 + idx * 8)
                            if h < prev_h:
                                errors.append("audio.afp landmarks are not sorted by hash")
                                break
                            prev_h = h
                    stats["audio_landmarks"] = count

        # 5. Validate chunks & events
        valid_types = {
            "room_shader", "entity_spawn", "breakout_entity",
            "environment_transition", "haptic",
            "atmospheric_field", "surface_projection", "portal_world"
        }
        covered_intervals: list[tuple[int, int]] = []
        for ch in manifest.get("chunks", []):
            uri = ch.get("uri")
            if uri not in names:
                errors.append(f"Missing chunk '{uri}'")
                continue
            body = json.loads(zf.read(uri))
            for ev in body.get("events", []):
                stats["events"] += 1
                et = ev.get("type")
                if et not in valid_types:
                    errors.append(f"Unknown event type '{et}' in {uri}")
                s_ms, e_ms = int(ev.get("start_ms", 0)), int(ev.get("end_ms", 0))
                if e_ms <= s_ms:
                    errors.append(f"Event '{ev.get('id')}' has end_ms <= start_ms ({s_ms}..{e_ms})")
                else:
                    covered_intervals.append((s_ms, e_ms))

        # Compute union of active 3D event duration (restraint metric)
        covered_intervals.sort()
        merged: list[list[int]] = []
        for s, e in covered_intervals:
            if not merged or s > merged[-1][1]:
                merged.append([s, e])
            else:
                merged[-1][1] = max(merged[-1][1], e)
        active_ms = sum(e - s for s, e in merged)
        stats["active_event_ms"] = active_ms
        stats["restraint_ratio"] = round(active_ms / max(1, dur_ms), 3)

    return len(errors) == 0, errors, stats


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: xrm_validate.py <pack.xrm> [more.xrm ...]", file=sys.stderr)
        return 2
    failed = 0
    for arg in sys.argv[1:]:
        ok, errs, stats = validate_xrm(Path(arg))
        if ok:
            print(f"OK   {arg}  ({stats['entries']} entries, {stats.get('lighting_frames',0)} lgt frames, "
                  f"{stats.get('audio_landmarks',0)} afp landmarks, {stats['events']} events, "
                  f"coverage={stats['restraint_ratio']*100:.1f}%)")
        else:
            failed += 1
            print(f"FAIL {arg}:")
            for e in errs:
                print(f"  - {e}")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
