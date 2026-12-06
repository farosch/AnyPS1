#!/usr/bin/env python3

import argparse
from collections import Counter
import json
import os
import subprocess
import sys
from pathlib import Path


def target_for_binary(binary: Path) -> str:
    return "windows" if binary.name.casefold().endswith(".exe") else "linux"


def boot_executable(system_cnf: Path) -> Path | None:
    for raw_line in system_cnf.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw_line.strip()
        if "=" not in line or line.split("=", 1)[0].strip().upper() != "BOOT":
            continue
        boot = line.split("=", 1)[1].strip().rstrip()
        for prefix in ("cdrom:\\", "cdrom:/", "cdrom:"):
            if boot.lower().startswith(prefix):
                boot = boot[len(prefix):]
                break
        boot = boot.split(";", 1)[0].strip()
        boot = boot.replace("\\", "/")
        if not boot:
            return None
        direct = system_cnf.parent / boot
        if direct.is_file():
            return direct
        folded = boot.casefold()
        for candidate in system_cnf.parent.iterdir():
            if candidate.is_file() and candidate.name.casefold() == folded:
                return candidate
    return None


def parse_relink_failure(output: str) -> dict:
    for line in output.splitlines():
        try:
            record = json.loads(line)
        except json.JSONDecodeError:
            continue
        if (
            record.get("subsystem") != "relinker"
            or record.get("event") != "relink_failed"
        ):
            continue
        report = record.get("fields", {})
        return {
            "status": "gap",
            "detail": report.get("message", "unknown relinker failure"),
            "code": report.get("code", "unclassified"),
            "stage": report.get("stage", "unknown"),
            "causes": report.get("causes", []),
            "context": report.get("context", {}),
        }
    return {
        "status": "gap",
        "detail": "relinker did not emit a structured failure record",
        "code": "log-protocol-invalid",
        "stage": "diagnostics",
        "causes": [],
        "context": {},
    }


def describe_result(binary: Path, folder: Path, timeout: int) -> dict:
    target = target_for_binary(binary)
    try:
        completed = subprocess.run(
            [
                str(binary),
                "--log-format", "jsonl",
                "--log-level", "info",
                "--log-stderr",
                "--target", target, str(folder),
            ],
            cwd=str(folder),
            capture_output=True,
            text=True,
            timeout=timeout,
            check=False,
        )
    except subprocess.TimeoutExpired:
        return {
            "status": "timeout",
            "detail": f"relink exceeded {timeout}s",
            "code": "relink-timeout",
            "stage": "execution",
            "causes": [],
            "context": {},
        }

    if completed.returncode == 0:
        executable_name = "native Windows executable written" if target == "windows" else "native Linux executable written"
        return {
            "status": "success",
            "detail": executable_name,
            "code": "none",
            "stage": "complete",
            "causes": [],
            "context": {},
        }

    return parse_relink_failure(completed.stderr or completed.stdout)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Report native relinking gaps from locally available extracted executables"
    )
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--reference-root", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--timeout", type=int, default=30)
    args = parser.parse_args()
    target = target_for_binary(args.binary)

    if not args.binary.is_file():
        print(f"relinker binary not found: {args.binary}", file=sys.stderr)
        return 1

    rows = []
    for system_cnf in sorted(args.reference_root.rglob("SYSTEM.CNF")):
        boot = boot_executable(system_cnf)
        if boot is None:
            continue
        result = describe_result(args.binary, system_cnf.parent, args.timeout)
        rows.append({
            "executable": str(boot.relative_to(args.reference_root)),
            "target": target,
            **result,
        })

    args.output.parent.mkdir(parents=True, exist_ok=True)
    lines = ["AnyPS1 reference relink report", ""]
    for row in rows:
        lines.append(
            f"{row['executable']} | {row['status']} | "
            f"{row['code']} | {row['stage']} | {row['detail']}"
        )
    if not rows:
        lines.append("No extracted boot executables found.")
    args.output.write_text("\n".join(lines) + "\n", encoding="utf-8")
    json_output = args.output.with_suffix(".json")
    counts = Counter(
        (row["status"], row["stage"], row["code"]) for row in rows)
    json_output.write_text(
        json.dumps({
            "schemaVersion": 1,
            "target": target,
            "rows": rows,
            "summary": [
                {
                    "status": status,
                    "stage": stage,
                    "code": code,
                    "count": count,
                }
                for (status, stage, code), count in sorted(counts.items())
            ],
        }, indent=2) + "\n",
        encoding="utf-8",
    )

    for row in rows:
        print(
            f"{row['executable']} | {row['status']} | "
            f"{row['code']} | {row['stage']} | {row['detail']}")
    if not rows:
        print("No extracted boot executables found.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
