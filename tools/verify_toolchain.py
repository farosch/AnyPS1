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


def run_git(arguments: list[str], cwd: Path) -> str:
    completed = subprocess.run(
        ["git", "-c", "safe.directory=*", *arguments],
        cwd=cwd,
        capture_output=True,
        text=True,
        check=False)
    if completed.returncode != 0:
        detail = completed.stderr.strip() or completed.stdout.strip()
        raise RuntimeError(f"git {' '.join(arguments)} failed: {detail}")
    return completed.stdout.strip()


def verify_submodules(manifest: dict) -> None:
    for name, expected in manifest["submodules"].items():
        path = ROOT / expected["path"]
        if not (path / ".git").exists():
            raise RuntimeError(f"submodule is not checked out: {name}")
        commit = run_git(["rev-parse", "HEAD"], path)
        if commit != expected["commit"]:
            raise RuntimeError(
                f"{name} commit mismatch: expected {expected['commit']}, "
                f"found {commit}")
        tags = set(run_git(["tag", "--points-at", "HEAD"], path).splitlines())
        if expected["release"] not in tags:
            raise RuntimeError(
                f"{name} release mismatch: {expected['release']} is not "
                f"an exact tag for {commit}")
        status = run_git(["status", "--porcelain"], path)
        if status:
            raise RuntimeError(f"{name} checkout is dirty")


def main() -> int:
    argparse.ArgumentParser().parse_args()
    manifest = json.loads(LOCK.read_text(encoding="utf-8"))
    lock = manifest["linux"]
    try:
        if os.environ.get("ANYPS1_TOOLCHAIN_CONTAINER") != "1":
            raise RuntimeError(
                "toolchain verification must run inside anyps1-toolchain")
        if os.name == "nt":
            raise RuntimeError(
                "toolchain verification must run inside the Linux container")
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
            raise RuntimeError(
                f"{component} version mismatch: expected {expected}, "
                f"found {actual}")
        for command in ("clang++", "ld.lld", "llvm-ar", "llvm-ranlib"):
            if shutil.which(command) is None:
                raise RuntimeError(f"missing required tool: {command}")
        for command in ("llvm-dlltool", "lld-link"):
            if shutil.which(command) is None:
                raise RuntimeError(f"missing required tool: {command}")
        verify_submodules(manifest)
    except RuntimeError as error:
        print(f"toolchain validation failed: {error}", file=sys.stderr)
        return 1
    print(f"toolchain verified from {LOCK}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
