#!/usr/bin/env python3

import argparse
import hashlib
import json
import re
from pathlib import Path


SECTOR_SIZE = 2352


def fnv1a32(data: bytes) -> int:
    value = 0x811C9DC5
    for byte in data:
        value ^= byte
        value = (value * 0x01000193) & 0xFFFFFFFF
    return value


def classify_sector(sector: bytes) -> str:
    if len(sector) != SECTOR_SIZE:
        return "invalid"
    if sector[:12] == bytes([0x00, 0xFF, 0xFF, 0xFF,
                             0xFF, 0xFF, 0xFF, 0xFF,
                             0xFF, 0xFF, 0xFF, 0x00]):
        mode = sector[15]
        if mode == 2 and sector[18] & 4:
            return "xa"
        if mode == 1:
            return "unknown"
    if all(byte == 0 for byte in sector[:16]):
        return "cdda"
    return "unknown"


def pcm_peak_and_checksum(sector: bytes, offset: int, length: int):
    payload = sector[offset:offset + length]
    peak = 0
    for index in range(0, len(payload) - 1, 2):
        sample = int.from_bytes(payload[index:index + 2], "little",
                                signed=True)
        peak = max(peak, abs(sample))
    return peak, fnv1a32(payload)


def parse_cue_tracks(cue: Path) -> list[dict]:
    tracks = []
    current_file = None
    for raw_line in cue.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw_line.strip()
        file_match = re.match(r'FILE\s+"([^"]+)"\s+(\S+)', line)
        if file_match:
            current_file = file_match.group(1)
            continue
        track_match = re.match(r'TRACK\s+(\d+)\s+(\S+)', line)
        if track_match and current_file:
            tracks.append({
                "number": int(track_match.group(1)),
                "mode": track_match.group(2).upper(),
                "file": current_file,
                "start_lba": 0,
            })
            continue
        index_match = re.match(
            r'INDEX\s+(\d+)\s+(\d{2}):(\d{2}):(\d{2})', line)
        if index_match and tracks:
            minutes = int(index_match.group(2))
            seconds = int(index_match.group(3))
            frames = int(index_match.group(4))
            lba = minutes * 60 * 75 + seconds * 75 + frames
            if index_match.group(1) == "1":
                tracks[-1]["start_lba"] = lba
    return tracks


def inventory_image(image: Path) -> dict:
    if not image.is_file():
        raise FileNotFoundError(image)
    size = image.stat().st_size
    frames = 0
    peak = 0
    sector_count = 0
    kinds = {"cdda": 0, "xa": 0, "unknown": 0, "invalid": 0}
    checksum = fnv1a32(b"")
    cue = image.with_suffix(".cue")
    tracks = parse_cue_tracks(cue) if cue.is_file() else []
    audio_tracks = [
        track for track in tracks
        if track["mode"].upper() == "AUDIO"
    ]
    with image.open("rb") as stream:
        while True:
            sector = stream.read(SECTOR_SIZE)
            if not sector:
                break
            sector_count += 1
            lba = sector_count - 1
            kind = classify_sector(sector)
            in_audio_track = False
            for index, track in enumerate(tracks):
                start_lba = track["start_lba"]
                end_lba = (
                    tracks[index + 1]["start_lba"]
                    if index + 1 < len(tracks)
                    else sector_count
                )
                if track["mode"].upper() == "AUDIO" and start_lba <= lba < end_lba:
                    in_audio_track = True
                    break
            if in_audio_track:
                kind = "cdda"
            kinds[kind] += 1
            if kind == "cdda":
                sector_peak, sector_checksum = pcm_peak_and_checksum(
                    sector, 0, len(sector))
                frames += len(sector) // 4
                peak = max(peak, sector_peak)
                checksum ^= sector_checksum
            elif kind == "xa":
                sector_peak, sector_checksum = pcm_peak_and_checksum(
                    sector, 24, min(2328, len(sector) - 24))
                frames += max(0, (len(sector) - 24) // 128)
                peak = max(peak, sector_peak)
                checksum ^= sector_checksum
            else:
                checksum ^= fnv1a32(sector)

    sha256 = hashlib.sha256()
    with image.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            sha256.update(chunk)

    return {
        "image": str(image),
        "bytes": size,
        "sectorCount": sector_count,
        "audioFrames": frames,
        "peak": peak,
        "fnv1a32": checksum,
        "sha256": sha256.hexdigest(),
        "sectors": kinds,
        "tracks": tracks,
    }


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Inventory real-disc CD-DA/XA audio timing and checksums")
    parser.add_argument("--reference-root", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    images = sorted(set(
        list(args.reference_root.rglob("*.bin")) +
        list(args.reference_root.rglob("*.BIN"))
    ))
    report = {
        "images": []
    }
    for image in images:
        item = inventory_image(image)
        cue = image.with_suffix(".cue")
        item["tracks"] = parse_cue_tracks(cue) if cue.is_file() else []
        report["images"].append(item)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n",
                           encoding="utf-8")
    print(json.dumps(report, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
