#!/usr/bin/env python3

import argparse
import json
import subprocess
from pathlib import Path


MEDIA_COUNTERS = (
    "dma",
    "gpu",
    "gpu_vram",
    "vram_nonzero",
    "cd",
    "spu",
    "irq_entries",
    "changed_frames",
)


def inventory(binary: Path, fixture: Path, timeout: int) -> dict:
    completed = subprocess.run(
        [str(binary), "--target", "linux", str(fixture)],
        capture_output=True,
        text=True,
        timeout=timeout,
        check=False,
    )
    trace = completed.stdout + completed.stderr
    counters = {
        name: trace.count(f"runtime_{name}=")
        for name in MEDIA_COUNTERS
    }
    return {
        "fixture": str(fixture),
        "exitCode": completed.returncode,
        "counters": counters,
        "unsupportedInstruction": "unsupported_instructions=0" in trace,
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
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
