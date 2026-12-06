#!/usr/bin/env python3

import argparse
import json
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path


SECTOR_SIZE = 2352


def clamp16(value: int) -> int:
    return max(-32768, min(32767, value))


def fnv1a32(data: bytes) -> int:
    value = 0x811C9DC5
    for byte in data:
        value ^= byte
        value = (value * 0x01000193) & 0xFFFFFFFF
    return value


def trunc_div(value: int, divisor: int) -> int:
    return abs(value) // divisor * (1 if value >= 0 else -1)


def decode_reference_xa(
        sector: bytes) -> tuple[list[int], list[int], int, int]:
    stereo = bool(sector[19] & 1)
    sample_rate = 18900 if sector[19] & 4 else 37800
    channel = sector[17] & 3
    left: list[int] = []
    right: list[int] = []
    old = [0, 0]
    older = [0, 0]
    f0 = [0, 60, 115, 98]
    f1 = [0, 0, -52, -55]
    for group in range(18):
        block = sector[24 + group * 128:24 + (group + 1) * 128]
        for sample in range(0, 28, 2 if sample_rate == 18900 else 1):
            mono = 0
            for output_channel in range(2 if stereo else 1):
                unit = block[(channel * 2 + output_channel) * 16:
                             (channel * 2 + output_channel + 1) * 16]
                shift = unit[0] & 15
                filter_index = (unit[0] >> 4) & 3
                packed = unit[2 + (sample >> 1)]
                nibble = (packed >> 4 if sample & 1 else packed) & 15
                if nibble & 8:
                    nibble -= 16
                value = (
                    (nibble << (12 + shift)) +
                    old[output_channel] * f0[filter_index] +
                    older[output_channel] * f1[filter_index]
                ) >> 6
                decoded = clamp16(value)
                older[output_channel] = old[output_channel]
                old[output_channel] = decoded
                if output_channel == 0:
                    mono = decoded
                elif stereo:
                    right.append(decoded)
            left.append(mono)
            if not stereo:
                right.append(mono)
    target_frames = (len(left) * 44100 + sample_rate // 2) // sample_rate
    resampled_left = []
    resampled_right = []
    for target in range(target_frames):
        position = target * sample_rate
        base = position // 44100
        following = min(base + 1, len(left) - 1)
        fraction = position % 44100
        for source, destination in (
                (left, resampled_left), (right, resampled_right)):
            numerator = (
                source[base] * (44100 - fraction) +
                source[following] * fraction
            )
            value = trunc_div(numerator, 44100)
            destination.append(clamp16(value // 4))
    interleaved = bytearray()
    peak = 0
    for left_sample, right_sample in zip(
            resampled_left, resampled_right):
        peak = max(peak, abs(left_sample), abs(right_sample))
        interleaved += int(left_sample).to_bytes(
            2, "little", signed=True)
        interleaved += int(right_sample).to_bytes(
            2, "little", signed=True)
    return resampled_left, resampled_right, peak, fnv1a32(bytes(interleaved))


def cue_tracks(cue: Path) -> list[dict]:
    tracks = []
    current_file = None
    for raw_line in cue.read_text(
            encoding="utf-8", errors="replace").splitlines():
        line = raw_line.strip()
        if line.upper().startswith("FILE "):
            match = re.match(r'FILE\s+"([^"]+)"\s+\S+', line, re.IGNORECASE)
            if match is None:
                continue
            current_file = cue.parent / match.group(1)
        elif current_file is not None and line.upper().startswith("TRACK "):
            match = re.match(
                r"TRACK\s+(\d+)\s+(\S+)", line, re.IGNORECASE)
            if match is not None:
                tracks.append({
                    "mode": match.group(2).upper(),
                    "file": current_file,
                    "index1": 0,
                })
        elif tracks and line.upper().startswith("INDEX 01"):
            match = re.search(
                r"(\d+):(\d+):(\d+)$", line)
            if match is not None:
                tracks[-1]["index1"] = (
                    int(match.group(1)) * 60 * 75 +
                    int(match.group(2)) * 75 +
                    int(match.group(3)))
    return tracks


def find_audio_sectors(cue: Path) -> list[tuple[bytes, str]]:
    tracks = cue_tracks(cue)
    found = []
    for track in tracks:
        if track["mode"] not in ("MODE1/2352", "MODE2/2352"):
            continue
        with track["file"].open("rb") as stream:
            while True:
                sector = stream.read(SECTOR_SIZE)
                if len(sector) != SECTOR_SIZE:
                    break
                if sector[15] == 2 and sector[18] & 4:
                    if decode_reference_xa(sector)[2] != 0:
                        found.append((sector, "xa"))
                        break
        if found:
            break
    for track in tracks:
        if track["mode"] != "AUDIO":
            continue
        with track["file"].open("rb") as stream:
            stream.seek(track["index1"] * SECTOR_SIZE)
            while True:
                sector = stream.read(SECTOR_SIZE)
                if len(sector) != SECTOR_SIZE:
                    break
                if decode_reference_cdda(sector)[2] != 0:
                    found.append((sector, "cdda"))
                    break
        if found and found[-1][1] == "cdda":
            break
    if not found:
        raise RuntimeError(f"{cue} contains no XA or CD-DA audio sector")
    return found


def decode_reference_cdda(sector: bytes) -> tuple[list[int], list[int], int, int]:
    payload = sector[:2340]
    left = []
    right = []
    for index in range(0, len(payload), 4):
        left.append(int.from_bytes(
            payload[index:index + 2], "little", signed=True) // 4)
        right.append(int.from_bytes(
            payload[index + 2:index + 4], "little", signed=True) // 4)
    interleaved = bytearray()
    peak = 0
    for left_sample, right_sample in zip(left, right):
        peak = max(peak, abs(left_sample), abs(right_sample))
        interleaved += int(left_sample).to_bytes(
            2, "little", signed=True)
        interleaved += int(right_sample).to_bytes(
            2, "little", signed=True)
    return left, right, peak, fnv1a32(bytes(interleaved))


def verify_sector(
        args,
        audio_sector: bytes,
        audio_kind: str) -> dict:
    target = "windows" if args.relinker.suffix.casefold() == ".exe" else "linux"
    temp_root = Path(
        os.environ.get(
            "ANYPS1_TEMP_ROOT",
            str(args.relinker.resolve().parent / "anyps1-tmp")))
    temp_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(
            prefix="audio-", dir=temp_root) as directory:
        root = Path(directory)
        executable = root / "SCUS_941.63"
        shutil.copyfile(args.fixture, executable)
        raw_track = root / "xa-sector.bin"
        raw_track.write_bytes(bytes(SECTOR_SIZE) + audio_sector)
        (root / "manifest.json").write_text(
            json.dumps({
                "format": "AnyPS1 extracted disc",
                "version": 2,
                "sectorCount": 2,
                "tracks": [{
                    "number": 1,
                    "mode": "MODE2/2352",
                    "start_lba": 0,
                }],
                "extents": [{
                    "startLba": 0,
                    "sectorCount": 2,
                    "kind": "raw",
                    "source": "xa-sector.bin",
                    "sourceOffset": 0,
                    "payloadOffset": 0,
                    "payloadSize": 2352,
                    "overheadStride": 0,
                }],
            }),
            encoding="utf-8",
        )
        (root / "SYSTEM.CNF").write_text(
            "BOOT=cdrom:\\SCUS_941.63;1\n", encoding="utf-8")
        relink = subprocess.run(
            [str(args.relinker), "--target", target, str(root)],
            cwd=args.relinker.resolve().parent,
            capture_output=True,
            text=True,
            timeout=args.timeout,
            check=False)
        if relink.returncode != 0:
            raise RuntimeError(relink.stderr or relink.stdout)
        binary = root / ("game.exe" if target == "windows" else "game.elf")
        environment = os.environ.copy()
        environment.update({
            "ANYPS1_FORCE_CD_AUDIO": "1",
            "ANYPS1_TEST_HEADLESS": "1",
            "SDL_VIDEO_DRIVER": "dummy",
            "SDL_AUDIO_DRIVER": "dummy",
        })
        run = subprocess.run(
            [str(binary), "--log-level", "trace"],
            cwd=root,
            capture_output=True,
            text=True,
            timeout=args.timeout,
            check=False,
            env=environment)
        trace = run.stdout + run.stderr
        frames = re.findall(
            r"runtime_audio_frames=0x([0-9a-fA-F]+)", trace)
        peaks = re.findall(
            r"runtime_audio_peak=0x([0-9a-fA-F]+)", trace)
        checksums = re.findall(
            r"runtime_audio_checksum=0x([0-9a-fA-F]+)", trace)
        if audio_kind == "xa":
            expected_left, expected_right, expected_peak, expected_checksum = (
                decode_reference_xa(audio_sector))
        else:
            expected_left, expected_right, expected_peak, expected_checksum = (
                decode_reference_cdda(audio_sector))
        if not frames or int(frames[-1], 16) == 0:
            raise RuntimeError(
                "relinked XA smoke emitted no audio frames: " + trace[-2000:])
        if not peaks or int(peaks[-1], 16) == 0:
            raise RuntimeError("relinked XA smoke emitted a zero audio peak")
        if not checksums or int(checksums[-1], 16) == 0x811C9DC5:
            raise RuntimeError("relinked XA smoke checksum did not advance")
        if int(peaks[-1], 16) != expected_peak:
            raise RuntimeError(
                f"relinked XA peak mismatch: "
                f"0x{int(peaks[-1], 16):x} != 0x{expected_peak:x}: " +
                trace[-1000:])
        if int(checksums[-1], 16) != expected_checksum:
            native_first = [
                int(value, 16)
                for value in re.findall(
                    r"runtime_audio_cdda_[0-3]=0x([0-9a-fA-F]+)", trace)
            ]
            raise RuntimeError(
                f"relinked XA checksum mismatch: "
                f"0x{int(checksums[-1], 16):x} != 0x{expected_checksum:x} "
                f"samples={expected_left[0]:#06x}/{expected_right[0]:#06x}/"
                f"{expected_left[-1]:#06x} native-first={native_first}: " +
                trace[-1200:])
        print(
            f"{audio_kind} frames=0x{int(frames[-1], 16):x} "
            f"peak=0x{int(peaks[-1], 16):x} "
            f"checksum=0x{int(checksums[-1], 16):x}")
        return {
            "kind": audio_kind,
            "frames": int(frames[-1], 16),
            "peak": int(peaks[-1], 16),
            "checksum": int(checksums[-1], 16),
        }


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Verify relinked native output against real CD audio sectors")
    parser.add_argument("--relinker", type=Path, required=True)
    parser.add_argument("--fixture", type=Path, required=True)
    parser.add_argument("--cue", type=Path, action="append", default=[])
    parser.add_argument("--disc", type=Path)
    parser.add_argument("--timeout", type=int, default=20)
    args = parser.parse_args()
    if args.cue:
        for cue in args.cue:
            if not cue.is_file():
                raise FileNotFoundError(cue)
            for sector, kind in find_audio_sectors(cue):
                print(f"{cue.stem} [{kind}]: ", end="", flush=True)
                verify_sector(args, sector, kind)
        return 0
    if args.disc is None or not args.disc.is_file():
        raise FileNotFoundError(args.disc)
    sector = b""
    with args.disc.open("rb") as stream:
        while True:
            candidate = stream.read(SECTOR_SIZE)
            if len(candidate) != SECTOR_SIZE:
                break
            if candidate[15] == 2 and candidate[18] & 4:
                sector = candidate
                break
    if len(sector) != SECTOR_SIZE:
        raise RuntimeError(f"{args.disc} contains no XA audio sector")
    verify_sector(args, sector, "xa")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
