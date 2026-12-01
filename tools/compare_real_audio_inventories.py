#!/usr/bin/env python3

import argparse
import json
import sys
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Compare two real-disc audio inventories")
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    args = parser.parse_args()

    before = json.loads(args.before.read_text(encoding="utf-8"))
    after = json.loads(args.after.read_text(encoding="utf-8"))

    def signature(report):
        return {
            image["image"]: (
                image["bytes"],
                image["sectorCount"],
                image["audioFrames"],
                image["peak"],
                image["fnv1a32"],
                image["sha256"],
            )
            for image in report["images"]
        }

    before_sig = signature(before)
    after_sig = signature(after)
    if before_sig != after_sig:
        print("real-audio inventories differ", file=sys.stderr)
        return 1
    print(f"real-audio inventories reproducible for {len(before_sig)} image(s)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
