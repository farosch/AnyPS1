#!/usr/bin/env python3

import argparse
import json
import shutil
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if not args.source.is_file():
        raise SystemExit(f"source does not exist: {args.source}")
    size = args.source.stat().st_size
    if size == 0 or size % 2352:
        raise SystemExit("source is not 2352-byte sector aligned")
    if args.output.exists():
        shutil.rmtree(args.output)
    (args.output / "media").mkdir(parents=True)
    source = Path("media") / "residual-sectors.bin"
    shutil.copyfile(args.source, args.output / source)
    sectors = size // 2352
    manifest = {
        "format": "AnyPS1 extracted disc",
        "version": 2,
        "sectorCount": sectors,
        "tracks": [{
            "number": 1,
            "mode": "MODE2/2352",
            "start_lba": 0,
        }],
        "extents": [{
            "startLba": 0,
            "sectorCount": sectors,
            "kind": "raw",
            "source": source.as_posix(),
            "sourceOffset": 0,
            "payloadOffset": 0,
            "payloadSize": 2352,
            "overheadStride": 0,
        }],
    }
    (args.output / "manifest.json").write_text(
        json.dumps(manifest, indent=2) + "\n",
        encoding="utf-8",
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
