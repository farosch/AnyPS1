#!/usr/bin/env python3

import argparse
import json
import sys
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Require real-disc audio inventory evidence")
    parser.add_argument("report", type=Path)
    args = parser.parse_args()

    if not args.report.is_file():
        print("real-audio inventory report is missing", file=sys.stderr)
        return 1
    report = json.loads(args.report.read_text(encoding="utf-8"))
    images = report.get("images", [])
    playable = [
        image for image in images
        if image["sectors"].get("xa", 0) +
           image["sectors"].get("cdda", 0) > 0
    ]
    if not playable:
        print("real-disc inventory found no XA/CD-DA sectors", file=sys.stderr)
        return 1
    for image in playable:
        if image["peak"] < 0 or image["peak"] > 32768:
            print(f"invalid audio peak for {image['image']}", file=sys.stderr)
            return 1
        if image["audioFrames"] < 0:
            print(f"invalid audio frame count for {image['image']}",
                  file=sys.stderr)
            return 1
    print(
        f"real-audio inventory validated {len(playable)} playable image(s)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
