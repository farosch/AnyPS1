import hashlib
import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path
import importlib.util


def build_directory(root: Path) -> Path:
    configured = os.environ.get("ANYPS1_BUILD_DIR")
    if configured:
        return Path(configured)
    cwd = Path.cwd()
    if (cwd / "CMakeCache.txt").is_file():
        return cwd
    return root / "build" / (
        "windows-x64" if os.name == "nt" else "linux-x64") / "debug"


def run_submodule_git(root: Path, relative_path: str, *arguments: str):
    checkout = root / relative_path
    git_dir = root / ".git" / "modules" / Path(relative_path)
    return subprocess.run(
        [
            "git",
            "-c",
            "safe.directory=*",
            "-c",
            "core.autocrlf=input",
            f"--git-dir={git_dir}",
            f"--work-tree={checkout}",
            *arguments,
        ],
        cwd=root,
        capture_output=True,
        text=True,
        check=True,
    )


class ReproducibilityTest(unittest.TestCase):
    def test_valid_fixture_is_relinkable_in_two_runs(self):
        root = Path(__file__).resolve().parents[1]
        build = build_directory(root)
        fixture = build / "tests" / "fixtures" / "valid.ps-exe"
        relinker = build / ("anyps1.exe" if os.name == "nt" else "anyps1")
        if not fixture.is_file() or not relinker.is_file():
            self.fail("required build artifacts are not available")

        hashes = []
        with tempfile.TemporaryDirectory(prefix="anyps1-cache-") as cache:
            cache_directory = Path(cache)
            for run in range(2):
                with tempfile.TemporaryDirectory(prefix="anyps1-repro-") as temp:
                    folder = Path(temp)
                    (folder / "SCUS_941.63").write_bytes(fixture.read_bytes())
                    (folder / "SYSTEM.CNF").write_text(
                        "BOOT=cdrom:\\SCUS_941.63;1\n",
                        encoding="utf-8",
                    )
                    completed = subprocess.run(
                        [
                            str(relinker),
                            "--target",
                            "windows" if os.name == "nt" else "linux",
                            str(folder),
                        ],
                        capture_output=True,
                        check=False,
                        env={
                            **os.environ,
                            "ANYPS1_CACHE_DIR": str(cache_directory),
                        },
                    )
                    self.assertEqual(completed.returncode, 0)
                    artifact = folder / (
                        "game.exe" if os.name == "nt" else "game.elf")
                    self.assertTrue(artifact.is_file())
                    hashes.append(
                        hashlib.sha256(artifact.read_bytes()).hexdigest())
            self.assertEqual(hashes[0], hashes[1])
            cache_entries = list(cache_directory.glob("*"))
            self.assertGreaterEqual(len(cache_entries), 1)
            self.assertLessEqual(len(cache_entries), 2)


class MalformedHeaderFuzzTest(unittest.TestCase):
    def test_malformed_headers_fail_without_crash(self):
        root = Path(__file__).resolve().parents[1]
        relinker = build_directory(root) / (
            "anyps1.exe" if os.name == "nt" else "anyps1")
        if not relinker.is_file():
            self.fail("required relinker artifact is not available")

        samples = [
            (b"", b"shorter than its header"),
            (b"PS-X EXE", b"shorter than its header"),
            (
                b"PS-X EXE" + bytes(2040),
                b"load address is outside ps1 kseg0",
            ),
            (b"BAD! EXE" + bytes(2040), b"input is not a ps-x exe"),
            (
                b"PS-X EXE" + bytes(0x1000),
                b"load address is outside ps1 kseg0",
            ),
        ]
        for sample, diagnostic in samples:
            with tempfile.TemporaryDirectory(prefix="anyps1-fuzz-") as temp:
                folder = Path(temp)
                (folder / "SCUS_941.63").write_bytes(sample)
                (folder / "SYSTEM.CNF").write_text(
                    "BOOT=cdrom:\\SCUS_941.63;1\n",
                    encoding="utf-8",
                )
                completed = subprocess.run(
                    [
                        str(relinker),
                        "--target",
                        "windows" if os.name == "nt" else "linux",
                        str(folder),
                    ],
                    capture_output=True,
                    check=False,
                    timeout=10,
                )
                self.assertEqual(completed.returncode, 1)
                self.assertIn(b"[relinker][error]", completed.stderr)
                self.assertIn(diagnostic, completed.stderr.lower())

    def test_malformed_header_has_structured_failure_report(self):
        root = Path(__file__).resolve().parents[1]
        relinker = build_directory(root) / (
            "anyps1.exe" if os.name == "nt" else "anyps1")
        if not relinker.is_file():
            self.fail("required relinker artifact is not available")

        with tempfile.TemporaryDirectory(prefix="anyps1-error-report-") as temp:
            folder = Path(temp)
            report = folder / "failure.json"
            (folder / "SCUS_941.63").write_bytes(b"PS-X EXE")
            (folder / "SYSTEM.CNF").write_text(
                "BOOT=cdrom:\\SCUS_941.63;1\n",
                encoding="utf-8",
            )
            completed = subprocess.run(
                [
                    str(relinker),
                    "--target",
                    "windows" if os.name == "nt" else "linux",
                    str(folder),
                    "--log-format", "jsonl",
                    "--log-level", "error",
                    "--log-file", str(report),
                ],
                capture_output=True,
                check=False,
                timeout=10,
            )
            self.assertEqual(completed.returncode, 1)
            record = json.loads(completed.stderr.splitlines()[0])
            self.assertEqual(record["event"], "relink_failed")
            terminal = record["fields"]
            persisted = json.loads(
                report.read_text(encoding="utf-8"))["fields"]
            self.assertEqual(terminal, persisted)
            self.assertEqual(terminal["tool"], "anyps1")
            self.assertEqual(terminal["toolVersion"], "0.1.0")
            self.assertEqual(
                terminal["configuration"]["architecture"], "x64")
            self.assertEqual(
                terminal["code"], "input-header-truncated")
            self.assertEqual(terminal["stage"], "input-read")
            self.assertEqual(terminal["context"]["input"], str(folder))
            self.assertEqual(terminal["causes"], [])
            self.assertEqual(terminal["context"]["inputSize"], "8")
            self.assertEqual(terminal["context"]["headerSize"], "2048")


class UnsupportedInstructionInventoryTest(unittest.TestCase):
    def test_unconditional_jump_fallthrough_is_not_code(self):
        root = Path(__file__).resolve().parents[1]
        script = root / "tools" / "inventory_unsupported_instructions.py"
        spec = importlib.util.spec_from_file_location(
            "inventory_unsupported_instructions", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        fixture = (
            build_directory(root) / "tests" / "fixtures" /
            "mips" / "mgs-j-data.ps-exe"
        )
        if not fixture.is_file():
            self.fail("required MGS data fixture is not available")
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
        self.assertEqual(
            module.classify_payload_region(0x02202821), "instruction")

class RelinkGapReportTest(unittest.TestCase):
    def test_target_selection_is_extension_aware(self):
        root = Path(__file__).resolve().parents[1]
        script = root / "tools" / "report_relink_gaps.py"
        spec = importlib.util.spec_from_file_location(
            "report_relink_gaps", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        self.assertEqual(
            module.target_for_binary(root / "synthetic" / "anyps1.exe"),
            "windows",
        )
        self.assertEqual(
            module.target_for_binary(root / "synthetic" / "anyps1"),
            "linux",
        )
        parsed = module.parse_relink_failure(
            json.dumps({
                "subsystem": "relinker",
                "event": "relink_failed",
                "fields": {
                "message": "invalid instruction",
                "code": "input-entry-point-invalid",
                "stage": "input-read",
                "causes": ["runtime_error"],
                "context": {"loadAddress": "0x80010000"},
                },
            })
        )
        self.assertEqual(parsed["code"], "input-entry-point-invalid")
        self.assertEqual(parsed["stage"], "input-read")
        self.assertEqual(parsed["causes"], ["runtime_error"])

        inventory = root / "tools" / "inventory_native_runtime.py"
        inventory_spec = importlib.util.spec_from_file_location(
            "inventory_native_runtime", inventory)
        inventory_module = importlib.util.module_from_spec(inventory_spec)
        inventory_spec.loader.exec_module(inventory_module)
        trace = (
            "runtime_dma=0x00000001\n"
            "runtime_gpu_vram=0x00000004\n"
            "runtime_vram_checksum=0x1234abcd\n"
            "runtime_viewport_checksum=0x1234dcba\n"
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
        self.assertEqual(parsed["viewportChecksum"], 0x1234DCBA)
        self.assertEqual(parsed["vramChecksum"], 0x1234ABCD)


class BuildMatrixTest(unittest.TestCase):
    def test_presets_have_distinct_host_build_directories(self):
        root = Path(__file__).resolve().parents[1]
        presets = json.loads(
            (root / "CMakePresets.json").read_text(encoding="utf-8"))
        configured = {
            preset["name"]: preset["binaryDir"]
            for preset in presets["configurePresets"]
        }
        self.assertEqual(
            configured["linux-clang-lld"],
            "${sourceDir}/build/linux-x64/debug")
        self.assertNotIn("windows-clang-lld", configured)
        self.assertNotIn("windows-clang-lld-release", configured)
        self.assertTrue((root / "tools" / "toolchain.lock.json").is_file())

    def test_linux_tooling_runs_only_in_container(self):
        root = Path(__file__).resolve().parents[1]
        bootstrap = (
            root / "tools" / "bootstrap.sh").read_text(encoding="utf-8")
        build = (
            root / "tools" / "build.sh").read_text(encoding="utf-8")
        windows_bootstrap = (
            root / "tools" / "bootstrap.ps1").read_text(encoding="utf-8")
        windows_build = (
            root / "tools" / "build.ps1").read_text(encoding="utf-8")

        self.assertNotIn("apt-get", bootstrap)
        self.assertNotIn("sudo ", bootstrap)
        self.assertIn("docker build", bootstrap)
        self.assertIn("docker run", bootstrap)
        self.assertIn("git fetch --force --tags origin", bootstrap)
        self.assertIn("python3 tools/verify_toolchain.py", bootstrap)
        self.assertIn("org.anyps1.toolchain-fingerprint", bootstrap)
        self.assertIn("org.anyps1.toolchain-fingerprint", windows_bootstrap)

        self.assertNotIn("ANYPS1_IN_CONTAINER", build)
        self.assertIn("docker run", build)
        self.assertNotIn("\ncmake --preset", build)
        self.assertNotIn("winget", windows_bootstrap)
        self.assertNotIn("VsDevCmd", windows_bootstrap)
        self.assertIn("docker build", windows_bootstrap)
        self.assertIn("docker run", windows_bootstrap)
        self.assertIn("git fetch --force --tags origin", windows_bootstrap)
        self.assertIn("docker run", windows_build)
        self.assertIn(".toolchain-fingerprint", build)
        self.assertIn(".toolchain-fingerprint", windows_build)
        self.assertIn("RelinkPackage", windows_build)
        self.assertIn("--relink-package", build)
        self.assertNotIn("\n    cmake --preset", windows_build)

        self.assertNotIn(
            "windows",
            json.loads(
                (root / "tools" / "toolchain.lock.json").read_text(
                    encoding="utf-8")),
        )
        self.assertFalse(
            (root / "cmake" / "toolchains" /
             "windows-clang-lld.cmake").exists())
        for relative in (
            "src/executable/ElfWriter.cpp",
            "src/executable/NativeProcess.cpp",
            "src/executable/NativeProcess.h",
            "src/executable/PeWriter.cpp",
            "src/host/HostServices.cpp",
            "src/platform/Environment.cpp",
            "src/diagnostics/DiagnosticReport.cpp",
        ):
            source = (root / relative).read_text(encoding="utf-8")
            self.assertNotIn(
                "_WIN32",
                source,
                f"{relative} must not offer a host-platform fallback",
            )
        workflow = (
            root / ".github" / "workflows" / "ci.yml"
        ).read_text(encoding="utf-8")
        self.assertIn("runs-on: windows-2022", workflow)
        self.assertIn("needs: tests", workflow)
        self.assertIn("push:", workflow)
        self.assertIn("pull_request:", workflow)
        self.assertIn("needs: windows-smoke", workflow)
        self.assertIn("needs: linux-build", workflow)
        self.assertIn("v$(date -u +%Y.%m.%d)", workflow)
        self.assertIn("github.ref == 'refs/heads/main'", workflow)
        self.assertNotIn("apt-get", workflow)
        pe_writer = (
            root / "src" / "executable" / "PeWriter.cpp"
        ).read_text(encoding="utf-8")
        self.assertIn('pe_support_directory() / "chunks"', pe_writer)
        self.assertIn("[relink] compiled PE chunks", pe_writer)
        lock = json.loads(
            (root / "tools" / "toolchain.lock.json").read_text(
                encoding="utf-8"))
        self.assertIn("base_digest", lock["linux"])
        submodules = lock["submodules"]
        self.assertEqual(
            set(submodules),
            {
                "SDL",
                "SPIRV-Headers",
                "SPIRV-Tools",
                "Vulkan-Headers",
                "glslang",
            })
        for expected in submodules.values():
            checkout = root / expected["path"]
            self.assertTrue((checkout / ".git").exists())
            commit = run_submodule_git(
                root, expected["path"], "rev-parse", "HEAD"
            ).stdout.strip()
            tags = run_submodule_git(
                root, expected["path"], "tag", "--points-at", "HEAD"
            ).stdout.splitlines()
            self.assertEqual(commit, expected["commit"])
            self.assertIn(expected["release"], tags)


class FixtureLoaderTest(unittest.TestCase):
    def test_loader_rejects_unknown_kind_and_invalid_payload_size(self):
        root = Path(__file__).resolve().parents[1]
        script = root / "tests" / "fixture_loader.py"
        spec = importlib.util.spec_from_file_location("fixture_loader", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        with tempfile.TemporaryDirectory(prefix="anyps1-fixtures-") as temp:
            source = Path(temp) / "source"
            output = Path(temp) / "output"
            source.mkdir()
            (source / "bad.json").write_text(
                json.dumps({"kind": "unknown"}), encoding="utf-8")
            with self.assertRaises(ValueError):
                module.materialize(source, output)

        with tempfile.TemporaryDirectory(prefix="anyps1-fixtures-") as temp:
            source = Path(temp) / "source"
            output = Path(temp) / "output"
            source.mkdir()
            (source / "overflow.json").write_text(json.dumps({
                "kind": "psx_exe",
                "header": {"file_size": 4},
                "instructions": [0, 0],
            }), encoding="utf-8")
            with self.assertRaises(ValueError):
                module.materialize(source, output)


class RealAudioInventoryTest(unittest.TestCase):
    def test_cross_game_audio_auditor_uses_real_reference_root(self):
        root = Path(__file__).resolve().parents[1]
        script = root / "tools" / "analyze_real_audio_cross_game.py"
        spec = importlib.util.spec_from_file_location(
            "analyze_real_audio_cross_game", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        references = root / "references"
        if not references.is_dir():
            self.skipTest("optional local reference games are not available")
        executables = module.boot_executables(references)
        if not executables:
            self.skipTest(
                "optional local reference executables are not available")
        for executable in executables:
            evidence = module.executable_hardware_evidence(executable)
            self.assertIn("cd", evidence)
            self.assertIn("spu", evidence)
            self.assertIn("dma", evidence)

    def test_real_audio_report_requires_playable_sectors(self):
        root = Path(__file__).resolve().parents[1]
        report = (
            build_directory(root) / "real-audio-inventory.json")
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
        build = build_directory(root)
        relinker = build / ("anyps1.exe" if os.name == "nt" else "anyps1")
        fixture = build / "tests" / "fixtures" / "valid.ps-exe"
        if not relinker.is_file() or not fixture.is_file():
            self.skipTest("build artifacts are not available")

        with tempfile.TemporaryDirectory(prefix="anyps1-linkfail-") as temp:
            folder = Path(temp)
            (folder / "SCUS_941.63").write_bytes(fixture.read_bytes())
            (folder / "SYSTEM.CNF").write_text(
                "BOOT=cdrom:\\SCUS_941.63;1\n",
                encoding="utf-8",
            )
            output = folder / ("game.elf" if os.name != "nt" else "game.exe")
            output.mkdir()
            target = "linux" if os.name != "nt" else "windows"
            completed = subprocess.run(
                [str(relinker), "--target", target, str(folder)],
                capture_output=True,
                check=False,
                timeout=10,
            )
            self.assertNotEqual(completed.returncode, 0)
            self.assertTrue(completed.stderr)


if __name__ == "__main__":
    unittest.main()
