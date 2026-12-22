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
DOCKERFILE = ROOT / ".devcontainer" / "Dockerfile"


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

def package_version(command: str) -> str:
    completed = subprocess.run(
        ["dpkg-query", "-W", "-f=${Version}", command],
        capture_output=True,
        text=True,
        check=False)
    if completed.returncode != 0:
        return ""
    match = re.search(r"(\d+\.\d+(?:\.\d+)?)", completed.stdout)
    return match.group(1) if match else ""


def run_git(arguments: list[str], cwd: Path) -> str:
    completed = subprocess.run(
        [
            "git",
            "-c", "safe.directory=*",
            "-c", "core.autocrlf=input",
            *arguments,
        ],
        cwd=cwd,
        capture_output=True,
        text=True,
        check=False)
    if completed.returncode != 0:
        detail = completed.stderr.strip() or completed.stdout.strip()
        raise RuntimeError(f"git {' '.join(arguments)} failed: {detail}")
    return completed.stdout.strip()


def run_submodule_git(
        relative_path: str,
        arguments: list[str]) -> str:
    path = Path(relative_path)
    return run_git(
        [
            f"--git-dir={ROOT / '.git' / 'modules' / path}",
            f"--work-tree={ROOT / path}",
            *arguments,
        ],
        ROOT)


def verify_submodules(manifest: dict) -> None:
    for name, expected in manifest["submodules"].items():
        path = ROOT / expected["path"]
        if not (path / ".git").exists():
            raise RuntimeError(f"submodule is not checked out: {name}")
        commit = run_submodule_git(
            expected["path"], ["rev-parse", "HEAD"])
        if commit != expected["commit"]:
            raise RuntimeError(
                f"{name} commit mismatch: expected {expected['commit']}, "
                f"found {commit}")
        tags = set(run_submodule_git(
            expected["path"],
            ["tag", "--points-at", "HEAD"]).splitlines())
        if expected["release"] not in tags:
            raise RuntimeError(
                f"{name} release mismatch: {expected['release']} is not "
                f"an exact tag for {commit}")
        status = run_submodule_git(
            expected["path"], ["status", "--porcelain"])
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
        expected_base = lock["base_digest"]
        dockerfile = DOCKERFILE.read_text(encoding="utf-8")
        if (
            re.search(
                rf"^FROM\s+ubuntu:24\.04@{re.escape(expected_base)}\s*$",
                dockerfile,
                re.MULTILINE,
            )
            is None
        ):
            raise RuntimeError(
                "Dockerfile base digest does not match toolchain lock")
        checks = (
            ("cmake", "cmake", "cmake"),
            ("ninja", "ninja", "ninja"),
            ("clang", "clang", "clang"),
            ("clang++", "clang++", "clang"),
            ("python", sys.executable, "python"),
            ("ld.lld", "ld.lld", "lld"),
            ("lld-link", "lld-link", "lld"),
            ("llvm-ar", "llvm-ar", "llvm"),
            ("llvm-ranlib", "llvm-ranlib", "llvm"),
        )
        for component, command, lock_component in checks:
            actual = version_text(command)
            expected = lock[lock_component]
            if actual == expected:
                continue
            raise RuntimeError(
                f"{component} version mismatch: expected {expected}, "
                f"found {actual}")
        dlltool = shutil.which("llvm-dlltool")
        if dlltool is None:
            raise RuntimeError("missing required tool: llvm-dlltool")
        expected_llvm_major = lock["llvm"].split(".", 1)[0]
        dlltool_path = Path(dlltool)
        dlltool_name = (
            Path(os.readlink(dlltool_path)).name
            if dlltool_path.is_symlink()
            else dlltool_path.name
        )
        if not dlltool_name.endswith("-" + expected_llvm_major):
            raise RuntimeError(
                "llvm-dlltool version mismatch: "
                f"expected LLVM {expected_llvm_major}, "
                f"found {dlltool_name}")
        actual_llvm_package = package_version(
            "llvm-" + expected_llvm_major)
        if actual_llvm_package != lock["llvm"]:
            raise RuntimeError(
                "llvm-dlltool version mismatch: "
                f"expected {lock['llvm']}, "
                f"found {actual_llvm_package or 'unknown'}")
        verify_submodules(manifest)
    except RuntimeError as error:
        print(f"toolchain validation failed: {error}", file=sys.stderr)
        return 1
    print(f"toolchain verified from {LOCK}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
