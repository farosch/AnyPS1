#!/usr/bin/env python3

import argparse
import json
import subprocess
import re
import sys
import os
import tempfile
from pathlib import Path


MEDIA_COUNTERS = (
    "dma",
    "gpu",
    "gpu_vram",
    "gpu_polygons",
    "gpu_rectangles",
    "gpu_transfers",
    "gp1_commands",
    "gpu_dma_block_words",
    "gpu_dma_linked_nodes",
    "vram_nonzero",
    "cd",
    "spu",
    "irq_entries",
    "changed_frames",
    "audio_frames",
    "audio_peak",
    "audio_checksum",
    "audio_voices",
    "spu_key_on",
    "spu_key_off",
    "spu_dma_words",
    "spu_direct_words",
    "spu_key_voice",
    "spu_key_pitch",
    "spu_key_start",
    "spu_key_adsr_lo",
    "spu_key_adsr_hi",
    "spu_key_control",
)

TRACE_PATTERNS = {
    name: re.compile(rf"runtime_{re.escape(name)}=0x([0-9a-fA-F]+)")
    for name in MEDIA_COUNTERS
}


def parse_runtime_trace(trace: str) -> dict:
    counters = {}
    for name, pattern in TRACE_PATTERNS.items():
        matches = pattern.findall(trace)
        counters[name] = int(matches[-1], 16) if matches else None
    frame_matches = re.findall(r"runtime_frame=0x([0-9a-fA-F]+)", trace)
    viewport_checksum_matches = re.findall(
        r"runtime_viewport_checksum=0x([0-9a-fA-F]+)", trace)
    vram_checksum_matches = re.findall(
        r"runtime_vram_checksum=0x([0-9a-fA-F]+)", trace)
    instruction_matches = re.findall(
        r"(supported_reachable_words|unsupported_instructions)=0x([0-9a-fA-F]+)",
        trace)
    instruction_coverage = {
        name: int(value, 16)
        for name, value in instruction_matches
    }
    return {
        "counters": counters,
        "instructionCoverage": instruction_coverage,
        "frames": int(frame_matches[-1], 16) if frame_matches else None,
        "viewportChecksum": int(viewport_checksum_matches[-1], 16)
        if viewport_checksum_matches else None,
        "vramChecksum": int(vram_checksum_matches[-1], 16)
        if vram_checksum_matches else None,
    }


def inventory(binary: Path, fixture: Path, timeout: int) -> dict:
    target = "windows" if binary.name.casefold().endswith(".exe") else "linux"
    temp_root = Path(
        os.environ.get(
            "ANYPS1_TEMP_ROOT",
            str(binary.resolve().parent / "anyps1-tmp")))
    temp_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(
            prefix="runtime-", dir=temp_root) as temp:
        root = Path(temp)
        test_fixture = root / fixture.name
        test_fixture.write_bytes(fixture.read_bytes())
        (root / "SYSTEM.CNF").write_text(
            "BOOT=cdrom:\\SCUS_941.63;1\n",
            encoding="utf-8",
        )
        relink = subprocess.run(
            [str(binary), "--target", target, str(root)],
            cwd=str(root),
            capture_output=True,
            text=True,
            timeout=timeout,
            check=False,
        )
        artifact = root / ("game.exe" if target == "windows" else "game.elf")
        if relink.returncode != 0 or not artifact.is_file():
            trace = relink.stdout + relink.stderr
            return {
                "fixture": str(fixture),
                "exitCode": relink.returncode,
                "counters": {name: None for name in MEDIA_COUNTERS},
                "instructionCoverage": {},
                "frames": None,
                "viewportChecksum": None,
                "vramChecksum": None,
                "traceTimeout": False,
                "relinkTrace": trace,
            }
        environment = os.environ.copy()
        environment.update({
            "ANYPS1_TEST_HEADLESS": "1",
            "ANYPS1_TRACE_VIEWPORT": "1",
            "SDL_VIDEO_DRIVER": "dummy",
            "SDL_AUDIO_DRIVER": "dummy",
        })
        try:
            completed = subprocess.run(
                [str(artifact)],
                cwd=str(root),
                capture_output=True,
                text=True,
                timeout=timeout,
                check=False,
                env=environment,
            )
            exit_code = completed.returncode
            trace = completed.stdout + completed.stderr
            trace_timeout = False
        except subprocess.TimeoutExpired as timeout_error:
            trace = (timeout_error.stdout or "") + (timeout_error.stderr or "")
            exit_code = 124
            trace_timeout = True
    parsed = parse_runtime_trace(trace)
    return {
        "fixture": str(fixture),
        "exitCode": exit_code,
        "counters": parsed["counters"],
        "instructionCoverage": parsed["instructionCoverage"],
        "frames": parsed["frames"],
        "viewportChecksum": parsed["viewportChecksum"],
        "vramChecksum": parsed["vramChecksum"],
        "traceTimeout": trace_timeout,
    }


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Inventory native runtime media counters for a PS-X fixture"
    )
    parser.add_argument("--relinker", required=True, type=Path)
    parser.add_argument("--fixture", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--timeout", type=int, default=30)
    args = parser.parse_args()

    result = inventory(
        args.relinker.resolve(),
        args.fixture.resolve(),
        args.timeout,
    )
    observed = sum(value is not None for value in result["counters"].values())
    if observed == 0:
        if "relinkTrace" not in result:
            print("native runtime produced no media counter trace", file=sys.stderr)
            return 0
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
