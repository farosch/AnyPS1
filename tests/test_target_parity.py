import json
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class LoweringInventoryTest(unittest.TestCase):
    def test_linux_windows_lowering_inventory(self):
        fixture_path = (
            ROOT / "tests" / "fixtures" / "json" / "target-parity.json"
        )
        fixture = json.loads(fixture_path.read_text(encoding="utf-8"))

        linux = (
            "\n".join(
                path.read_text(encoding="utf-8")
                for path in sorted(
                    (ROOT / "src" / "lowering" / "linux").rglob("*.cpp")
                )
            )
        )
        windows = "\n".join(
            path.read_text(encoding="utf-8")
            for path in sorted(
                (ROOT / "src" / "lowering" / "windows").glob("*.cpp")
            )
        )

        mips_patterns = {
            "j": ("0x02", "0x02"),
            "jal": ("0x03", "0x03"),
            "beq": ("0x04", "0x04"),
            "bne": ("0x05", "0x05"),
            "blez": ("0x06", "0x06"),
            "bgtz": ("0x07", "0x07"),
            "addiu": ("0x09", "0x09"),
            "slti": ("0x0A", "0x0A"),
            "sltiu": ("0x0B", "0x0B"),
            "andi": ("0x0C", "0x0C"),
            "ori": ("0x0D", "0x0D"),
            "xori": ("0x0E", "0x0E"),
            "lui": ("0x0F", "0x0F"),
            "lb": ("0x20", "0x20"),
            "lh": ("0x21", "0x21"),
            "lw": ("0x23", "0x23"),
            "lbu": ("0x24", "0x24"),
            "lhu": ("0x25", "0x25"),
            "sb": ("0x28", "0x28"),
            "sh": ("0x29", "0x29"),
            "sw": ("0x2B", "0x2B"),
            "addu": ("0x21", "0x21"),
            "subu": ("0x23", "0x23"),
            "and": ("0x24", "0x24"),
            "or": ("0x25", "0x25"),
            "xor": ("0x26", "0x26"),
            "nor": ("0x27", "0x27"),
            "slt": ("0x2A", "0x2A"),
            "sltu": ("0x2B", "0x2B"),
            "sll": ("0x00", "0x00"),
            "srl": ("0x02", "0x02"),
            "sra": ("0x03", "0x03"),
            "jr": ("0x08", "0x08"),
            "jalr": ("0x09", "0x09"),
            "syscall": ("0x0C", "0x0C"),
            "break": ("0x0D", "0x0D"),
        }

        for name in (
            fixture["mips"]["known_special"]
            + fixture["mips"]["known_opcodes"]
        ):
            pattern = mips_patterns[name]
            self.assertIn(
                pattern[0],
                linux,
                f"Linux MIPS lowerer does not contain {name}",
            )
        self.assertIn(
            "NativeLoweringIr",
            windows,
            "Windows MIPS lowering does not use the shared native lowering IR",
        )

        self.assertIn(
            "write_pe_ir",
            windows,
            "Windows lowering must emit through the shared LLD PE backend",
        )
        self.assertIn(
            "build_mips_executable_plan",
            linux,
            "Linux lowering must consume the shared executable plan",
        )
        self.assertIn(
            "build_mips_executable_plan",
            windows,
            "Windows lowering must consume the shared executable plan",
        )
        self.assertNotIn(
            "discover_payload_pointer_targets",
            linux,
            "Linux lowering must not rebuild shared CFG pointer discovery",
        )
        self.assertNotIn(
            "discover_indirect_table_targets",
            linux,
            "Linux lowering must not rebuild shared indirect-table discovery",
        )
        self.assertIn(
            "build_mips_instruction_ir",
            linux,
            "Linux lowering must consume the shared instruction IR",
        )
        shared = (
            ROOT / "src" / "lowering" / "MipsLowerer.cpp"
        ).read_text(encoding="utf-8")
        self.assertIn(
            "leader_dispatch",
            shared,
            "Shared lowering must provide sparse leader dispatch buckets",
        )
        self.assertIn(
            "leader_chunks",
            shared,
            "Shared lowering must provide bounded native emission chunks",
        )
        linux_text = (
            linux
        )
        windows_text = (
            windows
        )
        self.assertIn(
            ".supported",
            windows_text,
            "Windows lowering must consume canonical IR support state",
        )
        self.assertNotIn(
            "is_supported_mips_instruction",
            windows_text,
            "Windows lowering must not maintain a separate support classifier",
        )
        self.assertNotIn(
            "is_supported_mips_instruction",
            linux_text,
            "Linux lowering must not maintain a separate support classifier",
        )
        self.assertIn(
            "mips_is_control_transfer",
            (
                ROOT / "src" / "lowering" / "linux" /
                "MipsLinuxLowerer.cpp"
            ).read_text(encoding="utf-8"),
            "Assembly lowering must use shared control-flow classification",
        )
        self.assertIn(
            "mips_ends_native_block",
            (
                ROOT / "src" / "lowering" / "windows" /
                "MipsWindowsLowerer.cpp"
            ).read_text(encoding="utf-8"),
            "C++ lowering must use shared control-flow classification",
        )
        linux_lowerer = (
            ROOT / "src" / "lowering" / "linux" /
            "MipsLinuxLowerer.cpp"
        ).read_text(encoding="utf-8")
        self.assertIn(
            "if (branch || jump || jr || jalr) {\n"
            "            emit_cycle_service(address);\n"
            "        }",
            linux_lowerer,
            "Linux must service control-transfer instructions like Windows",
        )
        for diagnostic in (
            "unsupported_cop0_word=",
            "unsupported_cop2_word=",
            "unsupported_bios_vector=",
            "unsupported_instruction_pc=",
        ):
            self.assertIn(
                diagnostic,
                windows_text,
                f"Windows runtime must report reached {diagnostic} explicitly",
            )
        self.assertIn(
            "gte_ctrl[31]",
            windows_text,
            "Windows COP2 branches must test the COP2 FLAG control register",
        )
        self.assertIn(
            "testl $0x80000000, gte_ctrl+124(%rip)",
            linux,
            "Linux COP2 branches must test the COP2 FLAG control register",
        )
        self.assertIn(
            "unsupported_instruction_exit:",
            linux_text,
            "Linux runtime must retain explicit unsupported-instruction exit",
        )
        self.assertIn(
            "NativeRuntimeCadence::host_slice_cycles",
            (
                ROOT / "src" / "lowering" / "linux" /
                "MipsLinuxLowerer.cpp"
            ).read_text(encoding="utf-8"),
            "Linux and Windows must share device scheduling cadence",
        )
        self.assertIn(
            "leader_chunks",
            windows_text,
            "Windows lowering must consume bounded leader chunks",
        )
        dma_header = (
            ROOT / "src" / "host" / "GpuDma.h"
        ).read_text(encoding="utf-8")
        self.assertIn(
            "mode == 2u",
            dma_header,
            "GPU DMA lowering must cover linked-list mode",
        )
        self.assertIn(
            "transfer.address >= 0x00200000u",
            dma_header,
            "GPU DMA lowering must reject RAM addresses outside PS1 RAM",
        )
        self.assertIn(
            "dma_channel_source",
            (
                ROOT / "src" / "host" / "DmaRuntime.h"
            ).read_text(encoding="utf-8"),
            "Host DMA state must audit all four channels",
        )
        self.assertIn(
            "dma_interrupt_control",
            (
                ROOT / "src" / "host" / "DmaRuntime.h"
            ).read_text(encoding="utf-8"),
            "Host DMA state must include DICR completion/IRQ state",
        )
        native_media_header = (
            ROOT / "src" / "host" / "NativeMediaRuntime.h"
        ).read_text(encoding="utf-8")
        self.assertIn(
            "NativeSpuRuntimeState : SpuRuntime",
            native_media_header,
            "Linux audio must consume the shared SPU runtime",
        )
        self.assertIn(
            "host/SpuRuntime.h",
            windows_text,
            "Windows audio must compile the shared SPU runtime directly",
        )
        self.assertIn(
            "spu_runtime.write(address,value)",
            windows_text,
            "Windows SPU registers must use shared write semantics",
        )
        self.assertIn(
            "anyps1::mix_spu_runtime(",
            windows_text,
            "Windows audio must use the shared SPU progression helper",
        )
        self.assertIn(
            "host/CdRuntime.h",
            windows_text,
            "Windows CD audio must compile the shared progression helper",
        )
        self.assertIn(
            "accepts_audio_sector",
            (ROOT / "src" / "host" / "CdStatusPort.h").read_text(
                encoding="utf-8"),
            "CD XA filtering must be shared by native runtimes",
        )
        self.assertIn(
            "submit_cd_audio_sector(",
            windows_text,
            "Windows CD audio must use the shared XA filter submission",
        )
        self.assertIn(
            "submit_cd_audio_sector",
            (ROOT / "src" / "host" / "NativeHostRuntime.cpp").read_text(
                encoding="utf-8"),
            "Linux CD audio must use the shared XA filter submission",
        )
        self.assertNotIn(
            "spu_voice_pitch_native",
            windows_text,
            "Windows lowering must not retain a parallel SPU voice state",
        )
        self.assertIn(
            "NativeDmaRuntimeState : DmaRuntime",
            native_media_header,
            "Linux DMA must consume the shared DMA runtime",
        )
        self.assertIn(
            "host/DmaRuntime.h",
            windows_text,
            "Windows DMA must compile the shared DMA runtime directly",
        )
        self.assertIn(
            "dma_runtime.transfer_spu(",
            windows_text,
            "Windows SPU DMA must use shared transfer semantics",
        )
        self.assertIn(
            "dma_runtime.transfer_cd(",
            windows_text,
            "Windows CD DMA must use shared transfer semantics",
        )
        self.assertIn(
            "dma_runtime.transfer_cd(\n"
            "                3u,ram,scratchpad,cd_port",
            windows_text,
            "Windows CD DMA must route scratchpad destinations through "
            "the shared runtime",
        )
        self.assertIn(
            "anyps1_host_loop_mmio_write_scratchpad",
            linux_text,
            "Linux CD DMA must pass both guest memory regions to the host",
        )
        self.assertIn(
            "NativeDeviceSchedulerState : TimerRuntime",
            native_media_header,
            "Linux timers must consume the shared timer runtime",
        )
        self.assertIn(
            "host/TimerRuntime.h",
            windows_text,
            "Windows timers must compile the shared timer runtime directly",
        )
        self.assertNotIn(
            "dma_channel_source_native",
            windows_text,
            "Windows lowering must not retain a parallel DMA channel state",
        )
        self.assertIn(
            "input/PadRuntime.h",
            windows_text,
            "Windows PAD buffers must compile the shared PAD runtime directly",
        )
        self.assertIn(
            "pad_runtime.update(",
            windows_text,
            "Windows BIOS PAD buffers must use shared update semantics",
        )
        self.assertIn(
            "indirect_jump",
            linux_text,
            "Linux lowering must retain sparse indirect dispatch",
        )
        self.assertIn(
            "native_call_expected_ra",
            linux_text,
            "Linux JR $ra lowering must validate native call continuations",
        )
        self.assertNotIn(
            "for (std::uint32_t target : leaders)",
            windows,
            "Windows lowering must not duplicate leader scans per instruction",
        )
        self.assertEqual(
            linux.count('source << "indirect_jump:\\n";'),
            1,
            "Linux indirect dispatch must use one shared leader table",
        )
        self.assertNotIn(
            "for (std::uint32_t leader_target : leaders)",
            linux,
            "Linux lowering must not duplicate leader scans per JR",
        )

        graphics = ROOT / "src" / "gpu" / "Graphics.cpp"
        graphics_text = graphics.read_text(encoding="utf-8")
        renderer_text = (
            ROOT / "src" / "host" / "GpuRenderer.h"
        ).read_text(encoding="utf-8")
        for primitive in fixture["gpu"]["primitives"]:
            enum_names = {
                "polygon": "Polygon",
                "textured-polygon": "TexturedPolygon",
                "sprite": "Sprite",
                "rectangle": "Rectangle",
                "line": "Line",
                "framebuffer": "Framebuffer",
            }
            enum_name = enum_names[primitive]
            self.assertIn(
                enum_name,
                graphics_text,
                f"GPU primitive {primitive} is missing from shared graphics lowering",
            )

        for gp0 in fixture["gpu"]["gp0"]:
            command = int(gp0, 16)
            gpu_source = graphics_text + renderer_text
            if 0x20 <= command <= 0x3F:
                self.assertIn("command >= 0x20u", gpu_source)
                self.assertIn("command <= 0x3fu", gpu_source)
            elif 0x40 <= command <= 0x5F:
                self.assertIn("command >= 0x40u", gpu_source)
                self.assertIn("command <= 0x5fu", gpu_source)
            elif 0x60 <= command <= 0x7F:
                self.assertIn("command >= 0x60u", gpu_source)
                self.assertIn("command <= 0x7fu", gpu_source)
            else:
                self.assertIn(
                    gp0,
                    gpu_source,
                    f"GP0 command {gp0} is missing from shared GPU lowering",
                )
        for gp1 in fixture["gpu"]["gp1"]:
            self.assertIn(
                gp1,
                graphics_text,
                f"GP1 command {gp1} is missing from shared GPU lowering",
            )
        for renderer_feature in (
            "draw_polygon",
            "draw_rectangle",
            "draw_line",
            "texture_texel",
            "texture_depth",
            "draw_mask_check",
        ):
            self.assertIn(
                renderer_feature,
                renderer_text,
                f"Real-time GPU rendering lacks {renderer_feature}",
            )

        linux_text = "\n".join(
            path.read_text(encoding="utf-8")
            for path in sorted(
                (ROOT / "src" / "lowering" / "linux").glob("*.cpp")
            )
        )
        windows_text = "\n".join(
            path.read_text(encoding="utf-8")
            for path in sorted(
                (ROOT / "src" / "lowering" / "windows").glob("*.cpp")
            )
        )
        host_text = "\n".join(
            path.read_text(encoding="utf-8")
            for path in sorted((ROOT / "src" / "host").glob("*.cpp"))
        )
        abi_text = (
            ROOT / "src" / "host" / "NativeHostAbi.cpp"
        ).read_text(encoding="utf-8")
        host_header = "\n".join(
            path.read_text(encoding="utf-8")
            for path in sorted((ROOT / "src" / "host").glob("*.h"))
        )
        self.assertIn(
            "GpuRenderer.h",
            (
                ROOT / "src" / "host" / "NativeMediaRuntime.h"
            ).read_text(encoding="utf-8"),
            "Linux native relinking must use the shared GPU renderer",
        )
        self.assertIn(
            "host/GpuRenderer.h",
            windows_text,
            "Windows native relinking must compile the shared GPU renderer directly",
        )
        self.assertIn(
            "SDL_HINT_RENDER_DRIVER",
            host_text,
            "Linux presentation must require SDL's Vulkan renderer",
        )
        self.assertIn(
            "force_align_arg_pointer",
            abi_text,
            "Linux assembly-to-C host calls must realign the native stack",
        )
        self.assertNotRegex(
            abi_text,
            r"(?m)^(?:int|void|std::uint32_t|std::uint64_t) anyps1_host_loop_",
            "Every native host ABI definition must use aligned calling convention",
        )
        self.assertIn(
            'SDL_SetHint(\\"SDL_RENDER_DRIVER\\",\\"vulkan\\")',
            windows_text,
            "Windows presentation must require SDL's Vulkan renderer",
        )
        self.assertIn(
            "SDL_GetRenderOutputSize(host_renderer_native",
            windows_text,
            "Windows presentation must track the current render-output size",
        )
        self.assertIn(
            "SDL_GetGamepads(&gamepad_count)",
            windows_text,
            "Windows runtime must open SDL gamepads for controller input",
        )
        self.assertIn(
            "SDL_GetGamepadButton",
            windows_text,
            "Windows runtime must poll connected gamepad buttons",
        )
        self.assertIn(
            "native_service_audio(cycles)",
            (ROOT / "src" / "lowering" / "windows" /
             "DevicesAudio.cpp").read_text(encoding="utf-8"),
            "Windows audio must service at wall-clock device cadence",
        )
        self.assertIn(
            "native_ensure_frame_buffers(output_width,output_height)",
            windows_text,
            "Windows framebuffer buffers must resize with guest display changes",
        )
        self.assertIn(
            "gpu_renderer.display_width",
            windows_text,
            "Windows scanout must render the complete guest display mode",
        )
        self.assertIn(
            "float destination[4]",
            windows_text,
            "Windows must let SDL scale the guest framebuffer to the render output",
        )
        self.assertIn(
            "mmio_state[0x70u>>2u]&mmio_state[0x74u>>2u]&1u",
            windows_text,
            "Windows must not present a VBlank before the guest handler runs",
        )
        sdl_host_text = (
            ROOT / "src" / "host" / "SdlHostRuntime.cpp"
        ).read_text(encoding="utf-8")
        self.assertIn(
            "SDL_GetRenderOutputSize(",
            sdl_host_text,
            "Linux desktop framebuffer must query render output dimensions",
        )
        self.assertIn(
            "is_supported_ps1_bios_call",
            host_text,
            "Shared BIOS support must be defined in HostServices",
        )
        self.assertNotIn(
            "if(vector==0xA0u)return 1;",
            windows_text,
            "Windows must not accept every A0 call",
        )
        self.assertIn(
            "emit_ps1_bios_dispatch",
            linux_text,
            "Linux BIOS dispatch must consume the reusable shared helper",
        )
        self.assertIn(
            "is_supported_ps1_bios_call",
            windows_text,
            "Windows BIOS dispatch must consume the shared BIOS catalog",
        )
        self.assertIn(
            "EmitFallback",
            host_header,
            "Reusable BIOS dispatch must emit a complete block with fallback",
        )
        self.assertIn(
            "host/InterruptRuntime.h",
            windows_text,
            "Windows must compile the shared interrupt runtime directly",
        )
        self.assertIn(
            "anyps1_host_loop_plan_interrupt_dispatch",
            linux_text,
            "Linux must consume the shared interrupt dispatch plan",
        )
        self.assertIn(
            "for (std::uint32_t index = 0u; index < 32u; ++index)",
            linux_text,
            "Linux RFE must restore the complete saved register context",
        )
        self.assertIn(
            "interrupt_stack_selected",
            linux_text,
            "Linux IRQ dispatch must avoid overlapping the interrupted stack",
        )
        self.assertIn(
            "anyps1::select_ps1_interrupt_stack",
            windows_text,
            "Windows IRQ dispatch must avoid overlapping the interrupted stack",
        )
        self.assertIn(
            'source << "addq $8, %rsp\\n";',
            linux_text,
            "Linux IRQ dispatch must remove its non-returning trampoline frame",
        )
        self.assertIn(
            'source << "pushq %r10\\n";\n'
            '    source << "call anyps1_host_loop_trace_irq_entry\\n";\n'
            '    source << "popq %r10\\n";',
            linux_text,
            "Linux IRQ dispatch must preserve the saved-stack index",
        )
        self.assertIn(
            "irq_saved_pending_load_valid",
            linux_text,
            "Linux IRQ state must preserve MIPS load-delay scheduling",
        )
        self.assertIn(
            "RuntimeDiagnostics.h",
            (ROOT / "src" / "host" / "NativeHostAbi.cpp").read_text(
                encoding="utf-8"),
            "Linux host traces must use the shared runtime diagnostic schema",
        )
        self.assertIn(
            "schemaVersion",
            windows,
            "Windows runtime traces must emit the shared JSON-lines schema",
        )
        self.assertIn(
            "trace_categories_native",
            windows,
            "Windows diagnostics must support category filtering",
        )
        self.assertIn(
            "native_write_blocker_summary",
            windows,
            "Windows diagnostics must emit a final blocker summary",
        )
        self.assertIn(
            "trace_mmio_addresses_native",
            windows,
            "Windows diagnostics must retain bounded MMIO context",
        )
        self.assertIn(
            "timestamp_ms",
            windows,
            "Windows JSON diagnostics must include correlated timestamps",
        )
        self.assertIn(
            "native_trace_ram_enabled",
            windows,
            "Windows diagnostics must support RAM watch ranges",
        )
        self.assertIn(
            "auto emit_native_call",
            linux_text,
            "Linux native calls must preserve the guest stack pointer",
        )
        self.assertIn(
            "mips_written_register",
            linux_text,
            "Linux load-delay commits must honor same-register writes",
        )
        self.assertIn(
            "bios_dynamic_preserve_indirect",
            linux_text,
            "Linux BIOS tail calls must unwind matching native continuations",
        )
        self.assertIn(
            "anyps1_host_loop_bios_event",
            linux_text,
            "Linux event BIOS calls must use shared event state",
        )
        self.assertIn(
            "BiosEventRuntime",
            windows_text,
            "Windows event BIOS calls must use shared event state",
        )
        self.assertIn(
            'static const unsigned jump_regs[]='
            '{31,29,30,16,17,18,19,20,21,22,23,28};',
            windows_text,
            "HookEntryInt contexts must use the dedicated stack register layout",
        )
        self.assertIn(
            'source << "#include \\"host/GuestFileRuntime.h\\"\\n";',
            windows_text,
            "Windows must use the shared guest file runtime",
        )
        self.assertIn(
            "GuestFileRuntime::normalize_path",
            windows_text,
            "Windows must use shared BIOS/file path semantics",
        )
        self.assertNotIn(
            "const bool cdrom=length>=6u",
            windows_text,
            "Windows must not retain a duplicate guest path parser",
        )
        self.assertIn(
            "NativeRuntimeCore.h",
            windows_text,
            "Windows freestanding runtime must consume shared MMIO/schedule/tracing policy",
        )
        self.assertIn(
            "classify_native_mmio",
            windows_text,
            "Windows must consume shared MMIO routing semantics",
        )
        self.assertIn(
            "for(uint64_t steps=0;!headless_native||steps<1000000000u;++steps)",
            windows_text,
            "Visible Windows runtimes must not terminate at an arbitrary step limit",
        )
        self.assertIn(
            "classify_native_mmio",
            (
                ROOT / "src" / "host" / "NativeMediaRuntime.cpp"
            ).read_text(encoding="utf-8"),
            "Linked native host runtime must consume shared MMIO routing semantics",
        )
        self.assertIn(
            'source << "#include \\"host/BiosServices.cpp\\"\\n";',
            windows_text,
            "Freestanding Windows must compile the shared BIOS call catalog",
        )
        self.assertIn(
            'source << "movb $0, pending_load_valid(%rip)\\n";',
            (ROOT / "src" / "lowering" / "linux" /
             "LinuxRuntimeSource.cpp").read_text(
                encoding="utf-8"),
            "IRQ entry must not commit an interrupted guest load in its handler",
        )
        self.assertIn(
            "anyps1_host_loop_bios_table",
            linux_text,
            "Linux must consume the shared BIOS table runtime",
        )
        self.assertIn(
            "bios_stub_memory",
            linux_text,
            "Linux must back synthetic BIOS function stubs with addressable memory",
        )
        self.assertIn(
            "host/BiosTableRuntime.h",
            windows_text,
            "Windows must compile the shared BIOS table runtime directly",
        )
        self.assertIn(
            'else if (access_size == 2u) source << "andl $0xffff, %esi',
            linux_text,
            "Linux halfword MMIO stores must not retain upper register bits",
        )
        self.assertIn(
            "else if(opcode==0x29u)value&=0xffffu",
            windows_text,
            "Windows halfword MMIO stores must match Linux width semantics",
        )
        self.assertIn(
            "irq_saved_regs:\\n.skip 1088",
            linux_text,
            "Linux IRQ state must support bounded nested callbacks",
        )
        self.assertIn(
            "irq_last_status",
            windows_text,
            "Nested IRQ dispatch must ignore unchanged pending bits",
        )
        self.assertIn(
            "irq_saved_regs[8][32]",
            windows_text,
            "Windows IRQ state must support bounded nested callbacks",
        )
        self.assertIn(
            'movl %r10d, irq_active(%rip)\\n";\n'
            '    source << "testl %r10d, %r10d\\n";',
            linux_text,
            "Linux RFE must not clobber the restored v0 register",
        )
        self.assertIn(
            "movq irq_saved_rsp(,%r10,8), %rsp",
            linux_text,
            "Linux RFE must restore the interrupted native call stack",
        )
        interrupt_runtime = (
            ROOT / "src" / "host" / "InterruptRuntime.h"
        ).read_text(encoding="utf-8")
        self.assertIn(
            "plan_ps1_interrupt_dispatch",
            interrupt_runtime,
            "Interrupt dispatch semantics must have one shared model",
        )
        self.assertNotIn(
            "(cop0[12]&0x401u)!=0x401u",
            windows_text,
            "Windows must not duplicate interrupt eligibility semantics",
        )
        self.assertIn(
            "build_ps1_bios_execution_plan",
            host_text,
            "Shared BIOS execution effects must be defined",
        )
        self.assertIn(
            "InitializeHeap",
            host_header,
            "Heap execution effect must be catalogued",
        )
        self.assertIn(
            "RestoreException",
            host_header,
            "Exception restoration effect must be catalogued",
        )
        self.assertNotIn(
            "for (std::uint32_t function = 0u; function <= 0xFFu",
            linux_text,
            "Linux must not maintain direct BIOS function loops",
        )
        for vector_name in fixture["bios"]:
            self.assertIn(
                {"a0": "0xA0u", "b0": "0xB0u", "c0": "0xC0u"}[vector_name],
                linux_text,
                f"Linux BIOS parity fixture is missing vector {vector_name}",
            )
        for entry in fixture["bios_semantics"]["implemented"]:
            vector = {"a0": 0xA0, "b0": 0xB0, "c0": 0xC0}[entry["vector"]]
            function = int(entry["function"], 16)
            self.assertIn(
                "describe_ps1_bios_call",
                host_text,
                "Shared BIOS semantic descriptions must be available",
            )
        self.assertEqual(
            fixture["dma"],
            ["0", "1", "2", "3"],
            "DMA audit fixture must cover channels 0 through 3",
        )


if __name__ == "__main__":
    unittest.main()
