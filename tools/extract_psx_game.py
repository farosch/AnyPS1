import argparse
import hashlib
import json
import re
import shutil
import sys
from dataclasses import dataclass
from pathlib import Path

import inspect_psx_disc


PAYLOAD_SIZE = 2048


@dataclass(frozen=True)
class CueTrack:
    number: int
    mode: str
    bin_file: str
    index_offset: int = 0
    start_lba: int = 0
    file_start_lba: int = 0


class CueImage:
    def __init__(self, cue_path: Path, tracks: list[CueTrack]):
        self.cue_path = cue_path
        self.tracks = tracks
        self.sources = {}
        self.source_sector_counts = {}
        for track in tracks:
            if track.bin_file in self.sources:
                continue
            source = cue_path.parent / track.bin_file
            self.sources[track.bin_file] = source.open("rb")
            self.source_sector_counts[track.bin_file] = (
                source.stat().st_size // 2352
            )

    def __del__(self):
        for stream in self.sources.values():
            stream.close()

    def track_at(self, lba: int) -> CueTrack:
        for track in reversed(self.tracks):
            sector_count = self.source_sector_counts[track.bin_file]
            if track.start_lba <= lba < track.file_start_lba + sector_count:
                return track
        raise ValueError(f"incomplete disc sector {lba}")

    def read_raw_sector(self, lba: int) -> bytes:
        seen_files = set()
        for track in self.tracks:
            if track.bin_file in seen_files:
                continue
            seen_files.add(track.bin_file)
            stream = self.sources[track.bin_file]
            source_sector = lba - track.file_start_lba
            if source_sector < 0:
                continue
            if source_sector >= self.source_sector_counts[track.bin_file]:
                continue
            stream.seek(source_sector * 2352)
            sector = stream.read(2352)
            if len(sector) == 2352:
                return sector
        raise ValueError(f"incomplete disc sector {lba}")

    def read_sector(self, lba: int) -> bytes:
        sector = self.read_raw_sector(lba)
        if sector[15] == 1:
            offset = 16
        elif sector[15] == 2:
            offset = 24
        else:
            raise ValueError(f"disc sector {lba} is not Mode 1/2 data")
        return sector[offset:offset + PAYLOAD_SIZE]


def parse_cue(cue_path: Path) -> list[CueTrack]:
    tracks = []
    current_file = None
    file_start_lba = 0
    pending_track = None
    pending_index_offset = 0
    cue_directory = cue_path.parent
    for raw_line in cue_path.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw_line.strip()
        file_match = re.match(r'FILE\s+"([^"]+)"\s+\S+', line, re.IGNORECASE)
        if file_match:
            bin_name = file_match.group(1)
            bin_path = cue_directory / bin_name
            if not bin_path.is_file():
                raise ValueError(f"CUE track file not found: {bin_path}")
            current_file = bin_name
            if current_file and tracks:
                previous = tracks[-1]
                previous_size = (cue_directory / previous.bin_file).stat().st_size
                previous_sectors = previous_size // 2352
                file_start_lba += previous_sectors
            continue
        track_match = re.match(r"TRACK\s+(\d+)\s+(\S+)", line, re.IGNORECASE)
        if track_match and current_file:
            pending_track = CueTrack(
                int(track_match.group(1)),
                track_match.group(2).upper(),
                current_file,
                0,
                file_start_lba,
                file_start_lba,
            )
            tracks.append(pending_track)
            continue
        index_match = re.match(r"INDEX\s+(\d+)\s+(\d{2}):(\d{2}):(\d{2})", line, re.IGNORECASE)
        if index_match and pending_track:
            index_number = int(index_match.group(1))
            if index_number in (0, 1):
                offset = int(index_match.group(2)) * 60 * 75
                offset += int(index_match.group(3)) * 75
                offset += int(index_match.group(4))
                if index_number == 1:
                    tracks[-1] = CueTrack(
                        pending_track.number,
                        pending_track.mode,
                        pending_track.bin_file,
                        offset,
                        file_start_lba + offset,
                        file_start_lba,
                    )
                    pending_track = None
    if not tracks:
        raise ValueError("CUE sheet contains no tracks")
    return tracks


def find_data_track(cue_path: Path) -> tuple[CueTrack, Path]:
    tracks = parse_cue(cue_path)
    for track in tracks:
        if track.mode in ("MODE1/2352", "MODE2/2352"):
            bin_path = cue_path.parent / track.bin_file
            return track, bin_path
    raise ValueError("CUE sheet contains no MODE1/2352 or MODE2/2352 data track")


def sector_count_for_tracks(cue_path: Path, tracks: list[CueTrack]) -> int:
    count = 0
    for track in tracks:
        source = cue_path.parent / track.bin_file
        size = source.stat().st_size
        if size == 0 or size % 2352 != 0:
            raise ValueError(f"track is not 2352-byte sector aligned: {source}")
        count = max(count, track.file_start_lba + size // 2352)
    return count


def safe_output_path(root: Path, entry_path: str) -> Path:
    normalized = entry_path.replace("\\", "/").strip("/")
    parts = normalized.split("/")
    if not parts or any(part in ("", ".", "..") for part in parts):
        raise ValueError(f"unsafe ISO entry path: {entry_path}")
    destination = root.joinpath(*parts)
    if root not in destination.resolve().parents:
        raise ValueError(f"ISO entry escapes extraction directory: {entry_path}")
    return destination


def prepare_extraction_output(output: Path) -> None:
    if output.exists():
        if not output.is_dir():
            raise ValueError(f"extraction output is not a directory: {output}")
        shutil.rmtree(output)
    output.mkdir(parents=True, exist_ok=True)


def read_external_entry(
    cue_path: Path,
    tracks: list[CueTrack],
    entry_lba: int,
    entry_size: int,
) -> bytes:
    output = bytearray()
    remaining_sectors = (entry_size + PAYLOAD_SIZE - 1) // PAYLOAD_SIZE
    current_lba = entry_lba
    for track in tracks:
        if not track.mode.startswith("AUDIO"):
            continue
        bin_path = cue_path.parent / track.bin_file
        track_sectors = bin_path.stat().st_size // 2352
        track_start = track.file_start_lba
        track_end = track_start + track_sectors
        if track_start <= current_lba < track_end:
            sector_offset = current_lba - track_start
            sector_count = min(
                remaining_sectors,
                track_end - current_lba,
            )
            with bin_path.open("rb") as stream:
                stream.seek(sector_offset * 2352)
                readable = sector_count * 2352
                while readable:
                    chunk = stream.read(min(64 * 1024, readable))
                    if not chunk:
                        break
                    output.extend(chunk)
                    readable -= len(chunk)
                if readable:
                    break
            remaining_sectors -= sector_count
            current_lba += sector_count
            if remaining_sectors == 0:
                break
    if remaining_sectors:
        raise ValueError(
            f"external track entry at LBA {entry_lba} exceeds available CUE tracks"
        )
    return bytes(output)


def write_compact_sector_chunks(
    output: Path,
    image: CueImage,
    entries: list[inspect_psx_disc.IsoEntry],
    sector_count: int,
) -> tuple[list[dict], dict]:
    file_owners: dict[int, tuple[inspect_psx_disc.IsoEntry, int]] = {}
    for entry in entries:
        if entry.is_directory:
            continue
        sector_total = (entry.size + PAYLOAD_SIZE - 1) // PAYLOAD_SIZE
        for relative_sector in range(sector_total):
            if (relative_sector + 1) * PAYLOAD_SIZE > entry.size:
                continue
            lba = entry.lba + relative_sector
            source_stride = (
                2352
                if image.track_at(lba).mode == "AUDIO"
                else PAYLOAD_SIZE
            )
            file_owners[entry.lba + relative_sector] = (
                entry,
                relative_sector * source_stride,
            )

    extents = []
    media = output / "media"
    media.mkdir(parents=True, exist_ok=True)
    overhead_path = media / "sector-overhead.bin"
    residual_path = media / "residual-sectors.bin"
    overhead_offset = 0
    residual_offset = 0

    with overhead_path.open("wb") as overhead, residual_path.open("wb") as residual:
        lba = 0
        while lba < sector_count:
            raw = image.read_raw_sector(lba)
            try:
                track = image.track_at(lba)
            except ValueError:
                start = lba
                residual_start = residual.tell()
                residual.write(raw)
                lba += 1
                while lba < sector_count:
                    try:
                        image.track_at(lba)
                        break
                    except ValueError:
                        residual.write(image.read_raw_sector(lba))
                        lba += 1
                extents.append({
                    "startLba": start,
                    "sectorCount": lba - start,
                    "kind": "raw",
                    "source": "media/residual-sectors.bin",
                    "sourceOffset": residual_start,
                    "payloadOffset": 0,
                    "payloadSize": 2352,
                    "overheadStride": 0,
                })
                continue
            owner = file_owners.get(lba)
            if owner is not None and track.mode.startswith(("MODE1", "MODE2")):
                entry, file_offset = owner
                payload_offset = 16 if raw[15] == 1 else 24
                payload_size = PAYLOAD_SIZE
                start = lba
                overhead_start = overhead.tell()
                while lba < sector_count:
                    next_owner = file_owners.get(lba)
                    if next_owner is None or next_owner[0].path != entry.path:
                        break
                    next_raw = image.read_raw_sector(lba)
                    next_payload_offset = 16 if next_raw[15] == 1 else 24
                    if next_payload_offset != payload_offset:
                        break
                    overhead.write(
                        next_raw[:payload_offset] +
                        next_raw[payload_offset + payload_size:]
                    )
                    lba += 1
                extents.append({
                    "startLba": start,
                    "sectorCount": lba - start,
                    "kind": "file",
                    "source": entry.path,
                    "sourceOffset": file_offset,
                    "payloadOffset": payload_offset,
                    "payloadSize": payload_size,
                    "overheadSource": "media/sector-overhead.bin",
                    "overheadOffset": overhead_start,
                    "overheadStride": 2352 - payload_size,
                })
                continue
            if owner is not None and track.mode == "AUDIO":
                entry, file_offset = owner
                start = lba
                while lba < sector_count:
                    next_owner = file_owners.get(lba)
                    if next_owner is None or next_owner[0].path != entry.path:
                        break
                    if image.track_at(lba).mode != "AUDIO":
                        break
                    lba += 1
                extents.append({
                    "startLba": start,
                    "sectorCount": lba - start,
                    "kind": "audio",
                    "source": entry.path,
                    "sourceOffset": file_offset,
                    "payloadOffset": 0,
                    "payloadSize": 2352,
                    "overheadStride": 0,
                })
                continue

            start = lba
            residual_start = residual.tell()
            first_mode = track.mode
            while lba < sector_count:
                try:
                    current_track = image.track_at(lba)
                except ValueError:
                    break
                if file_owners.get(lba) is not None or current_track.mode != first_mode:
                    break
                residual.write(image.read_raw_sector(lba))
                lba += 1
            extents.append({
                "startLba": start,
                "sectorCount": lba - start,
                "kind": "audio" if first_mode == "AUDIO" else "raw",
                "source": "media/residual-sectors.bin",
                "sourceOffset": residual_start,
                "payloadOffset": 0,
                "payloadSize": 2352,
                "overheadStride": 0,
            })

    if overhead_path.stat().st_size == 0:
        overhead_path.unlink()
    if residual_path.stat().st_size == 0:
        residual_path.unlink()

    expected = 0
    for extent in extents:
        if extent["startLba"] != expected:
            raise ValueError("disc sector locator has a gap or overlap")
        expected += extent["sectorCount"]
    if expected != sector_count:
        raise ValueError("disc sector locator does not cover the disc")

    digest = hashlib.sha256()
    for source in sorted(media.iterdir()):
        digest.update(source.name.encode("utf-8"))
        with source.open("rb") as stream:
            while chunk := stream.read(1024 * 1024):
                digest.update(chunk)
    return extents, {
        "sectorSize": 2352,
        "sectorCount": sector_count,
        "mediaSha256": digest.hexdigest(),
    }


def extract_game(cue_path: Path, output: Path) -> dict:
    cue_path = cue_path.resolve()
    output = output.resolve()
    if not cue_path.is_file():
        raise ValueError(f"CUE sheet not found: {cue_path}")

    track, bin_path = find_data_track(cue_path)
    prepare_extraction_output(output)

    cue_tracks = parse_cue(cue_path)
    track_manifest = []
    for cue_track in cue_tracks:
        track_manifest.append(
            {
                "number": cue_track.number,
                "mode": cue_track.mode,
                "index_offset": cue_track.index_offset,
                "start_lba": cue_track.start_lba,
                "file_start_lba": cue_track.file_start_lba,
            }
        )

    disc_sector_count = sector_count_for_tracks(cue_path, cue_tracks)
    image = CueImage(cue_path, cue_tracks)
    volume_id, entries = inspect_psx_disc.inspect_disc(image)
    extracted_files = 0
    file_manifest = []
    for entry in entries:
        if entry.is_directory:
            continue
        destination = safe_output_path(output, entry.path)
        destination.parent.mkdir(parents=True, exist_ok=True)
        if image.track_at(entry.lba).mode.startswith(("MODE1", "MODE2")):
            data = inspect_psx_disc.read_entry(image, entry)
        else:
            data = read_external_entry(
                cue_path,
                cue_tracks,
                entry.lba,
                entry.size,
            )
        destination.write_bytes(data)
        extracted_files += 1
        file_manifest.append({
            "path": entry.path,
            "lba": entry.lba,
            "size": entry.size,
        })

    boot_entry, boot_exe = inspect_psx_disc.find_boot_entry(image)
    extents, locator = write_compact_sector_chunks(
        output, image, entries, disc_sector_count)

    header = inspect_psx_disc.parse_psx_exe_header(boot_exe)
    manifest = {
        "format": "AnyPS1 extracted disc",
        "version": 2,
        "volume_id": volume_id,
        "data_track": {
            "number": track.number,
            "mode": track.mode,
        },
        "track_count": len(cue_tracks),
        "tracks": track_manifest,
        "sectorCount": disc_sector_count,
        "locator": locator,
        "extents": extents,
        "boot_entry": boot_entry.path,
        "boot_header": header,
        "extracted_files": extracted_files,
        "files": sorted(file_manifest, key=lambda item: item["path"]),
    }
    (output / "manifest.json").write_text(
        json.dumps(manifest, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )
    return manifest

def build_game_manifest(manifests: list[dict]) -> dict:
    return {
        "format": "AnyPS1 extracted game",
        "version": 2,
        "boot_disc": 1,
        "disc_count": len(manifests),
        "discs": [
            {
                "number": index,
                "manifest": f"disc{index}/manifest.json",
                "volume_id": manifest["volume_id"],
                "boot_entry": manifest["boot_entry"],
            }
            for index, manifest in enumerate(manifests, start=1)
        ],
    }


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Extract a PS1 CUE/BIN game into the AnyPS1 reference layout"
    )
    parser.add_argument("cue", nargs="+", type=Path)
    parser.add_argument(
        "--output",
        type=Path,
        help="output directory (default: <CUE directory>/extracted)",
    )
    args = parser.parse_args()

    try:
        cue_paths = [cue.resolve() for cue in args.cue]
        output = args.output if args.output else cue_paths[0].parent / "extracted"
        prepare_extraction_output(output)
        manifests = []
        for index, cue_path in enumerate(cue_paths, start=1):
            disc_output = output / f"disc{index}"
            manifests.append(extract_game(cue_path, disc_output))
        (output / "manifest.json").write_text(
            json.dumps(build_game_manifest(manifests), indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
        )
        for manifest in manifests:
            print(f"Volume: {manifest['volume_id']}")
            print(f"Boot executable: {manifest['boot_entry']}")
            print(f"Extracted files: {manifest['extracted_files']}")
        print(f"Output: {output}")
    except (OSError, ValueError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
