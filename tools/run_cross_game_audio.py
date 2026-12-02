#!/usr/bin/env python3

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import hashlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from extract_psx_game import extract_game
from inventory_native_runtime import parse_runtime_trace


def run_process(
        command: list[str],
        cwd: Path,
        timeout: int,
        environment: dict[str, str] | None = None) -> tuple[int, str, bool]:
    try:
        for attempt in range(3):
            try:
                completed = subprocess.run(
                    command,
                    cwd=cwd,
                    env=environment,
                    capture_output=True,
                    text=True,
                    timeout=timeout,
                    check=False)
                return (
                    completed.returncode,
                    completed.stdout + completed.stderr,
                    False,
                )
            except PermissionError:
                if attempt == 2:
                    raise
                time.sleep(0.25 * (attempt + 1))
    except subprocess.TimeoutExpired as error:
        stdout = error.stdout or ""
        stderr = error.stderr or ""
        if isinstance(stdout, bytes):
            stdout = stdout.decode("utf-8", errors="replace")
        if isinstance(stderr, bytes):
            stderr = stderr.decode("utf-8", errors="replace")
        return 124, stdout + stderr, True


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Freshly extract, relink, and sample all reference CUEs")
    parser.add_argument("--relinker", type=Path, required=True)
    parser.add_argument("--reference-root", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--seconds", type=int, default=15)
    parser.add_argument(
        "--limit",
        type=int,
        default=0,
        help="maximum CUEs to sample; 0 means all")
    parser.add_argument(
        "--cue-filter",
        default="",
        help="case-insensitive substring selecting CUE paths")
    parser.add_argument(
        "--require-gameplay-frames",
        action="store_true",
        help="fail unless at least one reference produces changed nonempty GPU scanout")
    args = parser.parse_args()

    target = "windows" if args.relinker.suffix.casefold() == ".exe" else "linux"
    results = []
    cues = sorted({
        cue.resolve()
        for cue in (
            list(args.reference_root.rglob("*.cue")) +
            list(args.reference_root.rglob("*.CUE")))
    })
    if args.cue_filter:
        needle = args.cue_filter.casefold()
        cues = [cue for cue in cues if needle in str(cue).casefold()]
    if args.limit > 0:
        cues = cues[:args.limit]
    temp_root = Path(
        os.environ.get(
            "ANYPS1_TEMP_ROOT",
            str(args.relinker.resolve().parent / "anyps1-tmp")))
    temp_root.mkdir(parents=True, exist_ok=True)
    package_cache = Path(
        os.environ.get(
            "ANYPS1_PACKAGE_CACHE",
            str(args.relinker.resolve().parent / "reference-packages")))
    package_cache.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(
            prefix="live-audio-", dir=temp_root) as directory:
        root = Path(directory)
        for index, cue in enumerate(cues):
            print(
                f"[{index + 1}/{len(cues)}] extracting {cue.name}",
                flush=True)
            source_stat = cue.stat()
            key_source = (
                f"{cue.resolve()}:{source_stat.st_size}:{source_stat.st_mtime_ns}")
            key = hashlib.sha256(
                key_source.encode("utf-8")).hexdigest()[:16]
            work = package_cache / key
            manifest_path = work / "manifest.json"
            if not manifest_path.is_file():
                if work.exists():
                    shutil.rmtree(work)
                extract_game(cue, work)
            manifest_path = work / "manifest.json"
            manifest = json.loads(
                manifest_path.read_text(encoding="utf-8"))
            print(f"[{index + 1}/{len(cues)}] relinking", flush=True)
            relink, relink_trace, _ = run_process(
                [str(args.relinker), "--target", target, str(work)],
                args.relinker.resolve().parent,
                120)
            binary = work / ("game.exe" if target == "windows" else "game.elf")
            if relink != 0 or not binary.is_file():
                results.append({
                    "cue": str(cue),
                    "bootExecutable": manifest["boot_entry"],
                    "relinkExit": relink,
                    "trace": relink_trace,
                })
                continue
            print(
                f"[{index + 1}/{len(cues)}] sampling "
                f"{args.seconds}s",
                flush=True)
            environment = os.environ.copy()
            environment.update({
                "ANYPS1_CD_RAW_TRACK": str(work / "disc.bin"),
                "ANYPS1_TEST_HEADLESS": "1",
                "ANYPS1_FAST_HEADLESS": "1",
                "ANYPS1_TRACE_VIEWPORT": "1",
                "SDL_VIDEO_DRIVER": "dummy",
                "SDL_AUDIO_DRIVER": "dummy",
            })
            exit_code, trace, timed_out = run_process(
                [str(binary)],
                work,
                args.seconds,
                environment)
            parsed = parse_runtime_trace(trace)
            counters = parsed["counters"]
            gameplay_frame_observed = bool(
                parsed["frames"] and
                counters.get("changed_frames") and
                counters.get("gpu_vram") and
                counters.get("vram_nonzero") and
                parsed.get("viewportChecksum") not in (None, 0x00000000))
            results.append({
                "cue": str(cue),
                "bootExecutable": manifest["boot_entry"],
                "exitCode": exit_code,
                "timedOut": timed_out,
                "frames": parsed["frames"],
                "viewportChecksum": parsed["viewportChecksum"],
                "vramChecksum": parsed["vramChecksum"],
                "counters": counters,
                "gameplayFrameObserved": gameplay_frame_observed,
                "lastBiosGap": (
                    re.findall(
                        r"unsupported_bios_(?:vector|function)=0x"
                        r"([0-9a-fA-F]+)",
                        trace)[-2:]
                ),
                "traceTail": trace.splitlines()[-40:],
                "audioOutputObserved": bool(
                    counters.get("audio_peak")),
            })
            print(
                f"[{index + 1}/{len(cues)}] complete "
                f"audio_peak={parsed['counters'].get('audio_peak')}",
                flush=True)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(
        json.dumps({"discs": results}, indent=2) + "\n",
        encoding="utf-8")
    print(json.dumps({"discs": results}, sort_keys=True))
    failed = [
        result["cue"]
        for result in results
        if result.get("relinkExit", 0) != 0
    ]
    if failed:
        print("failed to relink: " + ", ".join(failed), file=sys.stderr)
        return 1
    if args.require_gameplay_frames and not any(
            result.get("gameplayFrameObserved") for result in results):
        print(
            "no changed nonempty GPU scanout observed in reference runs",
            file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
