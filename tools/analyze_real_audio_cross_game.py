#!/usr/bin/env python3

import argparse
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from analyze_psx_exe import classify_hardware_references, identify_calls
from inventory_real_audio import inventory_image


def boot_executables(reference_root: Path) -> list[Path]:
    executables = []
    for system_cnf in sorted(reference_root.rglob("SYSTEM.CNF")):
        for raw_line in system_cnf.read_text(
                encoding="utf-8", errors="replace").splitlines():
            line = raw_line.strip()
            if not line.upper().startswith("BOOT"):
                continue
            value = line.split("=", 1)[1].strip()
            boot_name = value.replace("\\", "/").split(":", 1)[-1]
            boot_name = boot_name.split(";")[0].strip("/")
            candidate = system_cnf.parent / boot_name
            if candidate.is_file():
                executables.append(candidate)
    return sorted(set(executables))


def executable_hardware_evidence(executable: Path) -> dict:
    data = executable.read_bytes()
    if len(data) < 2048:
        return {"cd": 0, "spu": 0, "dma": 0}
    load_address = struct.unpack_from("<I", data, 0x18)[0]
    file_size = struct.unpack_from("<I", data, 0x1C)[0]
    code_end = min(len(data), 2048 + file_size)
    code = data[2048:code_end]
    cd_count = 0
    spu_count = 0
    dma_count = 0
    for offset in range(0, len(code) - 3, 4):
        word = struct.unpack_from("<I", code, offset)[0]
        address_lo = word & 0xFFFF
        address_hi = ((word >> 16) & 0xFFFF)
        if address_hi == 0x1F80:
            if 0x1800 <= address_lo <= 0x1803:
                cd_count += 1
            elif 0x1C00 <= address_lo <= 0x1D80:
                spu_count += 1
            elif 0x1080 <= address_lo <= 0x10FF:
                dma_count += 1
    return {
        "cd": cd_count,
        "spu": spu_count,
        "dma": dma_count,
    }


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Cross-game real-disc XA/CD-DA/SPU evidence inventory")
    parser.add_argument("--reference-root", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    games = []
    for executable in boot_executables(args.reference_root):
        try:
            evidence = executable_hardware_evidence(executable)
        except (OSError, struct.error):
            evidence = {"cd": 0, "spu": 0, "dma": 0}
        games.append({
            "executable": str(executable),
            "hardware": evidence,
        })

    images = sorted(set(
        list(args.reference_root.rglob("*.bin")) +
        list(args.reference_root.rglob("*.BIN"))
    ))
    discs = [inventory_image(image) for image in images]
    playable = [
        disc for disc in discs
        if disc["sectors"].get("xa", 0) +
           disc["sectors"].get("cdda", 0) > 0
    ]
    report = {
        "games": games,
        "gamesWithCdRefs": sum(
            1 for game in games if game["hardware"]["cd"] > 0),
        "gamesWithSpuRefs": sum(
            1 for game in games if game["hardware"]["spu"] > 0),
        "gamesWithDmaRefs": sum(
            1 for game in games if game["hardware"]["dma"] > 0),
        "discs": discs,
        "playableDiscCount": len(playable),
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n",
                           encoding="utf-8")
    print(json.dumps(report, sort_keys=True))
    if not games or not playable:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
