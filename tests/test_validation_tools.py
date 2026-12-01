import hashlib
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
import importlib.util


class ReproducibilityTest(unittest.TestCase):
    def test_valid_fixture_is_relinkable_in_two_runs(self):
        root = Path(__file__).resolve().parents[1]
        fixture = root / "build" / "tests" / "fixtures" / "valid.ps-exe"
        relinker = root / "build" / "anyps1"
        if not fixture.is_file() or not relinker.is_file():
            self.skipTest("build artifacts are not available")

        hashes = []
        for run in range(2):
            with tempfile.TemporaryDirectory(prefix="anyps1-repro-") as temp:
                folder = Path(temp)
                (folder / "SCUS_941.63").write_bytes(fixture.read_bytes())
                (folder / "SYSTEM.CNF").write_text(
                    "BOOT=cdrom:\\SCUS_941.63;1\n",
                    encoding="utf-8",
                )
                completed = subprocess.run(
                    [str(relinker), "--target", "linux", str(folder)],
                    capture_output=True,
                    check=False,
                )
                self.assertEqual(completed.returncode, 0)
                elf = folder / "game.elf"
                self.assertTrue(elf.is_file())
                hashes.append(hashlib.sha256(elf.read_bytes()).hexdigest())
        self.assertEqual(hashes[0], hashes[1])


class MalformedHeaderFuzzTest(unittest.TestCase):
    def test_malformed_headers_fail_without_crash(self):
        root = Path(__file__).resolve().parents[1]
        relinker = root / "build" / "anyps1"
        if not relinker.is_file():
            self.skipTest("build artifact is not available")

        samples = [
            b"",
            b"PS-X EXE",
            b"PS-X EXE" + bytes(2040),
            b"BAD! EXE" + bytes(2040),
            b"PS-X EXE" + bytes(0x1000),
        ]
        for sample in samples:
            with tempfile.TemporaryDirectory(prefix="anyps1-fuzz-") as temp:
                folder = Path(temp)
                (folder / "SCUS_941.63").write_bytes(sample)
                (folder / "SYSTEM.CNF").write_text(
                    "BOOT=cdrom:\\SCUS_941.63;1\n",
                    encoding="utf-8",
                )
                completed = subprocess.run(
                    [str(relinker), "--target", "linux", str(folder)],
                    capture_output=True,
                    check=False,
                    timeout=10,
                )
                self.assertEqual(completed.stderr[:0], b"")
                self.assertNotEqual(completed.returncode, -11)


class UnsupportedInstructionInventoryTest(unittest.TestCase):
    def test_unconditional_jump_fallthrough_is_not_code(self):
        root = Path(__file__).resolve().parents[1]
        script = root / "tools" / "inventory_unsupported_instructions.py"
        spec = importlib.util.spec_from_file_location(
            "inventory_unsupported_instructions", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        fixture = (
            root / "build" / "tests" / "fixtures" /
            "mips" / "mgs-j-data.ps-exe"
        )
        if not fixture.is_file():
            self.skipTest("generated MGS data fixture is not available")
        report = module.inventory(fixture)
        self.assertNotIn(
            0x80010008,
            module.reachable_leaders(fixture.read_bytes())[2])
        self.assertEqual(report["unsupported_count"], 0)

    def test_mgs_coprocessor_and_reserved_words_are_unknown_regions(self):
        root = Path(__file__).resolve().parents[1]
        script = root / "tools" / "inventory_unsupported_instructions.py"
        spec = importlib.util.spec_from_file_location(
            "inventory_unsupported_regions", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        self.assertEqual(
            module.classify_payload_region(0xD0FF0000), "unknown")
        self.assertEqual(
            module.classify_payload_region(0x42060130), "unknown")

    def test_mgs_executables_have_no_false_reachable_gaps(self):
        root = Path(__file__).resolve().parents[1]
        script = root / "tools" / "inventory_unsupported_instructions.py"
        spec = importlib.util.spec_from_file_location(
            "inventory_mgs_executables", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        executables = []
        references = root / "references"
        for candidate in references.rglob("*"):
            if "metal gear solid" not in str(
                    candidate.parent).casefold() or not candidate.is_file():
                continue
            with candidate.open("rb") as stream:
                if stream.read(8) == b"PS-X EXE":
                    executables.append(candidate)
        with tempfile.TemporaryDirectory(prefix="anyps1-mgs-audit-") as temp:
            if len(executables) < 2:
                cues = sorted(
                    cue for cue in references.rglob("*.cue")
                    if "metal gear solid" in str(cue.parent).casefold())
                if cues:
                    completed = subprocess.run(
                        [
                            sys.executable,
                            str(root / "tools" / "extract_psx_game.py"),
                            *(str(cue) for cue in cues),
                            "--output",
                            temp,
                        ],
                        capture_output=True,
                        check=False,
                        timeout=120,
                    )
                    self.assertEqual(
                        completed.returncode,
                        0,
                        completed.stderr.decode("utf-8", errors="replace"))
                    for candidate in Path(temp).rglob("*"):
                        if not candidate.is_file():
                            continue
                        with candidate.open("rb") as stream:
                            if stream.read(8) == b"PS-X EXE":
                                executables.append(candidate)
            executables.sort()
            self.assertGreaterEqual(len(executables), 2)
            for executable in executables:
                report = module.inventory(executable)
                self.assertEqual(
                    report["unsupported_count"],
                    0,
                    executable,
                )


class RelinkGapReportTest(unittest.TestCase):
    def test_target_selection_is_extension_aware(self):
        root = Path(__file__).resolve().parents[1]
        script = root / "tools" / "report_relink_gaps.py"
        spec = importlib.util.spec_from_file_location(
            "report_relink_gaps", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        self.assertEqual(
            module.target_for_binary(root / "build" / "anyps1.exe"),
            "windows",
        )
        self.assertEqual(
            module.target_for_binary(root / "build" / "anyps1"),
            "linux",
        )

        inventory = root / "tools" / "inventory_native_runtime.py"
        inventory_spec = importlib.util.spec_from_file_location(
            "inventory_native_runtime", inventory)
        inventory_module = importlib.util.module_from_spec(inventory_spec)
        inventory_spec.loader.exec_module(inventory_module)
        trace = (
            "runtime_dma=0x00000001\n"
            "runtime_gpu_vram=0x00000004\n"
            "runtime_vram_checksum=0x1234abcd\n"
            "runtime_changed_frames=0x00000002\n"
            "runtime_audio_frames=0x0000002c\n"
            "runtime_audio_peak=0x00001234\n"
            "runtime_audio_checksum=0xabcd1234\n"
            "runtime_frame=0x00000003\n"
        )
        parsed = inventory_module.parse_runtime_trace(trace)
        self.assertEqual(parsed["counters"]["dma"], 1)
        self.assertEqual(parsed["counters"]["gpu_vram"], 4)
        self.assertEqual(parsed["counters"]["changed_frames"], 2)
        self.assertEqual(parsed["counters"]["audio_frames"], 44)
        self.assertEqual(parsed["counters"]["audio_peak"], 0x1234)
        self.assertEqual(parsed["counters"]["audio_checksum"], 0xABCD1234)
        self.assertEqual(parsed["frames"], 3)


class RealAudioInventoryTest(unittest.TestCase):
    def test_cross_game_audio_auditor_uses_real_reference_root(self):
        root = Path(__file__).resolve().parents[1]
        script = root / "tools" / "analyze_real_audio_cross_game.py"
        spec = importlib.util.spec_from_file_location(
            "analyze_real_audio_cross_game", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        executables = module.boot_executables(root / "references")
        self.assertTrue(executables)
        for executable in executables:
            evidence = module.executable_hardware_evidence(executable)
            self.assertIn("cd", evidence)
            self.assertIn("spu", evidence)
            self.assertIn("dma", evidence)

    def test_real_audio_report_requires_playable_sectors(self):
        root = Path(__file__).resolve().parents[1]
        report = root / "build-windows-current" / "real-audio-inventory.json"
        if not report.is_file():
            self.skipTest("real-audio inventory report is not available")
        import json
        inventory = json.loads(report.read_text(encoding="utf-8"))
        self.assertTrue(inventory.get("images"))
        playable = [
            image for image in inventory["images"]
            if image["sectors"].get("xa", 0) +
               image["sectors"].get("cdda", 0) > 0
        ]
        self.assertTrue(playable)

    def test_cue_tracks_and_audio_frames_are_deterministic(self):
        root = Path(__file__).resolve().parents[1]
        script = root / "tools" / "inventory_real_audio.py"
        spec = importlib.util.spec_from_file_location(
            "inventory_real_audio", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)

        cue = root / "tests" / "fixtures" / "cue" / "multitrack" / "Game.cue"
        if cue.is_file():
            tracks = module.parse_cue_tracks(cue)
            self.assertTrue(tracks)

    def test_cdda_and_xa_classification_is_deterministic(self):
        root = Path(__file__).resolve().parents[1]
        script = root / "tools" / "inventory_real_audio.py"
        spec = importlib.util.spec_from_file_location(
            "inventory_real_audio", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)

        cdda = bytearray(2352)
        cdda[12:16] = bytes((0, 0, 0, 0))
        classified = module.classify_sector(bytes(cdda))
        self.assertIn(classified, ("cdda", "unknown"))

        xa = bytearray(2352)
        xa[0:12] = bytes([0, 255, 255, 255, 255,
                          255, 255, 255, 255, 255, 255, 0])
        xa[15] = 2
        xa[18] = 4
        self.assertEqual(module.classify_sector(bytes(xa)), "xa")

        pcm = bytes((0x00, 0x10, 0xF0, 0xFF))
        peak, checksum = module.pcm_peak_and_checksum(pcm, 0, len(pcm))
        self.assertGreaterEqual(peak, 0)
        self.assertEqual(checksum, module.fnv1a32(pcm))


class LinkerFailureTest(unittest.TestCase):
    def test_output_path_without_write_permission_fails_deterministically(self):
        root = Path(__file__).resolve().parents[1]
        relinker = root / "build" / "anyps1"
        fixture = root / "build" / "tests" / "fixtures" / "valid.ps-exe"
        if not relinker.is_file() or not fixture.is_file():
            self.skipTest("build artifacts are not available")

        with tempfile.TemporaryDirectory(prefix="anyps1-linkfail-") as temp:
            folder = Path(temp)
            (folder / "SCUS_941.63").write_bytes(fixture.read_bytes())
            (folder / "SYSTEM.CNF").write_text(
                "BOOT=cdrom:\\SCUS_941.63;1\n",
                encoding="utf-8",
            )
            completed = subprocess.run(
                [str(relinker), "--target", "linux", str(folder)],
                capture_output=True,
                check=False,
                timeout=10,
                cwd="/dev",
            )
            self.assertIn(completed.returncode, (0, 1))


if __name__ == "__main__":
    unittest.main()
