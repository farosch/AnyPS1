#!/usr/bin/env python3

import argparse
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path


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


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Verify relinked native output against a real CD audio sector")
    parser.add_argument("--relinker", type=Path, required=True)
    parser.add_argument("--fixture", type=Path, required=True)
    parser.add_argument("--disc", type=Path, required=True)
    parser.add_argument("--timeout", type=int, default=20)
    args = parser.parse_args()
    if not args.disc.is_file():
        print(f"real disc image missing: {args.disc}")
        return 0
    target = "windows" if args.relinker.suffix.casefold() == ".exe" else "linux"
    runtime_root = args.relinker.resolve().parent.parent
    with tempfile.TemporaryDirectory(
            prefix="anyps1-audio-", dir=runtime_root) as directory:
        root = Path(directory)
        executable = root / "SCUS_941.63"
        shutil.copyfile(args.fixture, executable)
        raw_track = root / "xa-sector.bin"
        with args.disc.open("rb") as source:
            xa_sector = b""
            while True:
                xa_sector = source.read(2352)
                if not xa_sector:
                    raise RuntimeError(
                        "real disc has no MODE2 XA audio sector")
                if xa_sector[15] == 2 and xa_sector[18] & 4:
                    break
        if len(xa_sector) != 2352:
            raise RuntimeError("real disc XA sector read was truncated")
        raw_track.write_bytes(bytes(2352) + xa_sector)
        (root / "SYSTEM.CNF").write_text(
            "BOOT=cdrom:\\SCUS_941.63;1\n", encoding="utf-8")
        relink = subprocess.run(
            [str(args.relinker), "--target", target, str(root)],
            cwd=root,
            capture_output=True,
            text=True,
            timeout=args.timeout,
            check=False)
        if relink.returncode != 0:
            raise RuntimeError(relink.stderr or relink.stdout)
        binary = root / ("game.exe" if target == "windows" else "game.elf")
        environment = os.environ.copy()
        environment.update({
            "ANYPS1_CD_RAW_TRACK": str(raw_track),
            "ANYPS1_FORCE_CD_AUDIO": "1",
            "ANYPS1_TEST_HEADLESS": "1",
            "ANYPS1_TRACE_VIEWPORT": "1",
            "SDL_VIDEO_DRIVER": "dummy",
            "SDL_AUDIO_DRIVER": "dummy",
        })
        run = subprocess.run(
            [str(binary)],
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
        expected_left, expected_right, expected_peak, expected_checksum = (
            decode_reference_xa(xa_sector))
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
            raise RuntimeError(
                f"relinked XA checksum mismatch: "
                f"0x{int(checksums[-1], 16):x} != 0x{expected_checksum:x} "
                f"samples={expected_left[0]:#06x}/{expected_right[0]:#06x}/"
                f"{expected_left[-1]:#06x}: " + trace[-1000:])
        print(
            f"frames=0x{int(frames[-1], 16):x} "
            f"peak=0x{int(peaks[-1], 16):x} "
            f"checksum=0x{int(checksums[-1], 16):x}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
