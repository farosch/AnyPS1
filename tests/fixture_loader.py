import argparse
import base64
import json
import shutil
import struct
from pathlib import Path


PSX_HEADER_SIZE = 2048


def build_psx_exe(description: dict) -> bytes:
    kind = description.get("kind")
    if kind == "raw":
        return base64.b64decode(description["base64"])
    if kind != "psx_exe":
        raise ValueError(f"unsupported executable fixture kind: {kind}")

    header = description.get("header")
    instructions = description.get("instructions")
    if not isinstance(header, dict) or not isinstance(instructions, list):
        raise ValueError("psx_exe fixtures require header object and instructions list")
    file_size = int(header.get("file_size", len(instructions) * 4))
    if file_size < 0 or file_size % 4:
        raise ValueError("PS-X fixture file_size must be a nonnegative word multiple")
    if len(instructions) * 4 > file_size:
        raise ValueError("PS-X fixture instructions exceed declared file_size")
    data = bytearray(max(PSX_HEADER_SIZE + file_size, PSX_HEADER_SIZE))
    data[:8] = b"PS-X EXE"
    fields = {
        0x10: "initial_pc",
        0x14: "initial_gp",
        0x18: "load_address",
        0x1C: "file_size",
        0x30: "initial_sp_base",
        0x34: "initial_sp_offset",
    }
    for offset, name in fields.items():
        struct.pack_into("<I", data, offset, int(header.get(name, 0)))
    for index, word in enumerate(instructions):
        offset = PSX_HEADER_SIZE + index * 4
        if offset + 4 <= len(data):
            value = int(word)
            if not 0 <= value <= 0xFFFFFFFF:
                raise ValueError("PS-X fixture word is outside uint32 range")
            struct.pack_into("<I", data, offset, value)
    return bytes(data)


def build_relocated_overlay(description: dict) -> bytes:
    length = int(description.get("length", 0))
    header_offset = int(description.get("header_offset", 0))
    label = description.get("label", "").encode("utf-8")
    entries = description.get("entry_points")
    regions = description.get("regions")
    if (length <= 0x200000 or header_offset + 32 > length or
            not 1 <= len(label) <= 23 or not isinstance(entries, list) or
            len(entries) < 4 or not isinstance(regions, list)):
        raise ValueError("invalid relocated overlay fixture description")
    data = bytearray(length)
    struct.pack_into("<I", data, header_offset, len(entries))
    data[header_offset + 4:header_offset + 4 + len(label)] = label
    for index, address in enumerate(entries):
        value = int(address)
        if not 0x80010000 <= value < 0x80200000 or value % 4:
            raise ValueError("invalid relocated overlay entry point")
        struct.pack_into("<I", data, header_offset + 28 + index * 4, value)
    for region in regions:
        offset = int(region["offset"])
        words = region.get("words")
        if not isinstance(words, list) or offset + len(words) * 4 > length:
            raise ValueError("invalid relocated overlay region")
        for index, word in enumerate(words):
            value = int(word)
            if not 0 <= value <= 0xFFFFFFFF:
                raise ValueError("relocated overlay word outside uint32 range")
            struct.pack_into("<I", data, offset + index * 4, value)
    return bytes(data)


def build_game_package(description: dict, target: Path) -> None:
    discs = description.get("discs")
    boot_disc = int(description.get("boot_disc", 1))
    if (
        not isinstance(discs, list)
        or not discs
        or not 1 <= boot_disc <= len(discs)
    ):
        raise ValueError("game package fixture requires valid discs and boot_disc")
    target.mkdir(parents=True, exist_ok=True)
    disc_manifests = []
    for index, disc in enumerate(discs, start=1):
        if not isinstance(disc, dict):
            raise ValueError("game package disc description must be an object")
        boot_name = str(disc.get("boot_entry", f"SCUS_{index:06d}.00"))
        if Path(boot_name).name != boot_name:
            raise ValueError("game package boot entry must be a file name")
        executable = build_psx_exe(disc)
        disc_root = target / f"disc{index}"
        disc_root.mkdir()
        (disc_root / boot_name).write_bytes(executable)
        (disc_root / "SYSTEM.CNF").write_text(
            f"BOOT=cdrom:\\{boot_name};1\n",
            encoding="utf-8",
        )
        (disc_root / "media").mkdir()
        (disc_root / "media" / "residual-sectors.bin").write_bytes(
            bytes(2352))
        disc_manifest = {
            "format": "AnyPS1 extracted disc",
            "version": 2,
            "boot_entry": boot_name,
            "sectorCount": 1,
            "extents": [{
                "startLba": 0,
                "sectorCount": 1,
                "kind": "raw",
                "source": "media/residual-sectors.bin",
                "sourceOffset": 0,
                "payloadOffset": 0,
                "payloadSize": 2352,
                "overheadStride": 0,
            }],
        }
        (disc_root / "manifest.json").write_text(
            json.dumps(disc_manifest, indent=2) + "\n",
            encoding="utf-8",
        )
        disc_manifests.append({
            "number": index,
            "manifest": f"disc{index}/manifest.json",
            "boot_entry": boot_name,
        })
    (target / "manifest.json").write_text(
        json.dumps({
            "format": "AnyPS1 extracted game",
            "version": 2,
            "boot_disc": boot_disc,
            "disc_count": len(discs),
            "discs": disc_manifests,
        }, indent=2) + "\n",
        encoding="utf-8",
    )


def materialize(source: Path, output: Path) -> None:
    if output.exists():
        shutil.rmtree(output)
    output.mkdir(parents=True)

    materialized = set()
    for description_path in sorted(source.rglob("*.json")):
        rel = description_path.relative_to(source)
        description = json.loads(description_path.read_text(encoding="utf-8"))
        if not isinstance(description, dict):
            raise ValueError(f"fixture description is not an object: {description_path}")
        kind = description.get("kind")
        target = output / rel

        if kind == "target_parity":
            target = target.with_suffix(".json")
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(
                json.dumps(description, indent=2) + "\n",
                encoding="utf-8",
            )
        elif kind in ("psx_exe", "raw"):
            target = target.with_suffix(".ps-exe")
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(build_psx_exe(description))
        elif kind == "disc":
            target = target.with_suffix(".bin")
            target.parent.mkdir(parents=True, exist_ok=True)
            if ("base64" in description) == ("length" in description):
                raise ValueError(
                    f"disc fixture requires exactly one of base64 or length: "
                    f"{description_path}")
            if "base64" in description:
                data = base64.b64decode(description["base64"])
            else:
                length = int(description["length"])
                fill = int(description.get("fill", 0))
                if length < 0 or not 0 <= fill <= 255:
                    raise ValueError(f"invalid disc fixture dimensions: {description_path}")
                data = bytes([fill]) * length
            target.write_bytes(data)
        elif kind == "words":
            target = target.with_suffix(".bin")
            target.parent.mkdir(parents=True, exist_ok=True)
            words = description.get("words")
            if not isinstance(words, list):
                raise ValueError(f"words fixture requires words list: {description_path}")
            values = [int(word) for word in words]
            if any(value < 0 or value > 0xFFFFFFFF for value in values):
                raise ValueError(f"words fixture contains non-uint32 value: {description_path}")
            target.write_bytes(
                b"".join(struct.pack("<I", value) for value in values))
        elif kind == "relocated_overlay":
            target = target.with_suffix(".bin")
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(build_relocated_overlay(description))
        elif kind == "game_package":
            target = target.with_suffix("")
            target.parent.mkdir(parents=True, exist_ok=True)
            build_game_package(description, target)
        else:
            raise ValueError(
                f"unsupported fixture kind {kind!r}: {description_path}")
        relative_target = target.relative_to(output)
        if relative_target in materialized:
            raise ValueError(f"fixture output collision: {relative_target}")
        materialized.add(relative_target)

    (output / "fixture-manifest.json").write_text(
        json.dumps({
            "format": "AnyPS1 generated test fixtures",
            "outputs": sorted(str(path) for path in materialized),
        }, indent=2) + "\n",
        encoding="utf-8",
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="Materialize JSON fixtures into test binaries")
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    materialize(args.source.resolve(), args.output.resolve())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
