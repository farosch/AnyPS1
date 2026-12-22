#include "lowering/windows/WindowsRuntimeSourceInternal.h"

#include "format/PsExe.h"
#include "lowering/MipsLowerer.h"
#include "lowering/MipsLoweringSupport.h"
#include "lowering/NativeLoweringCommon.h"

#include <cstdint>
#include <iomanip>
#include <string>
#include <vector>

namespace anyps1 {

void emit_windows_runtime_prelude_and_package_media(
    std::ostringstream& source,
    const MipsExecutablePlan& plan,
    const std::vector<unsigned char>& data,
    const std::string& diagnostics)
{
    const auto escape_cpp_string = [](const std::string& value) {
        std::string output;
        for (const unsigned char character : value) {
            if (character == '\\' || character == '"') {
                output.push_back('\\');
                output.push_back(static_cast<char>(character));
            } else if (character == '\n') {
                output += "\\n";
            } else if (character == '\r') {
                output += "\\r";
            } else if (character == '\t') {
                output += "\\t";
            } else {
                output.push_back(static_cast<char>(character));
            }
        }
        return output;
    };
    const std::vector<WatchedRamRange> trace_ram_ranges =
        watched_ram_ranges();

    source << "#include <stddef.h>\n";
    source << "#include <stdint.h>\n";
    source << "#include \"diagnostics/StructuredLog.h\"\n";
    source << "extern \"C\" void anyps1_host_loop_trace_guest_call(uint32_t,uint32_t,uint32_t);\n";
    source << "extern \"C\" void anyps1_host_loop_trace_guest_return(uint32_t,uint32_t);\n";
    source << "#ifdef _WIN32\n";
    source << "extern \"C\" __declspec(dllimport) void* __stdcall GetStdHandle(unsigned long);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall WriteFile(void*, const void*, unsigned long, uint32_t*, void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall ReadFile(void*, void*, unsigned long, uint32_t*, void*);\n";
    source << "extern \"C\" __declspec(dllimport) void* __stdcall CreateFileA(const char*, unsigned long, unsigned long, void*, unsigned long, unsigned long, void*);\n";
    source << "extern \"C\" __declspec(dllimport) unsigned long __stdcall SetFilePointer(void*, long, long*, unsigned long);\n";
    source << "extern \"C\" __declspec(dllimport) unsigned long __stdcall GetEnvironmentVariableA(const char*,char*,unsigned long);\n";
    source << "extern \"C\" __declspec(dllimport) const char* __stdcall GetCommandLineA();\n";
    source << "extern \"C\" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void*,char*,unsigned long);\n";
    source << "extern \"C\" __declspec(dllimport) uint32_t __stdcall GetFileSize(void*,uint32_t*);\n";
    source << "extern \"C\" __declspec(dllimport) unsigned long __stdcall GetLastError();\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall CloseHandle(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall MoveFileExA(const char*,const char*,unsigned long);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall DeleteFileA(const char*);\n";
    source << "extern \"C\" __declspec(dllimport) void __stdcall ExitProcess(unsigned int);\n";
    source << "void native_exit(unsigned int code);\n";
    source << "extern \"C\" __declspec(dllimport) uint64_t __stdcall SDL_GetTicks(void);\n";
    source << "#endif\n";
    source << "extern \"C\" void* memcpy(void*,const void*,size_t);\n";
    source << "extern \"C\" void* memset(void*,int,size_t);\n";
    source << "extern \"C\" int memcmp(const void*,const void*,size_t);\n";
    source << "#ifndef _DLL\n";
    source << "extern \"C\" void* memcpy(void* destination, const void* source, size_t size) {\n";
    source << "unsigned char* dst=(unsigned char*)destination;\n";
    source << "const unsigned char* src=(const unsigned char*)source;\n";
    source << "for(size_t i=0;i<size;++i) dst[i]=src[i];\n";
    source << "return destination;\n}\n";
    source << "extern \"C\" void* memset(void* destination, int value, size_t size) {\n";
    source << "unsigned char* dst=(unsigned char*)destination;\n";
    source << "for(size_t i=0;i<size;++i) dst[i]=(unsigned char)value;\n";
    source << "return destination;\n}\n";
    source << "extern \"C\" int memcmp(const void* left,const void* right,size_t size) {\n";
    source << "const unsigned char* a=(const unsigned char*)left;\n";
    source << "const unsigned char* b=(const unsigned char*)right;\n";
    source << "for(size_t i=0;i<size;++i)if(a[i]!=b[i])return a[i]<b[i]?-1:1;\n";
    source << "return 0;\n}\n";
    source << "#endif\n";
    source << "#include \"lowering/GteRuntime.cpp\"\n";
    source << "#include \"host/SpuRuntime.h\"\n"
           << "static anyps1::SpuRuntime spu_runtime;\n";
    source << "#include \"audio/XaAdpcm.h\"\n";
    source << "#include \"host/TimerRuntime.h\"\n"
           << "static anyps1::TimerRuntime timer_runtime;\n";
    source << "#include \"input/PadRuntime.h\"\n"
           << "static anyps1::PadRuntime pad_runtime;\n";
    source << "#include \"input/ScriptedInput.h\"\n";
    source << "static const char diagnostics[] = {";
    for (unsigned char byte : diagnostics) {
        source << static_cast<unsigned int>(byte) << ",";
    }
    source << "0};\n";
    source << "uint32_t regs[32];\n";
    source << "uint32_t gte_data[32];\n";
    source << "uint32_t gte_ctrl[32];\n";
    source << "uint32_t cop0[32];\n";
    source << "uint32_t cop3_data[32];\n";
    source << "uint32_t fregs[32];\n";
    source << "uint32_t fpcsr;\n";
    source << "extern \"C\" int _fltused=0;\n";
    source << "uint32_t ram[524288];\n";
    source << "uint8_t bios_stub_memory[0x10000];\n";
    source << "uint32_t scratchpad[256];\n";
    source << "uint32_t mmio_state[1024];\n";
    source << "uint32_t native_pending_load_valid;\n";
    source << "uint32_t native_pending_load_register;\n";
    source << "uint32_t native_pending_load_value;\n";
    source << "static uint32_t native_previous_load_valid;\n";
    source << "static uint32_t native_previous_load_register;\n";
    source << "static uint32_t native_previous_load_value;\n";
    source << "void native_begin_instruction(void){native_previous_load_valid=native_pending_load_valid;native_previous_load_register=native_pending_load_register;native_previous_load_value=native_pending_load_value;native_pending_load_valid=0u;}\n";
    source << "void native_schedule_load(uint32_t reg,uint32_t value){if(!reg)return;native_pending_load_valid=1u;native_pending_load_register=reg;native_pending_load_value=value;}\n";
    source << "void native_finish_instruction(uint32_t written_register){if(native_previous_load_valid&&native_previous_load_register!=written_register&&native_previous_load_register<32u)regs[native_previous_load_register]=native_previous_load_value;native_previous_load_valid=0u;regs[0]=0u;}\n";
    source << "void native_commit_previous_load_before_delay_slot(void){if(native_previous_load_valid&&native_previous_load_register<32u)regs[native_previous_load_register]=native_previous_load_value;native_previous_load_valid=0u;}\n";
    source << "uint32_t controller_state_native=0xFFFFFFFFu;\n";
    source << "uint32_t scripted_controller_frames_native;\n";
    source << "uint32_t scripted_cross_native;\n";
    source << "uint32_t gpu_counter_native;\n";
    source << "uint32_t gpu_vram_write_count_native;\n";
    source << "uint32_t gpu_dma_block_words_native;\n";
    source << "uint32_t gpu_dma_linked_nodes_native;\n";
    source << "uint32_t native_presented_vblank;\n";
    source << "uint32_t runtime_vram_nonzero_native;\n";
    source << "uint32_t runtime_vram_checksum_native;\n";
    source << "uint32_t cd_counter_native;\n";
    source << "uint32_t cd_last_write_address_native;\n";
    source << "uint32_t cd_last_write_value_native;\n";
    source << "uint32_t cd_last_write_pc_native;\n";
    source << "uint32_t native_frame_dirty;\n";
    source << "uint32_t gpu_snapshot_ready_native;\n";
    source << "uint32_t spu_counter_native;\n";
    source << "uint32_t force_cd_audio_native;\n";
    source << "uint32_t cd_last_file_native;\n";
    source << "uint32_t cd_last_channel_native;\n";
    source << "uint32_t cd_last_coding_native;\n";
    source << "uint32_t cd_last_mode_native;\n";
    source << "uint32_t cd_last_submode_native;\n";
    source << "uint32_t cd_last_audio_track_native;\n";
    source << "uint32_t runtime_audio_sector_native=0xffffffffu;\n";
    source << "int16_t runtime_audio_interleaved_native[2048];\n";
    source << "const uint32_t trace_ram_start_native[]={";
    if (trace_ram_ranges.empty()) source << "0u";
    for (std::size_t index = 0u; index < trace_ram_ranges.size(); ++index) {
        if (index != 0u) source << ",";
        source << "0x" << std::hex << trace_ram_ranges[index].first
               << std::dec << "u";
    }
    source << "};\n";
    source << "const uint32_t trace_ram_end_native[]={";
    if (trace_ram_ranges.empty()) source << "0u";
    for (std::size_t index = 0u; index < trace_ram_ranges.size(); ++index) {
        if (index != 0u) source << ",";
        source << "0x" << std::hex << trace_ram_ranges[index].last
               << std::dec << "u";
    }
    source << "};\n";
    source << "static bool native_trace_ram_enabled(uint32_t address){for(uint32_t index=0;index<"
           << trace_ram_ranges.size()
           << "u;++index)if(address>=trace_ram_start_native[index]&&address<=trace_ram_end_native[index])return true;return false;}\n";
    source << "uint32_t trace_ram_last_value_native;\n";
    source << "uint32_t trace_ram_value_seen_native;\n";
    source << "void* native_file_handles[256];\n";
    source << "uint32_t hi_value;\n";
    source << "uint32_t lo_value;\n";
    source << "uint32_t bios_random_seed_native=1u;\n";
    source << "uint32_t native_frame_counter;\n";
    source << "bool headless_native;\n";
    source << "uint32_t trace_jumps_native;\n";
    source << "uint32_t trace_cd_native;\n";
    source << "uint32_t trace_gpu_native;\n";
    source << "uint32_t trace_mmio_native;\n";
    source << "uint32_t trace_irq_native;\n";
    source << "uint32_t trace_timer_native;\n";
    source << "uint32_t trace_spu_native;\n";
    source << "uint32_t trace_input_native;\n";
    source << "uint32_t trace_bios_events_native;\n";
    source << "uint32_t trace_json_native;\n";
    source << "uint32_t trace_limit_native;\n";
    source << "uint32_t trace_sample_native=1u;\n";
    source << "uint32_t trace_event_count_native;\n";
    source << "uint32_t trace_observed_event_count_native;\n";
    source << "uint32_t trace_error_only_native;\n";
    source << "uint32_t trace_blocker_only_native;\n";
    source << "uint64_t trace_sequence_native;\n";
    source << "uint32_t trace_last_error_pc_native;\n";
    source << "uint32_t trace_summary_native;\n";
    source << "char trace_categories_native[256];\n";
    source << "char trace_file_path_native[1024];\n";
    source << "char command_line_native[8192];\n";
    source << "char* argv_native[64];\n";
    source << "void* trace_file_native;\n";
    source << "uint32_t trace_recent_pcs_native[64];\n";
    source << "uint32_t trace_recent_pc_count_native;\n";
    source << "uint32_t trace_recent_pc_index_native;\n";
    source << "uint32_t trace_mmio_addresses_native[16];\n";
    source << "uint32_t trace_mmio_before_native[16];\n";
    source << "uint32_t trace_mmio_after_native[16];\n";
    source << "uint32_t trace_mmio_status_native[16];\n";
    source << "uint32_t trace_mmio_index_native;\n";
    source << "uint32_t trace_mmio_count_native;\n";
    source << "static int native_present_frame(void);\n";
    source << "uint32_t native_changed_frames, native_previous_checksum;\n";
    source << "uint32_t* gpu_frame_native;\n";
    source << "uint32_t* gpu_previous_frame_native;\n";
    source << "uint64_t gpu_frame_pixels_native;\n";
    source << "uint32_t gpu_previous_frame_valid_native;\n";
    source << "uint16_t gpu_vram_native[524288];\n";
    source << "uint32_t gpu_draw_x1_native;\n";
    source << "uint32_t gpu_draw_y1_native;\n";
    source << "uint32_t gpu_draw_x2_native;\n";
    source << "uint32_t gpu_draw_y2_native;\n";
    source << "uint32_t gpu_display_x_native;\n";
    source << "uint32_t gpu_display_y_native;\n";
    source << "uint32_t gpu_display_width_native;\n";
    source << "uint32_t gpu_display_height_native;\n";
    source << "uint32_t gpu_gp0_mode_native;\n";
    source << "uint32_t gpu_gp0_x_native;\n";
    source << "uint32_t gpu_gp0_y_native;\n";
    source << "uint32_t gpu_gp0_width_native;\n";
    source << "uint32_t gpu_gp0_height_native;\n";
    source << "uint32_t gpu_gp0_color_native;\n";
    source << "uint32_t gpu_polygon_step_native;\n";
    source << "uint32_t gpu_polygon_x0_native;\n";
    source << "uint32_t gpu_polygon_y0_native;\n";
    source << "uint32_t gpu_polygon_x1_native;\n";
    source << "uint32_t gpu_polygon_y1_native;\n";
    source << "uint32_t gpu_vram_pending_x_native;\n";
    source << "uint32_t gpu_vram_pending_y_native;\n";
    source << "uint32_t gpu_read_x_native;\n";
    source << "uint32_t gpu_read_y_native;\n";
    source << "uint32_t gpu_read_width_native;\n";
    source << "uint32_t gpu_read_height_native;\n";
    source << "uint32_t gpu_read_cursor_native;\n";
    source << "#include \"host/GpuUpload.h\"\n"
           << "static anyps1::GpuUpload gpu_upload;\n";
    source << "uint32_t dma_source_native;\n";
    source << "uint32_t dma_count_native;\n";
    source << "uint32_t dma_bcr_native;\n";
    source << "uint32_t dma_chcr_native;\n";
    source << "uint32_t pc;\n";
    source << "uint32_t next_pc;\n";
    source << "uint32_t pending_target;\n";
    source << "uint32_t delay_remaining;\n";
    source << "uint32_t native_call_ra[256];\n";
    source << "uint32_t native_call_sp[256];\n";
    source << "uint32_t native_call_depth;\n";
    source << "uint32_t diagnostic_call_pc[256];\n";
    source << "uint32_t diagnostic_call_target[256];\n";
    source << "uint32_t diagnostic_call_ra[256];\n";
    source << "uint32_t diagnostic_call_depth;\n";
    source << "uint32_t diagnostic_call_completed;\n";
    source << "uint32_t diagnostic_return_unmatched;\n";
    source << "uint32_t diagnostic_return_mismatch;\n";
    source << "uint32_t diagnostic_call_truncated;\n";
    source << "uint32_t diagnostic_call_dropped;\n";
    source << "extern \"C\" void anyps1_host_loop_trace_guest_call(uint32_t guest_pc,uint32_t target,uint32_t return_address){\n";
    source << "if(diagnostic_call_depth<256u){uint32_t index=diagnostic_call_depth++;diagnostic_call_pc[index]=guest_pc;diagnostic_call_target[index]=target;diagnostic_call_ra[index]=return_address;}else{++diagnostic_call_truncated;++diagnostic_call_dropped;}}\n";
    source << "extern \"C\" void anyps1_host_loop_trace_guest_return(uint32_t guest_pc,uint32_t target){\n";
    source << "(void)guest_pc;if(diagnostic_call_depth==0u){if(diagnostic_call_dropped)--diagnostic_call_dropped;else ++diagnostic_return_unmatched;return;}uint32_t index=diagnostic_call_depth-1u;if(diagnostic_call_ra[index]!=target){++diagnostic_return_mismatch;return;}--diagnostic_call_depth;++diagnostic_call_completed;}\n";
    source << "uint32_t trace_source_pc;\n";
    source << "uint32_t trace_target_register;\n";
    source << "uint32_t trace_target_value;\n";
    source << "uint32_t trace_stack_depth;\n";
    source << "static uint32_t payload[] = {";
    bool payload_first = true;
    for (std::uint32_t offset = 0; offset < plan.file_size; offset += 4u) {
        if (!payload_first) source << ",";
        payload_first = false;
        const std::uint32_t word =
            read_psx32(data, PSX_HEADER_SIZE + offset);
        source << "0x" << std::hex << std::setfill('0') << std::setw(8)
               << word << std::dec;
    }
    source << "};\n";
    source << R"(static bool native_contains(const char* text,const char* needle){
        if(!text||!needle||!needle[0])return false;
        unsigned needle_length=0;while(needle[needle_length])++needle_length;
        for(unsigned index=0;text[index];++index){
            unsigned match=0;while(match<needle_length&&text[index+match]&&text[index+match]==needle[match])++match;
            if(match==needle_length)return true;
        }
        return false;
    }
    static const char* native_trace_category(const char* prefix){
        if(native_contains(prefix,"blocker"))return "state";
        if(native_contains(prefix,"irq"))return "irq";
        if(native_contains(prefix,"timer"))return "timer";
        if(native_contains(prefix,"dma"))return "dma";
        if(native_contains(prefix,"gap")||
           native_contains(prefix,"unsupported")||
           native_contains(prefix,"fault")||
           native_contains(prefix,"error")||
           native_contains(prefix,"invalid")||
           native_contains(prefix,"undispatched")||
           native_contains(prefix,"unaligned")||
           native_contains(prefix,"break")||
           native_contains(prefix,"cop_load")||
           native_contains(prefix,"cop_store"))return "error";
        if(native_contains(prefix,"cd"))return "cd";
        if(native_contains(prefix,"bios"))return "bios";
        if(native_contains(prefix,"gpu")||native_contains(prefix,"vram"))return "gpu";
        if(native_contains(prefix,"spu")||native_contains(prefix,"audio"))return "spu";
        if(native_contains(prefix,"pad")||native_contains(prefix,"input"))return "pad";
        if(native_contains(prefix,"file"))return "file";
        if(native_contains(prefix,"ram")||native_contains(prefix,"memory"))return "ram";
        if(native_contains(prefix,"pc")||native_contains(prefix,"jump")||native_contains(prefix,"jalr"))return "cfg";
        return "state";
    }
    static bool native_trace_enabled(const char* prefix){
        const Anyps1LogLevel level=
            native_trace_category(prefix)[0]=='e'?ANYPS1_LOG_ERROR:
            (native_contains(prefix,"blocker")||
             native_contains(prefix,"milestone"))?ANYPS1_LOG_WARNING:
            ANYPS1_LOG_TRACE;
        if(trace_summary_native)return true;
        return anyps1_log_enabled(native_trace_category(prefix),level)!=0;
    }
    extern "C" void write_windows_trace(const char* prefix,uint32_t value){
        if(!trace_jumps_native&&prefix[0]=='j'&&((prefix[1]=='r'&&prefix[2]=='_')||(prefix[1]=='a'&&prefix[2]=='l'&&prefix[3]=='r'&&prefix[4]=='_')))return;
        if(prefix[0]=='r'&&prefix[1]=='u'&&prefix[2]=='n'&&prefix[3]=='t'&&prefix[4]=='i'&&prefix[5]=='m'&&prefix[6]=='e'&&prefix[7]=='_'&&prefix[8]=='p'&&prefix[9]=='c'){
            trace_recent_pcs_native[trace_recent_pc_index_native]=value;
            trace_recent_pc_index_native=(trace_recent_pc_index_native+1u)&63u;
            if(trace_recent_pc_count_native<64u)++trace_recent_pc_count_native;
            for(uint32_t length=2u;length<=16u;length*=2u){
                if(trace_recent_pc_count_native<length*2u)continue;
                bool matches=true;
                for(uint32_t index=0;index<length;++index){
                    uint32_t recent=(trace_recent_pc_index_native+64u-length+index)&63u;
                    uint32_t prior=(trace_recent_pc_index_native+64u-length*2u+index)&63u;
                    if(trace_recent_pcs_native[recent]!=trace_recent_pcs_native[prior]){
                        matches=false;break;
                    }
                }
                if(matches){
                    write_windows_trace("runtime_blocker_short_loop=",length);
                    break;
                }
            }
        }
        if(!native_trace_enabled(prefix))return;
        ++trace_observed_event_count_native;
        if(native_trace_category(prefix)[0]!='e'&&
           trace_observed_event_count_native%trace_sample_native)return;
        ++trace_event_count_native;
        ++trace_sequence_native;
        if(native_trace_category(prefix)[0]=='e')trace_last_error_pc_native=pc;
        char text[256];uint32_t position=0;
        if(trace_json_native){
            const char* category=native_trace_category(prefix);
            const char* level=category[0]=='e'?"error":(native_contains(prefix,"blocker")||native_contains(prefix,"milestone"))?"blocker":"event";
            const char* pieces[]={"{\"schemaVersion\":1,\"category\":\"",category,"\",\"level\":\"",level,"\",\"event\":\"",prefix,"\",\"sequence\":"};
            for(unsigned p=0;p<sizeof(pieces)/sizeof(pieces[0]);++p)for(unsigned i=0;pieces[p][i]&&position+1u<sizeof(text);++i)text[position++]=pieces[p][i];
            uint64_t sequence=trace_sequence_native;char sequence_digits[20];uint32_t sequence_count=0;
            do{sequence_digits[sequence_count++]=(char)('0'+sequence%10u);sequence/=10u;}while(sequence);
            while(sequence_count&&position+1u<sizeof(text))text[position++]=sequence_digits[--sequence_count];
            const char* timestamp_marker=",\"timestamp_ms\":";
            for(unsigned i=0;timestamp_marker[i]&&position+1u<sizeof(text);++i)text[position++]=timestamp_marker[i];
            uint64_t timestamp=SDL_GetTicks();char timestamp_digits[20];uint32_t timestamp_count=0;
            do{timestamp_digits[timestamp_count++]=(char)('0'+timestamp%10u);timestamp/=10u;}while(timestamp);
            while(timestamp_count&&position+1u<sizeof(text))text[position++]=timestamp_digits[--timestamp_count];
            const char* pc_marker=",\"guest_pc\":\"0x";
            for(unsigned i=0;pc_marker[i]&&position+1u<sizeof(text);++i)text[position++]=pc_marker[i];
            for(int shift=28;shift>=0;shift-=4){uint32_t digit=(pc>>shift)&15u;text[position++]=(char)(digit<10u?'0'+digit:'a'+digit-10u);}
            const char* value_marker="\",\"value\":\"0x";
            for(unsigned i=0;value_marker[i]&&position+1u<sizeof(text);++i)text[position++]=value_marker[i];
        }else{
            while(prefix[position]){text[position]=prefix[position];++position;}
            text[position++]='0';text[position++]='x';
        }
        for(int shift=28;shift>=0;shift-=4){uint32_t digit=(value>>shift)&15u;text[position++]=(char)(digit<10u?'0'+digit:'a'+digit-10u);}
        if(trace_json_native){text[position++]='"';text[position++]='}';}
        text[position]=0;
        const char* category=native_trace_category(prefix);
        const Anyps1LogLevel level=category[0]=='e'?ANYPS1_LOG_ERROR:
            (native_contains(prefix,"blocker")||
             native_contains(prefix,"milestone"))?ANYPS1_LOG_WARNING:
            ANYPS1_LOG_TRACE;
        anyps1_log_record(category,level,prefix,text,0);
        if(native_trace_category(prefix)[0]=='e'&&!native_contains(prefix,"recent_pc")){
            const uint32_t start=(trace_recent_pc_index_native+64u-trace_recent_pc_count_native)&63u;
            for(uint32_t index=0;index<trace_recent_pc_count_native;++index)
                write_windows_trace("runtime_error_recent_pc=",trace_recent_pcs_native[(start+index)&63u]);
        }
    }
)";
    source << "#include \"host/CdStatusPort.h\"\n"
           << "static anyps1::CdStatusPort cd_port;\n";
    source << "#include \"host/DmaRuntime.h\"\n"
           << "static anyps1::DmaRuntime dma_runtime;\n";
    source << "#include \"host/InterruptRuntime.h\"\n";
    source << "#include \"host/BiosTableRuntime.h\"\n"
           << "static anyps1::BiosTableRuntime bios_tables;\n";
    source << "#include \"host/BiosEventRuntime.h\"\n"
           << "static anyps1::BiosEventRuntime bios_events;\n";
    source << "#include \"host/HostTiming.h\"\n";
    source << "#include \"host/DiscLocator.h\"\n";
    source << "#include \"host/CdRuntime.h\"\n";
    source << "#include \"host/DeviceRuntime.h\"\n";
    source << "#include \"host/GuestFileRuntime.h\"\n";
    source << "#include \"host/GuestMemoryRuntime.h\"\n";
    source << "#include \"host/NativeRuntimeCore.h\"\n";
    source << "#include \"host/BiosServices.cpp\"\n";
    source << R"(static bool module_disc_path(char* path,unsigned capacity,const char* package_prefix,const char* relative_file){
        unsigned n=GetModuleFileNameA(0,path,capacity);
        if(!n||n>=capacity)return false;
        while(n&&path[n-1]!='\\'&&path[n-1]!='/')--n;
        unsigned prefix_length=0;
        while(package_prefix[prefix_length])++prefix_length;
        unsigned relative_length=0;
        while(relative_file[relative_length])++relative_length;
        if(n+prefix_length+relative_length+32u>=capacity)return false;
        memcpy(path+n,package_prefix,prefix_length);n+=prefix_length;
        unsigned disc=1;
        char selected[16];
        unsigned selected_length=GetEnvironmentVariableA("ANYPS1_DISC_NUMBER",selected,sizeof(selected));
        if(selected_length&&selected_length<sizeof(selected)){
            unsigned parsed=0,index=0;
            for(;index<selected_length&&selected[index]>='0'&&selected[index]<='9';++index)parsed=parsed*10u+(selected[index]-'0');
            if(index==selected_length&&parsed)disc=parsed;
        }
        const char* disc_prefix="disc";
        for(unsigned index=0;disc_prefix[index];++index)path[n++]=disc_prefix[index];
        char digits[16];unsigned count=0;
        do{digits[count++]=(char)('0'+disc%10u);disc/=10u;}while(disc);
        while(count)path[n++]=digits[--count];
        path[n++]='\\';
        const char* leaf=relative_file;
        while(*leaf)path[n++]=*leaf++;
        path[n]=0;
        return true;
    }
)";
    source << R"(static char cd_manifest_native[262144];
    static char cd_package_root_native[1024];
    static anyps1::DiscLocatorExtent cd_locator_extents_native[4096];
    static uint32_t cd_locator_count_native;
    static void native_package_directory(const char* manifest_path){
        unsigned length=0;
        while(manifest_path[length]&&length+1u<sizeof(cd_package_root_native)){
            cd_package_root_native[length]=manifest_path[length];++length;
        }
        cd_package_root_native[length]=0;
        while(length&&cd_package_root_native[length-1]!='\\'&&cd_package_root_native[length-1]!='/')
            --length;
        cd_package_root_native[length]=0;
    }
    static void native_parse_locator(unsigned size){
        cd_locator_count_native=0;
        uint64_t sector_count=0;
        char parse_error[160];
        if(!anyps1::parse_disc_locator(
               cd_manifest_native,size,
               [&](const anyps1::DiscLocatorExtent& extent){
                   if(cd_locator_count_native>=4096u)return false;
                   cd_locator_extents_native[cd_locator_count_native++]=extent;
                   return true;
               },
               sector_count,parse_error,sizeof(parse_error))){
            cd_locator_count_native=0;
            write_windows_trace("cd_locator_parse_failed=",sector_count);
        }
    }
    static bool native_locator_audio(unsigned lba){
        for(uint32_t index=0;index<cd_locator_count_native;++index){
            const anyps1::DiscLocatorExtent& extent=
                cd_locator_extents_native[index];
            if(lba>=extent.start_lba&&
               lba<extent.start_lba+extent.sector_count)
                return extent.audio;
        }
        return false;
    }
    static bool read_cd_sector(unsigned lba,unsigned char* data,unsigned size){
        if(cd_locator_count_native==0u||size!=2048u&&size!=2340u&&size!=2352u)
            return false;
        anyps1::DiscLocatorExtent* extent=0;
        for(uint32_t index=0;index<cd_locator_count_native;++index){
            if(lba>=cd_locator_extents_native[index].start_lba&&
               lba<cd_locator_extents_native[index].start_lba+
                    cd_locator_extents_native[index].sector_count){
                extent=&cd_locator_extents_native[index];break;
            }
        }
        if(!extent){write_windows_trace("cd_track_locator_missing_lba=",lba);return false;}
        const uint64_t relative=lba-extent->start_lba;
        uint8_t raw_sector[2352]{};
        char path[1536];
        void* source=(void*)-1;
        const char* prefixes[]={ "game.anyps1\\","" };
        for(uint32_t layout=0;layout<2u;++layout){
            if(module_disc_path(path,sizeof(path),prefixes[layout],extent->source)){
                source=CreateFileA(path,0x80000000u,1,0,3,0x80,0);
                if(source!=(void*)-1)break;
            }
        }
        if(source==(void*)-1){
            anyps1_log_record(
                "cd",ANYPS1_LOG_ERROR,
                "locator_source_open_failed",path,0);
            write_windows_trace("cd_track_open_failed_lba=",lba);
            return false;
        }
        uint32_t count=0;
        const uint64_t source_offset=extent->source_offset+
            relative*(extent->file_backed?extent->payload_size:2352u);
        long high=(long)(source_offset>>32u);
        const bool source_ok=
            SetFilePointer(source,(long)(uint32_t)source_offset,&high,0)==
                (uint32_t)source_offset&&
            high==(long)(source_offset>>32u)&&
            ReadFile(source,
                extent->file_backed?
                    raw_sector+extent->payload_offset:raw_sector,
                extent->file_backed?extent->payload_size:2352u,
                &count,0)&&
            count==(extent->file_backed?extent->payload_size:2352u);
        if(!source_ok){CloseHandle(source);write_windows_trace("cd_track_read_failed_lba=",lba);return false;}
        CloseHandle(source);
        if(extent->file_backed){
            void* overhead=(void*)-1;
            for(uint32_t layout=0;layout<2u;++layout){
                if(module_disc_path(path,sizeof(path),prefixes[layout],extent->overhead)){
                    overhead=CreateFileA(path,0x80000000u,1,0,3,0x80,0);
                    if(overhead!=(void*)-1)break;
                }
            }
            if(overhead==(void*)-1){write_windows_trace("cd_track_overhead_open_failed_lba=",lba);return false;}
            const uint64_t overhead_offset=extent->overhead_offset+
                relative*extent->overhead_stride;
            high=(long)(overhead_offset>>32u);
            const bool overhead_ok=
                SetFilePointer(overhead,(long)(uint32_t)overhead_offset,&high,0)==
                    (uint32_t)overhead_offset&&
                high==(long)(overhead_offset>>32u)&&
                ReadFile(overhead,raw_sector,extent->payload_offset,&count,0)&&
                count==extent->payload_offset&&
                ReadFile(overhead,raw_sector+extent->payload_offset+
                    extent->payload_size,extent->overhead_stride-
                    extent->payload_offset,&count,0)&&
                count==extent->overhead_stride-extent->payload_offset;
            CloseHandle(overhead);
            if(!overhead_ok){write_windows_trace("cd_track_overhead_read_failed_lba=",lba);return false;}
        }
        const bool raw_sync=raw_sector[0]==0u&&raw_sector[11]==0u;
        cd_last_audio_track_native=native_locator_audio(lba);
        cd_port.next_sector_audio=cd_last_audio_track_native;
        if(raw_sync){
            cd_last_file_native=raw_sector[16];
            cd_last_channel_native=raw_sector[17];
            cd_last_mode_native=raw_sector[15];
            cd_last_submode_native=raw_sector[18];
            cd_last_coding_native=raw_sector[19];
        }else{
            cd_last_file_native=cd_last_channel_native=cd_last_mode_native=
                cd_last_submode_native=cd_last_coding_native=0u;
        }
        anyps1::copy_disc_sector_view(raw_sector,data,size);
        return true;
    }
    static uint8_t disc_validation_sector[2352];
static anyps1::XaDecoderState xa_decoder_native;
static anyps1::XaResamplerState xa_resampler_native;
static uint32_t queue_native_cd_audio(){
    if(!cd_port.audio_sector_pending||runtime_audio_sector_native==cd_port.next_lba)return 0;
    runtime_audio_sector_native=cd_port.next_lba;
    static int16_t left[4704]{},right[4704]{};
    if(force_cd_audio_native){write_windows_trace("runtime_audio_mode=",cd_last_mode_native);write_windows_trace("runtime_audio_submode=",cd_last_submode_native);write_windows_trace("runtime_audio_coding=",cd_last_coding_native);}
    if(force_cd_audio_native){spu_runtime.control|=0x8000u;if(!spu_runtime.cd_volume_left)spu_runtime.cd_volume_left=0x4000u;if(!spu_runtime.cd_volume_right)spu_runtime.cd_volume_right=0x4000u;if(!spu_runtime.main_volume_left)spu_runtime.main_volume_left=0x4000u;if(!spu_runtime.main_volume_right)spu_runtime.main_volume_right=0x4000u;}
    uint32_t frames=(uint32_t)anyps1::submit_cd_audio_sector(
        cd_port,spu_runtime,xa_decoder_native,xa_resampler_native,
        cd_port.sector,cd_port.staged_size,left,right,4704u);
    if(force_cd_audio_native&&cd_last_audio_track_native&&frames>=2u){
        write_windows_trace("runtime_audio_cdda_0=",left[0]&0xffffu);
        write_windows_trace("runtime_audio_cdda_1=",right[0]&0xffffu);
        write_windows_trace("runtime_audio_cdda_2=",left[1]&0xffffu);
        write_windows_trace("runtime_audio_cdda_3=",right[1]&0xffffu);
    }
    return frames;
}
static uint32_t host_fast_headless_native;
static uint32_t mix_native_spu_audio(){
    uint32_t cycles=headless_native
        ? anyps1::NativeRuntimeCadence::device_cycles(
              true,host_fast_headless_native)
        : anyps1::NativeRuntimeCadence::presentation_cycles;
    int16_t left[735]{},right[735]{};
    uint32_t requested_frames=spu_runtime.sample_capacity_for_cycles(cycles);
    if(requested_frames>735u)requested_frames=735u;
    uint32_t frames=anyps1::mix_spu_runtime(
        spu_runtime,cd_port,mmio_state[0x70u>>2u],
        requested_frames,left,right,735u);
    for(uint32_t frame=0;frame<frames;++frame){runtime_audio_interleaved_native[frame*2u]=left[frame];runtime_audio_interleaved_native[frame*2u+1u]=right[frame];}
    write_windows_trace("runtime_audio_voices=",spu_runtime.active_voice_count());
    return frames;
}
)";
    source << R"(static bool native_locator_source_available(){
        if(cd_locator_count_native==0u)return false;
        char path[1536];
        const char* prefixes[]={ "game.anyps1\\","" };
        for(uint32_t index=0;index<2u;++index){
            if(!module_disc_path(path,sizeof(path),prefixes[index],
                    cd_locator_extents_native[0].source))continue;
            void* file=CreateFileA(path,0x80000000u,1,0,3,0x80,0);
            if(file!=(void*)-1){CloseHandle(file);return true;}
        }
        return false;
    })";
    for (const auto& [disc, manifest] : plan.disc_manifests) {
        source << "static const char embedded_disc_manifest_"
               << disc << "[]=\""
               << escape_cpp_string(manifest) << "\";\n";
    }
    source << R"(static void load_embedded_cd_manifest_toc(){
        uint32_t selected=1u;
        char selected_text[16];
        const uint32_t selected_length=
            GetEnvironmentVariableA("ANYPS1_DISC_NUMBER",selected_text,
                sizeof(selected_text));
        if(selected_length&&selected_length<sizeof(selected_text)){
            uint32_t parsed=0u;
            for(uint32_t index=0;index<selected_length;++index){
                if(selected_text[index]<'0'||selected_text[index]>'9'){
                    parsed=0u;break;
                }
                parsed=parsed*10u+(uint32_t)(selected_text[index]-'0');
            }
            if(parsed)selected=parsed;
        }
        char manifest_path[1024];
        if(!module_disc_path(
                manifest_path,sizeof(manifest_path),
                "game.anyps1\\","manifest.json")&&
           !module_disc_path(
                manifest_path,sizeof(manifest_path),"","manifest.json"))
            return;
        native_package_directory(manifest_path);
    )";
    for (const auto& [disc, manifest] : plan.disc_manifests) {
        source << "if(selected==" << disc
               << "u&&sizeof(embedded_disc_manifest_" << disc
               << ")<=sizeof(cd_manifest_native)){"
               << "for(uint32_t index=0;index<sizeof("
               << "embedded_disc_manifest_" << disc
               << ");++index)cd_manifest_native[index]="
               << "embedded_disc_manifest_" << disc << "[index];"
               << "cd_port.configure_tracks_from_manifest("
               << "cd_manifest_native,(unsigned)(sizeof("
               << "embedded_disc_manifest_" << disc << ")-1u));"
               << "native_parse_locator((unsigned)(sizeof("
               << "embedded_disc_manifest_" << disc << ")-1u));"
               << "if(native_locator_source_available())return;"
               << "cd_locator_count_native=0;"
               << "if(module_disc_path(manifest_path,sizeof(manifest_path),"
               << "\"\",\"manifest.json\")){native_package_directory(manifest_path);"
               << "native_parse_locator((unsigned)(sizeof("
               << "embedded_disc_manifest_" << disc << ")-1u));"
               << "if(native_locator_source_available())return;}return;}\n";
    }
    source << "}\n";
    source << "#include \"host/MdecPort.h\"\nstatic anyps1::MdecPort mdec;\n";
    source << "#include \"host/GpuRenderer.h\"\n"
           << "static anyps1::Ps1GpuRenderer gpu_renderer;\n";
    source << "#include \"host/MemoryCard.h\"\n";
    source << "#include \"host/JoyPort.h\"\nstatic anyps1::JoyPort joy_port;\n";
}

}
