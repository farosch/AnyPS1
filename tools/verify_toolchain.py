#!/usr/bin/env python3
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
LOCK = ROOT / "tools" / "toolchain.lock.json"


def run_version(command: list[str]) -> str:
    completed = subprocess.run(
        command, capture_output=True, text=True, check=False)
    if completed.returncode != 0:
        return ""
    return (completed.stdout + "\n" + completed.stderr).strip()


def version_text(command: str) -> str:
    executable = shutil.which(command)
    if executable is None:
        raise RuntimeError(f"missing required tool: {command}")
    output = run_version([executable, "--version"])
    match = re.search(r"(\d+\.\d+(?:\.\d+)?)", output)
    if not match:
        raise RuntimeError(f"cannot determine {command} version")
    return match.group(1)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--allow-newer",
        action="store_true",
        help="accept newer tool versions in an explicitly unpinned developer build")
    args = parser.parse_args()
    manifest = json.loads(LOCK.read_text(encoding="utf-8"))
    lock = manifest["windows" if os.name == "nt" else "linux"]
    try:
        checks = (
            ("cmake", "cmake"),
            ("ninja", "ninja"),
            ("clang", "clang"),
            ("python", sys.executable),
        )
        for component, command in checks:
            actual = version_text(command)
            expected = lock[component]
            if actual == expected:
                continue
            if args.allow_newer:
                actual_parts = tuple(map(int, actual.split(".")))
                expected_parts = tuple(map(int, expected.split(".")))
                if actual_parts >= expected_parts:
                    continue
            raise RuntimeError(
                f"{component} version mismatch: expected {expected}, "
                f"found {actual}")
        for command in ("clang++", "ld.lld", "llvm-ar", "llvm-ranlib"):
            if shutil.which(command) is None:
                raise RuntimeError(f"missing required tool: {command}")
        if os.name == "nt":
            for command in ("clang-cl", "lld-link", "llvm-lib"):
                if shutil.which(command) is None:
                    raise RuntimeError(f"missing required tool: {command}")
            if not os.environ.get("WindowsSdkDir"):
                raise RuntimeError(
                    "Windows SDK environment missing; run from a Visual Studio "
                    "Developer Command Prompt or run tools/bootstrap.ps1")
        else:
            for command in ("llvm-dlltool", "lld-link"):
                if shutil.which(command) is None:
                    raise RuntimeError(f"missing required tool: {command}")
    except RuntimeError as error:
        print(f"toolchain validation failed: {error}", file=sys.stderr)
        return 1
    print(f"toolchain verified from {LOCK}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
