#include "lowering/WindowsRuntimeSource.h"

#include "format/PsExe.h"
#include "host/BiosServices.h"
#include "lowering/MipsLowerer.h"
#include "lowering/MipsLoweringSupport.h"
#include "lowering/NativeLoweringIr.h"
#include "lowering/NativeLoweringCommon.h"

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace anyps1 {

void emit_windows_instruction_ir(
    std::ostream& output,
    const MipsInstructionIr& instruction)
{
    output << "native_execute_ir("
           << static_cast<unsigned>(instruction.kind) << ",0x"
           << std::hex << instruction.address << "u,0x"
           << instruction.word << std::dec << "u,"
           << instruction.rs << "u," << instruction.rt << "u,"
           << instruction.rd << "u," << instruction.shamt << "u,"
           << instruction.immediate << "u,0x"
           << std::hex << instruction.target << std::dec << "u,"
           << instruction.size << "u," << instruction.special
           << "u);\nregs[0]=0u;\n";
}

void emit_windows_runtime_source(
    std::ostringstream& source,
    const MipsExecutablePlan& plan,
    const NativeLoweringIr& lowering_ir,
    const std::vector<unsigned char>& data,
    const std::string& diagnostics)
{
    const std::uint32_t file_size = plan.file_size;
    const std::uint32_t load_address = plan.load_address;
    const std::uint32_t initial_pc = plan.initial_pc;
    const std::uint32_t initial_gp = plan.initial_gp;
    const std::uint32_t initial_sp = plan.initial_sp;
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
    source << "uint32_t ram[524288];\n";
    source << "uint8_t bios_stub_memory[0x10000];\n";
    source << "uint32_t scratchpad[256];\n";
    source << "uint32_t mmio_state[1024];\n";
    source << "uint32_t controller_state_native=0xFFFFFFFFu;\n";
    source << "uint32_t scripted_controller_frames_native;\n";
    source << "uint32_t scripted_cross_native;\n";
    source << "uint32_t gpu_counter_native;\n";
    source << "uint32_t gpu_vram_write_count_native;\n";
    source << "uint32_t gpu_dma_block_words_native;\n";
    source << "uint32_t gpu_dma_linked_nodes_native;\n";
    source << "uint32_t runtime_vram_nonzero_native;\n";
    source << "uint32_t runtime_vram_checksum_native;\n";
    source << "uint32_t cd_counter_native;\n";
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
    source << "uint32_t gpu_frame_native[524288];\n";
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
        if(native_contains(prefix,"cd"))return "cd";
        if(native_contains(prefix,"bios"))return "bios";
        if(native_contains(prefix,"gpu")||native_contains(prefix,"vram"))return "gpu";
        if(native_contains(prefix,"spu")||native_contains(prefix,"audio"))return "spu";
        if(native_contains(prefix,"pad")||native_contains(prefix,"input"))return "pad";
        if(native_contains(prefix,"file"))return "file";
        if(native_contains(prefix,"ram")||native_contains(prefix,"memory"))return "ram";
        if(native_contains(prefix,"gap")||native_contains(prefix,"unsupported")||native_contains(prefix,"fault")||native_contains(prefix,"error"))return "error";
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
    source << "#include \"host/CueDisc.h\"\n";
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
    static void load_cd_manifest_toc(){
        static bool attempted=false;
        if(attempted)return;
        attempted=true;
        char path[1024];
        unsigned length=GetModuleFileNameA(0,path,sizeof(path));
        if(!length||length>=sizeof(path))return;
        unsigned leaf=length;
        while(leaf&&path[leaf-1]!='\\'&&path[leaf-1]!='/')--leaf;
        const auto load_manifest=[&](const char* manifest_path){
            void* file=CreateFileA(
                manifest_path,0x80000000u,1,0,3,0x80,0);
            if(file==(void*)-1)return;
            uint32_t high=0;
            uint32_t low=GetFileSize(file,&high);
            if(low!=0xffffffffu||GetLastError()==0u){
                uint64_t file_size=((uint64_t)high<<32u)|low;
                uint32_t requested=(uint32_t)(file_size<sizeof(cd_manifest_native)-1u?file_size:sizeof(cd_manifest_native)-1u);
                uint32_t read=0u;
                if(ReadFile(file,cd_manifest_native,requested,&read,0)&&read==requested){
                    cd_port.configure_tracks_from_manifest(
                        cd_manifest_native,read);
                }
            }
            CloseHandle(file);
        };
        const char* root_manifest="manifest.json";
        unsigned index=0u;
        while(root_manifest[index]&&leaf+index+1u<sizeof(path))
            path[leaf+index]=root_manifest[index++];
        path[leaf+index]=0;
        load_manifest(path);
        if(cd_port.disc_sector_count==0u&&
           module_disc_path(path,sizeof(path),"","manifest.json"))
            load_manifest(path);
    }
    static anyps1::CueDisc cd_cue_disc;
    static void* cd_cue_files[anyps1::cue_max_files];
    static bool cd_cue_active;
    static bool cd_cue_attempted;
    static bool cd_cue_invalid;
    static bool cue_relative_path(const char* cue_path,const char* relative,char* output,unsigned capacity){
        unsigned leaf=0,index=0;
        while(cue_path[index]){if(cue_path[index]=='\\'||cue_path[index]=='/')leaf=index+1u;++index;}
        if(leaf>=capacity)return false;
        for(index=0;index<leaf;++index)output[index]=cue_path[index];
        for(unsigned relative_index=0;relative[relative_index]&&index+1u<capacity;++relative_index){
            char value=relative[relative_index];
            output[index++]=value=='/'?'\\':value;
        }
        if(index+1u>=capacity)return false;
        output[index]=0;
        return true;
    }
    static bool open_cd_cue(const char* cue_path){
        void* cue=CreateFileA(cue_path,0x80000000u,1,0,3,0x80,0);
        if(cue==(void*)-1)return false;
        uint32_t high=0;
        uint32_t low=GetFileSize(cue,&high);
        uint64_t cue_size=((uint64_t)high<<32u)|low;
        uint32_t count=(uint32_t)(cue_size<sizeof(cd_manifest_native)-1u?cue_size:sizeof(cd_manifest_native)-1u);
        uint32_t read=0u;
        bool valid=(low!=0xffffffffu||GetLastError()==0u)&&
            ReadFile(cue,cd_manifest_native,count,&read,0)&&read==count;
        CloseHandle(cue);
        if(!valid)return false;
        char parse_error[256];
        if(!anyps1::parse_cue(cd_manifest_native,count,cd_cue_disc,parse_error,sizeof(parse_error))){
            write_windows_trace("cd_cue_parse_failed_lba=",0);
            return false;
        }
        char path[1024];
        uint32_t opened=0u;
        for(;opened<cd_cue_disc.file_count;++opened){
            if(!cue_relative_path(cue_path,cd_cue_disc.files[opened].path,path,sizeof(path))){
                write_windows_trace("cd_cue_path_too_long_lba=",0);
                break;
            }
            cd_cue_files[opened]=CreateFileA(path,0x80000000u,1,0,3,0x80,0);
            if(cd_cue_files[opened]==(void*)-1){cd_cue_files[opened]=0;break;}
        }
        bool finalized=opened==cd_cue_disc.file_count&&anyps1::finalize_cue(
            cd_cue_disc,
            [&](uint32_t file,uint64_t& size){
                uint32_t file_high=0;
                uint32_t file_low=GetFileSize(cd_cue_files[file],&file_high);
                if(file_low==0xffffffffu&&GetLastError()!=0u)return false;
                size=((uint64_t)file_high<<32u)|file_low;
                return true;
            },
            parse_error,sizeof(parse_error));
        if(!finalized){
            while(opened){CloseHandle(cd_cue_files[--opened]);cd_cue_files[opened]=0;}
            write_windows_trace("cd_cue_finalize_failed_lba=",0);
            return false;
        }
        uint32_t starts[anyps1::cue_max_tracks]{};
        uint32_t first=cd_cue_disc.tracks[0].number,last=first;
        for(uint32_t i=0;i<cd_cue_disc.track_count;++i){
            const anyps1::CueTrack& track=cd_cue_disc.tracks[i];
            first=track.number<first?track.number:first;
            last=track.number>last?track.number:last;
        }
        for(uint32_t i=0;i<cd_cue_disc.track_count;++i){
            const anyps1::CueTrack& track=cd_cue_disc.tracks[i];
            starts[track.number-first]=track.start_lba;
        }
        cd_port.configure_tracks(
            first,last,starts,last-first+1u,cd_cue_disc.sector_count);
        cd_cue_active=true;
        return true;
    }
    static void discover_cd_cue(){
        if(cd_cue_attempted)return;
        cd_cue_attempted=true;
        char path[1024];
        if(GetEnvironmentVariableA(
               "ANYPS1_CD_RAW_TRACK",path,sizeof(path)))return;
        unsigned explicit_length=GetEnvironmentVariableA(
            "ANYPS1_DISC_IMAGE",path,sizeof(path));
        if(explicit_length&&explicit_length<sizeof(path)){
            unsigned extension=explicit_length;
            while(extension&&path[extension-1]!='.')--extension;
            char c=extension?path[extension]:0;
            char u=extension?path[extension+1]:0;
            char e=extension?path[extension+2]:0;
            if(c>='A'&&c<='Z')c=(char)(c-'A'+'a');
            if(u>='A'&&u<='Z')u=(char)(u-'A'+'a');
            if(e>='A'&&e<='Z')e=(char)(e-'A'+'a');
            if(extension&&c=='c'&&u=='u'&&e=='e'&&path[extension+3]==0){
                cd_cue_invalid=!open_cd_cue(path);
                return;
            }
            return;
        }
        const char* candidates[]={
            "disc.cue"
        };
        for(unsigned index=0;index<sizeof(candidates)/sizeof(candidates[0]);++index){
            if(module_disc_path(path,sizeof(path),"game.anyps1\\",candidates[index])&&
               open_cd_cue(path))return;
            if(module_disc_path(path,sizeof(path),"",candidates[index])&&
               open_cd_cue(path))return;
        }
    }
    static bool read_cd_cue_sector(unsigned lba,unsigned char* data,unsigned size){
        const anyps1::CueTrack* track=0;
        for(uint32_t i=0;i<cd_cue_disc.track_count;++i){
            const anyps1::CueTrack& candidate=cd_cue_disc.tracks[i];
            if(lba>=candidate.start_lba&&
               lba<candidate.start_lba+candidate.sector_count){track=&candidate;break;}
        }
        if(!track){
            write_windows_trace("cd_cue_read_outside_track_lba=",lba);
            return false;
        }
        unsigned sector_stride=(unsigned)track->sector_size;
        unsigned data_offset=sector_stride==2352u?(size==2352u?0u:size==2340u?12u:24u):0u;
        unsigned read_size=size,destination_offset=0u;
        if(sector_stride==2048u&&size==2340u){
            read_size=2048u;destination_offset=12u;
            for(unsigned i=0;i<size;++i)data[i]=0u;
            const unsigned absolute_frame=lba+150u;
            const unsigned minute=(absolute_frame/75u)/60u;
            const unsigned second=(absolute_frame/75u)%60u;
            const unsigned frame=absolute_frame%75u;
            data[0]=(unsigned char)((minute/10u)*16u+minute%10u);
            data[1]=(unsigned char)((second/10u)*16u+second%10u);
            data[2]=(unsigned char)((frame/10u)*16u+frame%10u);
            data[3]=2u;
        }else if(sector_stride==2048u&&size!=2048u){
            write_windows_trace("cd_cue_mode_unsupported_lba=",lba);return false;
        }
        const uint64_t absolute_sector=track->file_sector+lba-track->start_lba;
        const uint64_t sector_offset=absolute_sector*sector_stride;
        uint64_t offset=sector_offset+data_offset;
        cd_last_audio_track_native=track->audio;
        cd_port.next_sector_audio=track->audio;
        if(sector_stride==2352u&&!track->audio){
            uint8_t sync[12]{},header[12]{};
            uint32_t count=0u;
            long high=(long)(sector_offset>>32u);
            bool raw_sync=SetFilePointer(cd_cue_files[track->file_index],(long)(uint32_t)sector_offset,&high,0)==(uint32_t)sector_offset&&
                ReadFile(cd_cue_files[track->file_index],sync,sizeof(sync),&count,0)&&count==sizeof(sync);
            raw_sync=raw_sync&&sync[0]==0u&&sync[11]==0u;
            for(unsigned i=1;i<11u;++i)raw_sync=raw_sync&&sync[i]==0xffu;
            const uint64_t header_offset=sector_offset+12u;
            high=(long)(header_offset>>32u);
            if(raw_sync&&SetFilePointer(cd_cue_files[track->file_index],(long)(uint32_t)header_offset,&high,0)==(uint32_t)header_offset&&
               ReadFile(cd_cue_files[track->file_index],header,sizeof(header),&count,0)&&count==sizeof(header)){
                cd_last_file_native=header[4];cd_last_channel_native=header[5];cd_last_mode_native=header[3];
                cd_last_submode_native=header[6];cd_last_coding_native=header[7];
                if(size==2048u)offset=sector_offset+(header[3]==1u?16u:24u);
            }else{
                cd_last_file_native=cd_last_channel_native=cd_last_mode_native=0u;
                cd_last_submode_native=cd_last_coding_native=0u;
            }
        }else if(track->audio){
            offset=sector_offset;
            read_size=size;
            cd_last_file_native=cd_last_channel_native=cd_last_mode_native=0u;
            cd_last_submode_native=cd_last_coding_native=0u;
        }else{
            cd_last_file_native=cd_last_channel_native=cd_last_mode_native=0u;
            cd_last_submode_native=cd_last_coding_native=0u;
        }
        if(data_offset+read_size>sector_stride&&sector_stride==2352u){
            write_windows_trace("cd_cue_buffer_too_large_lba=",lba);return false;
        }
        uint32_t count=0u;
        long offset_high=(long)(offset>>32u);
        if(SetFilePointer(cd_cue_files[track->file_index],(long)(uint32_t)offset,&offset_high,0)!=(uint32_t)offset||
           offset_high!=(long)(offset>>32u)||
           !ReadFile(cd_cue_files[track->file_index],data+destination_offset,read_size,&count,0)||
           count!=read_size){
            write_windows_trace("cd_cue_read_failed_lba=",lba);return false;
        }
        return true;
    }
    static bool read_cd_sector(unsigned lba,unsigned char* data,unsigned size){
        discover_cd_cue();
        if(cd_cue_invalid){
            write_windows_trace("cd_cue_invalid_lba=",lba);
            return false;
        }
        if(cd_cue_active)return read_cd_cue_sector(lba,data,size);
        static void* image;
        static uint64_t image_size;
        static unsigned sector_stride;
        if(!image){
            char path[1024];
            bool raw_track=true;
            unsigned n=GetEnvironmentVariableA("ANYPS1_CD_RAW_TRACK",path,sizeof(path));
            if(!n){
                raw_track=false;
                n=GetEnvironmentVariableA("ANYPS1_DISC_IMAGE",path,sizeof(path));
            }
            if(!n){
                if(module_disc_path(path,sizeof(path),"game.anyps1\\","disc.bin"))image=CreateFileA(path,0x80000000u,1,0,3,0x80,0);
                if(!image||image==(void*)-1){
                    image=0;
                    if(module_disc_path(path,sizeof(path),"","disc.bin"))image=CreateFileA(path,0x80000000u,1,0,3,0x80,0);
                }
                if(!image||image==(void*)-1){
                    image=0;
                    unsigned module_length=GetModuleFileNameA(0,path,sizeof(path));
                    if(module_length&&module_length<sizeof(path)){
                        while(module_length&&path[module_length-1]!='\\'&&path[module_length-1]!='/')--module_length;
                        const char* legacy="disc.bin";
                        unsigned index=0;
                        while(legacy[index]&&module_length+index<sizeof(path)-1u)path[module_length+index]=legacy[index],++index;
                        path[module_length+index]=0;
                        image=CreateFileA(path,0x80000000u,1,0,3,0x80,0);
                    }
                }
                if(!image||image==(void*)-1){
                    image=0;
                    const char* default_path="disc1\\disc.bin";
                    n=sizeof("disc.bin")-1u;
                    const char* legacy_package= "game.anyps1\\disc1\\disc.bin";
                    image=CreateFileA(legacy_package,0x80000000u,1,0,3,0x80,0);
                    if(image==(void*)-1)image=0;
                    if(!image)image=CreateFileA(default_path,0x80000000u,1,0,3,0x80,0);
                    if(image==(void*)-1)image=0;
                    if(!image){
                        const char* legacy="disc.bin";
                        n=sizeof("disc.bin")-1u;
                        memcpy(path,legacy,n+1u);
                    }else n=0;
                }
            }
            if(n>=sizeof(path)){write_windows_trace("cd_track_path_too_long_lba=",lba);return false;}
            if(!image)image=CreateFileA(path,0x80000000u,1,0,3,0x80,0);
            if(image==(void*)-1){write_windows_trace("cd_track_open_failed_lba=",lba);return false;}
            uint32_t high=0;
            const uint32_t low=GetFileSize(image,(uint32_t*)&high);
            if(low==0xffffffffu&&GetLastError()!=0u){
                CloseHandle(image);image=0;
                write_windows_trace("cd_track_size_failed_lba=",lba);return false;
            }
            image_size=((uint64_t)high<<32u)|low;
            if(raw_track)sector_stride=2352u;
            else{
                uint8_t sync[12]{};uint32_t sync_size=0;
                bool read_sync=ReadFile(image,sync,sizeof(sync),&sync_size,0)&&sync_size==sizeof(sync);
                bool raw_sync=read_sync&&sync[0]==0u&&sync[11]==0u;
                for(uint32_t i=1u;raw_sync&&i<11u;++i)raw_sync=sync[i]==0xffu;
                SetFilePointer(image,0,0,0);
                if(raw_sync)sector_stride=2352u;
                else if(image_size%2048u==0u)sector_stride=2048u;
                else if(image_size%2352u==0u)sector_stride=2352u;
            }
            if(!image_size || !sector_stride ||
               image_size%sector_stride!=0u){
                CloseHandle(image);image=0;
                write_windows_trace("cd_track_sector_size_invalid_lba=",lba);
                return false;
            }
            uint32_t default_track_start=0u;
            if(cd_port.disc_sector_count==0u)cd_port.configure_tracks(
                1u,1u,&default_track_start,1u,
                (uint32_t)(image_size/sector_stride));
        }
        unsigned data_offset=sector_stride==2352u?(size==2352u?0u:size==2340u?12u:24u):0u;
        unsigned read_size=size;
        unsigned destination_offset=0u;
        if(sector_stride==2048u&&size==2340u){
            read_size=2048u;
            destination_offset=12u;
            for(unsigned i=0;i<size;++i)data[i]=0u;
            const unsigned absolute_frame=lba+150u;
            const unsigned minute=(absolute_frame/75u)/60u;
            const unsigned second=(absolute_frame/75u)%60u;
            const unsigned frame=absolute_frame%75u;
            data[0]=(unsigned char)((minute/10u)*16u+minute%10u);
            data[1]=(unsigned char)((second/10u)*16u+second%10u);
            data[2]=(unsigned char)((frame/10u)*16u+frame%10u);
            data[3]=2u;
        }else if(sector_stride==2048u&&size!=2048u){
            write_windows_trace("cd_user_track_mode_unsupported_lba=",lba);return false;
        }
        uint64_t offset=(uint64_t)lba*sector_stride+data_offset;
        if(offset>image_size||read_size>image_size-offset){
            write_windows_trace("cd_track_read_outside_image_lba=",lba);return false;
        }
        uint32_t count=0;
        if(sector_stride==2352u){
            uint8_t sync[12]{},header[12]{};
            const uint64_t sector_offset=(uint64_t)lba*sector_stride;
            long sync_high=(long)(sector_offset>>32u);
            bool raw_sync=SetFilePointer(image,(long)(uint32_t)sector_offset,&sync_high,0)==(uint32_t)sector_offset&&
                         sync_high==(long)(sector_offset>>32u)&&
                         ReadFile(image,sync,sizeof(sync),&count,0)&&count==sizeof(sync);
            for(uint32_t i=1u;raw_sync&&i<11u;++i)raw_sync=sync[i]==0xffu;
            raw_sync=raw_sync&&sync[0]==0u&&sync[11]==0u;
            const uint64_t header_offset=sector_offset+12u;
            long header_high=(long)(header_offset>>32u);
            if(raw_sync&&SetFilePointer(image,(long)(uint32_t)header_offset,&header_high,0)==(uint32_t)header_offset&&
               header_high==(long)(header_offset>>32u)&&
               ReadFile(image,header,sizeof(header),&count,0)&&count==sizeof(header)){
                cd_last_file_native=header[4];cd_last_channel_native=header[5];cd_last_mode_native=header[3];cd_last_submode_native=header[6];cd_last_coding_native=header[7];
            }else{cd_last_file_native=cd_last_channel_native=cd_last_mode_native=cd_last_submode_native=cd_last_coding_native=0u;}
            cd_last_audio_track_native=!raw_sync;
            cd_port.next_sector_audio=cd_last_audio_track_native;
        }else{
            cd_last_file_native=cd_last_channel_native=cd_last_mode_native=cd_last_submode_native=cd_last_coding_native=0u;
            cd_last_audio_track_native=0u;
            cd_port.next_sector_audio=false;
        }
        if(sector_stride==2352u&&size==2048u&&cd_last_mode_native==1u){
            data_offset=16u;
            offset=(uint64_t)lba*sector_stride+data_offset;
        }
        if(cd_last_audio_track_native&&sector_stride==2352u){
            offset=(uint64_t)lba*sector_stride;
            read_size=size;
        }
        if(offset>image_size||read_size>image_size-offset){
            write_windows_trace("cd_track_read_outside_image_lba=",lba);return false;
        }
        long offset_high=(long)(offset>>32u);
        const uint32_t offset_low=(uint32_t)offset;
        if(SetFilePointer(image,(long)offset_low,&offset_high,0)!=offset_low ||
           offset_high!=(long)(offset>>32u) ||
           !ReadFile(image,data+destination_offset,read_size,&count,0) ||
           count!=read_size){
            write_windows_trace("cd_track_read_failed_lba=",lba);return false;
        }
        return true;
    }
static anyps1::XaDecoderState xa_decoder_native;
static anyps1::XaResamplerState xa_resampler_native;
static uint32_t queue_native_cd_audio(){
    if(!cd_port.audio_sector_pending||runtime_audio_sector_native==cd_port.next_lba)return 0;
    runtime_audio_sector_native=cd_port.next_lba;
    uint32_t frames=0;
    static int16_t left[4704]{},right[4704]{};
    bool xa=cd_port.audio_sector_xa&&
            cd_port.accepts_audio_sector(
                cd_port.audio_file,cd_port.audio_channel);
    if(force_cd_audio_native){write_windows_trace("runtime_audio_mode=",cd_last_mode_native);write_windows_trace("runtime_audio_submode=",cd_last_submode_native);write_windows_trace("runtime_audio_coding=",cd_last_coding_native);}
    if(xa){
        anyps1::XaAudioFormat format;
        frames=(uint32_t)anyps1::decode_xa_adpcm_sector_stateful(cd_port.sector,cd_port.staged_size,left,right,4704u,format,xa_decoder_native);
        frames=(uint32_t)anyps1::resample_audio_stereo_stateful(left,right,frames,format.sample_rate,44100u,4704u,xa_resampler_native);
    }
    else if(cd_last_audio_track_native){
        uint32_t stride=(cd_port.mode&0x80u)?2u:1u;
        frames=(cd_port.staged_size/4u)/stride;if(frames>735u)frames=735u;
        for(uint32_t i=0;i<frames;i++){uint32_t offset=i*4u*stride;left[i]=(int16_t)(cd_port.sector[offset]|(cd_port.sector[offset+1u]<<8));right[i]=(int16_t)(cd_port.sector[offset+2u]|(cd_port.sector[offset+3u]<<8));}
    }
    if(force_cd_audio_native){spu_runtime.control|=0x8000u;if(!spu_runtime.cd_volume_left)spu_runtime.cd_volume_left=0x4000u;if(!spu_runtime.cd_volume_right)spu_runtime.cd_volume_right=0x4000u;if(!spu_runtime.main_volume_left)spu_runtime.main_volume_left=0x4000u;if(!spu_runtime.main_volume_right)spu_runtime.main_volume_right=0x4000u;}
    if(xa)spu_runtime.submit_xa_audio(left,right,frames);
    else spu_runtime.submit_cd_audio(left,right,frames);
    cd_port.release_audio_sector();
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
    uint32_t frames=spu_runtime.sample_capacity_for_cycles(cycles);
    if(frames>735u)frames=735u;
    int16_t left[735]{},right[735]{};
    uint32_t peak=spu_runtime.mix(left,right,frames,cd_port.muted);
    if(spu_runtime.irq_asserted)mmio_state[0x70u>>2u]|=0x200u;
    for(uint32_t frame=0;frame<frames;++frame){runtime_audio_interleaved_native[frame*2u]=left[frame];runtime_audio_interleaved_native[frame*2u+1u]=right[frame];}
    write_windows_trace("runtime_audio_voices=",spu_runtime.active_voice_count());
    (void)peak;
    return frames;
}
)";
    source << "#include \"host/MdecPort.h\"\nstatic anyps1::MdecPort mdec;\n";
    source << "#include \"host/GpuRenderer.h\"\n"
           << "static anyps1::Ps1GpuRenderer gpu_renderer;\n";
    source << "#include \"host/JoyPort.h\"\nstatic anyps1::JoyPort joy_port;\n";
    source << R"(static uint8_t memory_cards_native[2][anyps1::JoyPort::card_bytes];
static char memory_card_paths_native[2][1024];
static bool memory_card_savable_native[2];
static void format_memory_card_native(uint8_t* card){
    for(uint32_t i=0;i<anyps1::JoyPort::card_bytes;++i)card[i]=0xffu;
    card[0]='M';card[1]='C';
    for(uint32_t i=2;i<127u;++i)card[i]=0;
    uint8_t checksum=0;
    for(uint32_t i=0;i<127u;++i)checksum^=card[i];
    card[127]=checksum;
    for(uint32_t frame=1;frame<16u;++frame){
        uint32_t offset=frame*128u;
        for(uint32_t i=0;i<128u;++i)card[offset+i]=0xffu;
        card[offset]=0xa0u;checksum=0;
        for(uint32_t i=0;i<127u;++i)checksum^=card[offset+i];
        card[offset+127]=checksum;
    }
    for(uint32_t frame=16;frame<36u;++frame){
        uint32_t offset=frame*128u;
        for(uint32_t i=0;i<128u;++i)card[offset+i]=0;
        card[offset]=card[offset+1]=card[offset+2]=card[offset+3]=0xffu;
        card[offset+8]=card[offset+9]=0xffu;checksum=0;
        for(uint32_t i=0;i<127u;++i)checksum^=card[offset+i];
        card[offset+127]=checksum;
    }
    for(uint32_t i=36u*128u;i<56u*128u;++i)card[i]=0;
}
static bool save_memory_card_native(uint32_t slot){
    if(slot>=2u||!memory_card_savable_native[slot])return false;
    char temporary[1028];
    uint32_t index=0;
    while(memory_card_paths_native[slot][index]&&index<1022u){
        temporary[index]=memory_card_paths_native[slot][index];++index;
    }
    temporary[index++]='.';temporary[index++]='t';temporary[index++]='m';temporary[index++]='p';temporary[index]=0;
    void* file=CreateFileA(temporary,0x40000000u,0,0,2u,0x80,0);
    if(file==(void*)-1)return false;
    uint32_t count=0;
    bool ok=WriteFile(file,memory_cards_native[slot],anyps1::JoyPort::card_bytes,&count,0)&&count==anyps1::JoyPort::card_bytes;
    CloseHandle(file);
    if(!ok){DeleteFileA(temporary);return false;}
    if(!MoveFileExA(temporary,memory_card_paths_native[slot],1u|8u)){
        DeleteFileA(temporary);return false;
    }
    return true;
}
static bool load_memory_cards_native(){
    for(uint32_t slot=0;slot<2u;++slot){
        format_memory_card_native(memory_cards_native[slot]);
        const char* variable=slot==0?"ANYPS1_MEMORY_CARD_1":"ANYPS1_MEMORY_CARD_2";
        const char* readonly_variable=slot==0?"ANYPS1_MEMORY_CARD_1_READONLY":"ANYPS1_MEMORY_CARD_2_READONLY";
        char readonly_value[2];bool readonly=GetEnvironmentVariableA(readonly_variable,readonly_value,sizeof(readonly_value))!=0;
        unsigned length=GetEnvironmentVariableA(variable,memory_card_paths_native[slot],sizeof(memory_card_paths_native[slot]));
        if(length==0){
            const char* fallback=slot==0?"anyps1-card1.mcd":"anyps1-card2.mcd";
            unsigned i=0;for(;fallback[i]&&i+1u<sizeof(memory_card_paths_native[slot]);++i)memory_card_paths_native[slot][i]=fallback[i];
            memory_card_paths_native[slot][i]=0;
        }else if(length>=sizeof(memory_card_paths_native[slot]))return false;
        void* file=CreateFileA(memory_card_paths_native[slot],readonly?0x80000000u:0xc0000000u,0,0,3u,0x80,0);
        if(file==(void*)-1){
            file=CreateFileA(memory_card_paths_native[slot],0xc0000000u,0,0,1u,0x80,0);
            if(file==(void*)-1){write_windows_trace("memory_card_open_failed_slot=",slot);return false;}
            uint32_t count=0;
            if(!WriteFile(file,memory_cards_native[slot],anyps1::JoyPort::card_bytes,&count,0)||count!=anyps1::JoyPort::card_bytes){CloseHandle(file);return false;}
        }else{
            uint32_t high=0u;
            uint32_t low=GetFileSize(file,&high);
            if(high!=0u||low!=anyps1::JoyPort::card_bytes){CloseHandle(file);write_windows_trace("memory_card_size_invalid_slot=",slot);return false;}
            uint32_t count=0;
            if(!ReadFile(file,memory_cards_native[slot],anyps1::JoyPort::card_bytes,&count,0)||count!=anyps1::JoyPort::card_bytes){CloseHandle(file);return false;}
        }
        CloseHandle(file);
        memory_card_savable_native[slot]=!readonly;
        joy_port.attach_card(slot,memory_cards_native[slot],true,!readonly);
    }
    return true;
}
static void flush_memory_cards_native(){
    for(uint32_t slot=0;slot<2u;++slot){
        if(joy_port.take_card_dirty(slot)&&!save_memory_card_native(slot)){
            write_windows_trace("memory_card_save_failed_slot=",slot);
            native_exit(18u);
        }
    }
})";
    source << R"(static void deliver_card_events_native(){
    for(uint32_t slot=0;slot<2u;++slot){
        uint32_t spec=joy_port.take_card_completion(slot);
        if(spec){
            bios_events.deliver_event(0xf0000011u,spec);
            bios_events.deliver_event(0xf4000001u,spec);
        }
    }
})";
    source << "static uint32_t irq_last_status;\n";
    source << "extern \"C\" uint32_t anyps1_host_loop_controller_state(void);\n";
    source << "static uint32_t cache_control_native;\n";
    source << "static uint32_t host_mmio_read_impl(uint32_t address){\n";
    source << "const auto device=anyps1::classify_native_mmio(address);\n";
    source << "if(address==0x1FFE0130u)return cache_control_native;\n";
    source << "uint32_t offset=address-0x1F801000u;\n";
    source << "if(device==anyps1::NativeMmioDevice::Joy){\n";
    source << "joy_port.set_controller_buttons(anyps1_host_loop_controller_state());\n";
    source << "uint32_t value=joy_port.read(address);if(trace_input_native){write_windows_trace(\"runtime_input_read_pc=\",pc);write_windows_trace(\"runtime_input_read_address=\",address);write_windows_trace(\"runtime_input_read_value=\",value);}return value;}\n";
    source << "if(address==0x1F801810u){gpu_renderer.vram=gpu_vram_native;return gpu_renderer.read_gp0();}\n";
    source << "if(address==0x1F801824u)return mdec.status;\n";
    source << "if(address==0x1F801080u)return mdec.dma_address;if(address==0x1F801084u)return mdec.dma_blocks;if(address==0x1F801088u)return mdec.dma_control;\n";
    source << "if(device==anyps1::NativeMmioDevice::Timer)return timer_runtime.read(address);\n";
    source << "if(anyps1::DmaRuntime::handles(address))return dma_runtime.read(address);\n";
    source << "if(address==0x1F801814u)return gpu_renderer.status();\n";
    source << "if(device==anyps1::NativeMmioDevice::Cd){uint32_t value=cd_port.read(address&3u);if(trace_cd_native){write_windows_trace(\"runtime_cd_read_address=\",address);write_windows_trace(\"runtime_cd_read_index=\",cd_port.index);write_windows_trace(\"runtime_cd_read_value=\",value);write_windows_trace(\"runtime_cd_read_flags=\",cd_port.flags);}return value;}\n";
    source << "if(device==anyps1::NativeMmioDevice::Spu){uint32_t value=spu_runtime.read(address);if(trace_spu_native){write_windows_trace(\"runtime_spu_read_pc=\",pc);write_windows_trace(\"runtime_spu_read_address=\",address);write_windows_trace(\"runtime_spu_read_value=\",value);}return value;}\n";
    source << "if(offset<4096u)return mmio_state[offset>>2u];\n";
    source << "return 0u;}\n";
    source << R"(static uint32_t host_mmio_read(uint32_t address){
        uint32_t value=host_mmio_read_impl(address);
        const uint32_t slot=anyps1::record_native_trace_ring(
            trace_mmio_index_native,trace_mmio_count_native,16u);
        trace_mmio_addresses_native[slot]=address;
        trace_mmio_before_native[slot]=value;
        trace_mmio_after_native[slot]=value;
        trace_mmio_status_native[slot]=0u;
        return value;
    }
)";
    source << "static void gpu_copy_ram_to_vram(uint32_t source,uint32_t destination,uint32_t count){uint32_t x=destination&1023u;uint32_t y=(destination>>10)&511u;for(uint32_t i=0;i<count&&i<0x100000u;i+=1u){uint32_t src=source+i*4u;if(src>=0x00200000u)break;uint32_t value=ram[src>>2u];uint32_t dx=(x+(i*2u))&1023u;uint32_t dy=y+((i*2u)/1024u);if(dy<512u){gpu_vram_native[dy*1024u+dx]=(uint16_t)(value&0xffffu);if(dx+1u<1024u)gpu_vram_native[dy*1024u+dx+1u]=(uint16_t)((value>>16)&0xffffu);}}gpu_counter_native+=1u;gpu_vram_write_count_native+=count*2u;}\n";
    source << "static int host_mmio_write(uint32_t address,uint32_t value);\n";
    source << "static int service_gpu_dma_native();\n";
    source << "#include \"host/GpuDma.h\"\n";
    source << "static int host_mmio_write_impl(uint32_t address,uint32_t value){\n";
    source << "const auto device=anyps1::classify_native_mmio(address);\n";
    source << "if(address==0x1FFE0130u){cache_control_native=value;return 0;}\n";
    source << "if(address==0x1F801824u){mdec.write_control(value);return 0;}\n";
    source << "if(address==0x1F801820u){int error=mdec.write_word(value);if(error){write_windows_trace(\"unsupported_mdec_word=\",value);write_windows_trace(\"unsupported_mdec_command=\",mdec.command);write_windows_trace(\"unsupported_mdec_remaining=\",mdec.remaining);write_windows_trace(\"unsupported_mdec_decode_input=\",mdec.decode_input);}return error;}\n";
    source << "if(device==anyps1::NativeMmioDevice::Joy){int status=joy_port.write(address,value);if(status==0&&joy_port.irq_pending)mmio_state[0x70u>>2u]|=0x80u;return status;}\n";
    source << "uint32_t offset=address-0x1F801000u;\n";
    source << "if(device==anyps1::NativeMmioDevice::Timer)return timer_runtime.write(address,value);\n";
    source << "if(address==0x1F801814u){if(trace_gpu_native){write_windows_trace(\"runtime_gpu_gp1_pc=\",pc);write_windows_trace(\"runtime_gpu_gp1=\",value);}int status=gpu_renderer.write_gp1(value);if(status==0&&((value>>24u)==0u||(value>>24u)==1u)&&dma_runtime.gpu_dma_transfer.active)dma_runtime.cancel(2u);gpu_display_x_native=gpu_renderer.display_x;gpu_display_y_native=gpu_renderer.display_y;gpu_display_width_native=gpu_renderer.display_width;gpu_display_height_native=gpu_renderer.display_height;if(status==0)write_windows_trace(\"runtime_gpu_milestone_gp1=\",value);return status;}\n";
    source << "if(address==0x1F801810u){if(trace_gpu_native){write_windows_trace(\"runtime_gpu_gp0_pc=\",pc);write_windows_trace(\"runtime_gpu_gp0=\",value);}++gpu_counter_native;const uint32_t prior_transfer_count=gpu_renderer.gp0_transfer_count;int status=gpu_renderer.write_gp0(gpu_vram_native,value);gpu_vram_write_count_native=gpu_renderer.write_count;if(gpu_renderer.irq_pending)mmio_state[0x70u>>2u]|=2u;if(gpu_renderer.gp0_transfer_count!=prior_transfer_count&&gpu_renderer.upload_remaining){write_windows_trace(\"runtime_gpu_upload_x=\",gpu_renderer.upload_x);write_windows_trace(\"runtime_gpu_upload_y=\",gpu_renderer.upload_y);write_windows_trace(\"runtime_gpu_upload_width=\",gpu_renderer.upload_width);write_windows_trace(\"runtime_gpu_upload_pixels=\",gpu_renderer.upload_remaining);}return status;}\n";
    source << R"(if(device==anyps1::NativeMmioDevice::Cd){
        ++cd_counter_native;
        uint32_t previous_cd_command=cd_port.last_command;
        if(trace_cd_native&&address==0x1F801802u && cd_port.index==1u)
            write_windows_trace("runtime_cd_enable_write=",value);
        if(trace_cd_native&&address==0x1F801803u && cd_port.index==1u)
            write_windows_trace("runtime_cd_ack_write=",value);
        if(trace_cd_native&&address==0x1F801801u && cd_port.index==0u){
            write_windows_trace("runtime_cd_command_write=",value);
            write_windows_trace("runtime_cd_parameter_count=",cd_port.parameters);
        }
        if(trace_cd_native&&address==0x1F801802u && cd_port.index==0u){
            write_windows_trace("runtime_cd_parameter_write=",value);
            write_windows_trace("runtime_cd_parameter_count=",cd_port.parameters);
        }
        const uint32_t previous_cd_pending=cd_port.flags&cd_port.enable;
        const uint32_t previous_cd_flags=cd_port.flags;
        const bool previous_cd_data_requested=cd_port.data_requested;
        const uint32_t previous_cd_sector_size=cd_port.sector_size;
        int status=cd_port.write(address&3u,value,mmio_state[0x70u>>2]);
        if(status==0&&cd_port.index>=2u&&(cd_port.cd_volume_write_mask&15u)==15u)spu_runtime.set_cd_matrix(
            (uint8_t)cd_port.cd_volume_left_to_left,
            (uint8_t)cd_port.cd_volume_left_to_right,
            (uint8_t)cd_port.cd_volume_right_to_right,
            (uint8_t)cd_port.cd_volume_right_to_left);
        if(cd_port.data_requested!=previous_cd_data_requested){
            write_windows_trace("runtime_cd_data_request=",cd_port.data_requested);
            write_windows_trace("runtime_cd_request_staged_size=",cd_port.staged_size);
            write_windows_trace("runtime_cd_request_sector_size=",cd_port.sector_size);
        }
        if(previous_cd_sector_size&&cd_port.sector_size==0u)
            write_windows_trace("runtime_cd_sector_complete=",cd_port.next_lba);
        if(status==0&&address==0x1F801801u&&cd_port.index==0u)
            write_windows_trace("runtime_cd_milestone_command=",value&0xffu);
        if(status==0&&(cd_port.flags!=previous_cd_flags||(previous_cd_pending==0u&&(cd_port.flags&cd_port.enable)!=0u))&&cd_port.flags)
            bios_events.deliver_cd_interrupt(cd_port.flags);
        if(status){
            write_windows_trace("unsupported_cd_register=",address);
            write_windows_trace("unsupported_cd_value=",value);
            write_windows_trace("unsupported_cd_previous_command=",previous_cd_command);
            write_windows_trace("unsupported_cd_index=",cd_port.index);
            write_windows_trace("unsupported_cd_parameters=",cd_port.parameters);
            write_windows_trace("unsupported_cd_flags=",cd_port.flags);
            write_windows_trace("unsupported_cd_response_pending=",cd_port.response_pending);
            if(address==0x1F801801u && cd_port.index==0 && value==6u)
                write_windows_trace("cd_read_location_frames=",cd_port.location_frames);
        }
        return status;
    }
)";
    source << "if(address==0x1F801070u){if(trace_irq_native){write_windows_trace(\"runtime_irq_ack_value=\",value);write_windows_trace(\"runtime_irq_ack_pc=\",pc);write_windows_trace(\"runtime_irq_ack_before=\",mmio_state[offset>>2]);}mmio_state[offset>>2]&=value;irq_last_status&=value;return 0;}\n";
    source << R"(if(address>=0x1F801080u&&address<0x1F801100u){
        mmio_state[offset>>2]=value;
        if(address==0x1F8010B8u && (value&0x01000000u)){
            write_windows_trace(
                "runtime_cd_dma_bcr=",
                dma_runtime.dma_channel_bcr[3]);
            int status=dma_runtime.write_channel(address,value);
            if(status==0)status=dma_runtime.transfer_cd(
                3u,ram,scratchpad,cd_port,mmio_state[0x70u>>2u]);
            if(status==0&&cd_port.sector_size==0u)
                write_windows_trace(
                    "runtime_cd_dma_sector_complete=",
                    cd_port.next_lba);
            if(status==0)write_windows_trace(
                "runtime_cd_milestone_dma_words=",
                (uint32_t)dma_runtime.dma_channel_words[3u]);
            write_windows_trace(
                "runtime_cd_dma_words=",
                (uint32_t)dma_runtime.dma_channel_words[3u]);
            if(status!=0)write_windows_trace("unsupported_cd_dma=",value);
            return status;
        }
        if(address==0x1F801080u)mdec.dma_address=value&0xfffffcu;
        if(address==0x1F801084u)mdec.dma_blocks=value;
        if(address==0x1F801088u){
            if(dma_runtime.write_channel(address,value)!=0)return 17;
            mdec.dma_address=dma_runtime.dma_channel_source[0];
            mdec.dma_blocks=dma_runtime.dma_channel_bcr[0];
            int error=mdec.start_dma(value,ram);
            if(error){
                write_windows_trace("unsupported_mdec_dma=",value);
                write_windows_trace("unsupported_mdec_dma_address=",mdec.dma_address);
                write_windows_trace("unsupported_mdec_dma_blocks=",mdec.dma_blocks);
                write_windows_trace("unsupported_mdec_dma_decode_input=",mdec.decode_input);
                write_windows_trace("unsupported_mdec_dma_status=",mdec.status);
                write_windows_trace("unsupported_mdec_dma_remaining=",mdec.remaining);
            }
            else dma_runtime.complete(0u,mmio_state[0x70u>>2u]);
            return error;
        }
        uint32_t channel=anyps1::DmaRuntime::channel_for(address);
        if(channel<7u){
            uint32_t register_offset=anyps1::DmaRuntime::register_for(address);
            if(dma_runtime.write_channel(address,value)!=0)return 17;
            if(register_offset==8u){
                if(!(value&0x01000000u))return 0;
                if(!dma_runtime.channel_enabled(channel)){
                    dma_runtime.dma_channel_waiting[channel]=true;
                    return 0;
                }
                dma_runtime.dma_channel_waiting[channel]=false;
                if(channel==2u){
                    int status=anyps1::begin_gpu_dma(
                        dma_runtime.gpu_dma_transfer,
                        dma_runtime.dma_channel_source[channel],
                        dma_runtime.dma_channel_bcr[channel],
                        dma_runtime.dma_channel_chcr[channel]);
                    if(status==0)status=service_gpu_dma_native();
                    if(status==0&&!dma_runtime.gpu_dma_transfer.active){
                        dma_runtime.complete(channel,mmio_state[0x70u>>2]);
                    }
                    return status;
                }
                if(channel==0u){
                    mdec.dma_address=dma_runtime.dma_channel_source[0];
                    mdec.dma_blocks=dma_runtime.dma_channel_bcr[0];
                    int status=mdec.start_dma(value,ram);
                    if(status==0){
                        dma_runtime.complete(
                            channel,mmio_state[0x70u>>2]);
                    }
                    return status;
                }
                if(channel==1u){
                    int status=mdec.transfer_output(
                        value,dma_runtime.dma_channel_source[channel],
                        dma_runtime.dma_channel_bcr[channel],ram);
                    if(status==0){
                        write_windows_trace("runtime_mdec_output_blocks=",mdec.decode_output_block_count);
                        write_windows_trace("runtime_mdec_output_nonzero_words=",mdec.decode_nonzero_word_count);
                        dma_runtime.dma_channel_source[channel]+=
                            (dma_runtime.dma_channel_bcr[channel]&0xffffu)*
                            ((dma_runtime.dma_channel_bcr[channel]>>16)?
                                dma_runtime.dma_channel_bcr[channel]>>16:1u)*4u;
                        dma_runtime.dma_channel_words[channel]=
                            (dma_runtime.dma_channel_bcr[channel]&0xffffu)*
                            ((dma_runtime.dma_channel_bcr[channel]>>16)?
                                dma_runtime.dma_channel_bcr[channel]>>16:1u);
                        dma_runtime.dma_channel_chcr[channel]&=~0x11000000u;
                        dma_runtime.complete(channel,mmio_state[0x70u>>2u]);
                    }else{
                        write_windows_trace("unsupported_mdec_output_decode_words=",mdec.decode_word_count);
                        write_windows_trace("unsupported_mdec_output_dma=",value);
                    }
                    return status;
                }
                if(channel==4u){
                    int status=dma_runtime.transfer_spu(
                        ram,spu_runtime,mmio_state[0x70u>>2u]);
                    if(status==0)write_windows_trace(
                        "runtime_spu_milestone_dma_words=",
                        (uint32_t)spu_runtime.dma_word_count);
                    if(spu_runtime.irq_asserted)
                        mmio_state[0x70u>>2u]|=0x200u;
                    if(status!=0){
                        write_windows_trace("unsupported_spu_dma=",value);
                        write_windows_trace(
                            "spu_dma_source=",
                            dma_runtime.dma_channel_source[channel]);
                        write_windows_trace(
                            "spu_dma_bcr=",
                            dma_runtime.dma_channel_bcr[channel]);
                        write_windows_trace(
                            "spu_dma_transfer_address=",
                            spu_runtime.transfer_address);
                    }
                    return status;
                }
                if(channel==6u){
                    return dma_runtime.transfer_otc(
                        ram,mmio_state[0x70u>>2u]);
                }
                write_windows_trace("unsupported_dma_channel=",channel);
                write_windows_trace("dma_channel_source=",dma_runtime.dma_channel_source[channel]);
                write_windows_trace("dma_channel_bcr=",dma_runtime.dma_channel_bcr[channel]);
                write_windows_trace("dma_channel_chcr=",dma_runtime.dma_channel_chcr[channel]);
                return 17;
            }
        }
        if(address==0x1F8010F4u){
            dma_runtime.write_interrupt_control(
                value,mmio_state[0x70u>>2u]);
            return 0;
        }
        if(address==0x1F8010F0u){
            dma_runtime.write_control(address,value);
            for(uint32_t channel=0u;channel<7u;++channel){
                if(dma_runtime.dma_channel_waiting[channel]&&
                   dma_runtime.channel_enabled(channel)){
                    const uint32_t control=
                        dma_runtime.dma_channel_chcr[channel];
                    int status=host_mmio_write(
                        0x1F801080u+channel*16u+8u,control);
                    if(status)return status;
                }
            }
            return 0;
        }
        return 0;
    }
)";
    source << R"(if(device==anyps1::NativeMmioDevice::Spu){
        ++spu_counter_native;
        int status=spu_runtime.write(address,value);
        if(spu_runtime.irq_asserted)
            mmio_state[0x70u>>2u]|=0x200u;
        if(status)return status;
        if((address==0x1F801D88u||address==0x1F801D8Au)&&value)
            write_windows_trace("runtime_spu_milestone_key_on=",value);
        if(trace_spu_native&&(address==0x1F801D80u||address==0x1F801D82u||address==0x1F801DAAu||
            address==0x1F801DA6u||address==0x1F801DA8u||
            address<0x1F801D80u||
            (address>=0x1F801D88u&&address<=0x1F801D8Eu))){
            write_windows_trace("runtime_spu_write_pc=",pc);
            write_windows_trace("runtime_spu_write_address=",address);
            write_windows_trace("runtime_spu_write_value=",value);
            write_windows_trace("runtime_spu_write_control=",spu_runtime.control);
        }
        return 0;
    }
)";
    source << "if(offset<4096u){mmio_state[offset>>2u]=value;return 0;}return 17;}\n";
    source << R"(static int host_mmio_write(uint32_t address,uint32_t value){
        uint32_t offset=address-0x1F801000u;
        uint32_t before=offset<4096u?mmio_state[offset>>2u]:0u;
        int status=host_mmio_write_impl(address,value);
        uint32_t after=offset<4096u?mmio_state[offset>>2u]:0u;
        const uint32_t slot=anyps1::record_native_trace_ring(
            trace_mmio_index_native,trace_mmio_count_native,16u);
        trace_mmio_addresses_native[slot]=address;
        trace_mmio_before_native[slot]=before;
        trace_mmio_after_native[slot]=after;
        trace_mmio_status_native[slot]=(uint32_t)status;
        write_windows_trace("runtime_mmio_transition_address=",address);
        write_windows_trace("runtime_mmio_transition_before=",before);
        write_windows_trace("runtime_mmio_transition_value=",value);
        write_windows_trace("runtime_mmio_transition_after=",after);
        write_windows_trace("runtime_mmio_transition_status=",(uint32_t)status);
        return status;
    }
)";
    source << R"(static int service_gpu_dma_native(){
        anyps1::GpuDmaTransfer& transfer=dma_runtime.gpu_dma_transfer;
        if(!transfer.active)return 0;
        const uint32_t previous_words=(uint32_t)transfer.words;
        const uint32_t previous_nodes=transfer.nodes;
        uint32_t nodes=0;
        int status=anyps1::step_gpu_dma(
            ram,transfer,dma_runtime.dma_channel_source[2],
            dma_runtime.dma_channel_bcr[2],
            dma_runtime.dma_channel_chcr[2],
            anyps1::gpu_dma_words_per_slice,
            anyps1::gpu_dma_nodes_per_slice,
            (gpu_renderer.status()&0x02000000u)!=0u,nodes,
            [](unsigned word){return host_mmio_write(0x1F801810u,word);});
        if(status)return status;
        if(transfer.mode==2u)
            gpu_dma_linked_nodes_native+=transfer.nodes-previous_nodes;
        else
            gpu_dma_block_words_native+=
                (uint32_t)transfer.words-previous_words;
        dma_count_native=(uint32_t)transfer.words;
        dma_source_native=dma_runtime.dma_channel_source[2];
        dma_bcr_native=dma_runtime.dma_channel_bcr[2];
        dma_chcr_native=dma_runtime.dma_channel_chcr[2];
        dma_runtime.dma_channel_words[2]=transfer.words;
        if(!transfer.active)
            dma_runtime.complete(2u,mmio_state[0x70u>>2u]);
        return 0;
    }
static int service_gpu_timing_native(uint32_t cycles){
    uint32_t vblank_edges=gpu_renderer.tick(cycles);
    timer_runtime.tick(cycles,mmio_state[0x70u>>2u],
        gpu_renderer.last_hblank_edges,
        gpu_renderer.last_dot_clock_edges);
    for(uint32_t edge=0;edge<vblank_edges;++edge){
        mmio_state[0x70u>>2u]|=1u;
        bios_events.deliver_event(0xf0000003u,0x20u);
        bios_events.deliver_event(0xf2000003u,0x02u);
    }
    int dma_status=service_gpu_dma_native();
    return dma_status;
}
)";
    source << "static int host_bios_supported(uint32_t vector,uint32_t function){\n";
    source << "return anyps1::is_supported_ps1_bios_call("
           << "vector,function)?1:0;}\n";
    source << R"(
static uint32_t irq_buffer, irq_context[12], irq_active, irq_count;
static uint32_t irq_saved_pc[8];
static uint32_t irq_saved_regs[8][32], irq_saved_hi[8], irq_saved_lo[8], irq_saved_status[8];
static const unsigned jump_regs[]={31,29,30,16,17,18,19,20,21,22,23,28};
static const uint32_t bios_event_callback_return=0xfffffffc;
static uint32_t bios_event_callback_resume_pc;
static uint32_t bios_event_callback_saved_regs[32];
static bool begin_bios_event_callback(uint32_t callback,uint32_t resume){
    if(!callback)return false;
    bios_event_callback_resume_pc=resume;
    memcpy(bios_event_callback_saved_regs,regs,sizeof(regs));
    regs[31]=bios_event_callback_return;
    pc=callback;next_pc=callback+4u;pending_target=0u;delay_remaining=0u;
    return true;
}
static bool continue_pending_bios_event_callback(){
    const uint32_t callback=bios_events.take_pending_event_callback();
    if(!callback)return false;
    regs[31]=bios_event_callback_return;
    pc=callback;next_pc=callback+4u;pending_target=0u;delay_remaining=0u;
    return true;
}
static void restore_bios_event_callback_context(){
    const uint32_t resume=bios_event_callback_resume_pc;
    memcpy(regs,bios_event_callback_saved_regs,sizeof(regs));
    pc=resume;next_pc=resume+4u;pending_target=0u;delay_remaining=0u;
}
static bool is_bios_target(uint32_t target){
    if(target==0xa0u||target==0xb0u||target==0xc0u)return true;
    const uint32_t low=target&0x00ffffffu;
    return (low<=0xffu||(low>=0x1000u&&low<0x1400u&&(low&3u)==0u))&&
        ((target&0xff000000u)==0xa0000000u||
        (target&0xff000000u)==0xb0000000u||(target&0xff000000u)==0xc0000000u);
}
static uint32_t bios_vector(uint32_t target){
    return target<0x100u?target:target>>24;
}
static uint32_t bios_function(uint32_t target){
    if(target<0x100u)return regs[9];
    const uint32_t low=target&0x00ffffffu;
    return low>=0x1000u?(low-0x1000u)>>2u:low;
}
static uint32_t canonical_program_target(uint32_t target){
    const uint32_t physical=target&0x1fffffffu;
    if(!is_bios_target(target)&&physical>=0x100u&&physical<0x00200000u)
        return 0x80000000u|physical;
    return target;
}
static uint32_t* jump_buffer(uint32_t address){
    uint32_t physical=0;
    if(!address||(address&3u)||
       !anyps1::GuestMemoryRuntime::normalize_span(
           address,sizeof(jump_regs),sizeof(ram),physical)||
       (address>=0x20000000u&&(address<0x80000000u||address>=0xc0000000u))){
        write_windows_trace("invalid_jump_buffer=",address);native_exit(17u);
    }
    return ram+(physical>>2);
}
static void dispatch_pending_irq(){
    const uint32_t pending_status=mmio_state[0x70u>>2];
    const auto action=anyps1::plan_ps1_interrupt_dispatch(
        irq_active,
        irq_active ? pending_status&~irq_last_status : pending_status,
        mmio_state[0x74u>>2],
        cop0[12],irq_buffer,delay_remaining);
    if(irq_active)irq_last_status=pending_status;
    if(action==anyps1::Ps1InterruptDispatchAction::None)return;
    if(action==anyps1::Ps1InterruptDispatchAction::InvalidBuffer){
        write_windows_trace("invalid_irq_buffer=",irq_buffer);native_exit(17u);
    }
    if(action==anyps1::Ps1InterruptDispatchAction::InvalidDepth){
        write_windows_trace("invalid_irq_depth=",irq_active);native_exit(17u);
    }
    uint32_t* context=irq_context;
    const unsigned depth=irq_active;
    if(trace_irq_native){
        write_windows_trace("runtime_irq_dispatch_pc=",pc);
        write_windows_trace("runtime_irq_dispatch_status=",pending_status);
        write_windows_trace("runtime_irq_dispatch_target=",regs[31]);
        write_windows_trace("runtime_irq_dispatch_depth=",depth);
    }
    irq_saved_pc[depth]=pc;
    irq_last_status=pending_status;
    memcpy(irq_saved_regs[depth],regs,sizeof(regs));
    irq_saved_hi[depth]=hi_value;irq_saved_lo[depth]=lo_value;irq_saved_status[depth]=cop0[12];
    for(unsigned i=0;i<sizeof(jump_regs)/sizeof(jump_regs[0]);++i)regs[jump_regs[i]]=context[i];
    regs[29]=anyps1::select_ps1_interrupt_stack(context[1],irq_saved_regs[depth][29]);
    regs[2]=1;cop0[12]=anyps1::enter_ps1_exception_status(cop0[12]);
    ++irq_active;++irq_count;
    const uint32_t callback_resume=regs[31];
    const uint32_t callback=bios_events.take_pending_event_callback();
    if(begin_bios_event_callback(callback,callback_resume))return;
    pc=callback_resume;next_pc=pc+4u;pending_target=0u;delay_remaining=0u;
}
static bool copy_guest_memory(uint32_t destination,uint32_t source,uint32_t size){
    if(!anyps1::GuestMemoryRuntime::normalize_span(
           destination,size,sizeof(ram),destination)||
       !anyps1::GuestMemoryRuntime::normalize_span(
           source,size,sizeof(ram),source))return false;
    uint8_t* out=(uint8_t*)ram+destination;
    const uint8_t* in=(const uint8_t*)ram+source;
    if(out>in&&out<in+size){
        while(size){--size;out[size]=in[size];}
    }else{
        for(uint32_t index=0;index<size;++index)out[index]=in[index];
    }
    return true;
}
static bool copy_guest_string(uint32_t destination,uint32_t source,uint32_t& result){
    if(!anyps1::GuestMemoryRuntime::normalize_address(
           source,sizeof(ram),source))return false;
    if(!anyps1::GuestMemoryRuntime::normalize_address(
           destination,sizeof(ram),destination))return false;
    const uint8_t* bytes=(const uint8_t*)ram;
    uint32_t size=0;
    while(source+size<sizeof(ram)&&bytes[source+size]!=0)++size;
    if(source+size>=sizeof(ram)||!copy_guest_memory(destination,source,size+1u))return false;
    result=regs[4];return true;
}
static bool guest_file_path(uint32_t address,char* path,unsigned capacity){
    return anyps1::GuestFileRuntime::normalize_path(
        (const uint8_t*)ram,address,sizeof(ram),path,capacity,'\\');
}
static bool open_guest_file(uint32_t address,uint32_t& result){
    char path[512];
    if(!guest_file_path(address,path,sizeof(path)))return false;
    char* basename=path;
    char* bin_path=path;
    for(char* cursor=path;*cursor;++cursor){
        if(*cursor=='\\'||*cursor=='/'){basename=cursor+1;}
        char a=(cursor-path)>=3u?cursor[-3]:0;
        char b=(cursor-path)>=2u?cursor[-2]:0;
        char c=(cursor-path)>=1u?cursor[-1]:0;
        if((cursor-path)>=3u&&(a=='b'||a=='B')&&
           (b=='i'||b=='I')&&(c=='n'||c=='N')&&
           (*cursor=='\\'||*cursor=='/'))bin_path=cursor+1;
    }
    const char* candidates[]={bin_path,basename};
    void* handle=(void*)-1;
    for(const char* candidate:candidates){
        handle=CreateFileA(candidate,0x80000000u,1,0,3,0x80,0);
        if(handle!=(void*)-1)break;
        char executable_path[1024];
        const unsigned executable_length=
            GetModuleFileNameA(0,executable_path,sizeof(executable_path));
        if(!executable_length||executable_length>=sizeof(executable_path))continue;
        unsigned directory_length=executable_length;
        while(directory_length&&executable_path[directory_length-1]!='\\'&&
              executable_path[directory_length-1]!='/')--directory_length;
        unsigned candidate_length=0;
        while(candidate[candidate_length])++candidate_length;
        if(directory_length+candidate_length>=sizeof(executable_path))continue;
        for(unsigned index=0;index<candidate_length;++index)
            executable_path[directory_length+index]=candidate[index];
        executable_path[directory_length+candidate_length]=0;
        handle=CreateFileA(executable_path,0x80000000u,1,0,3,0x80,0);
        if(handle!=(void*)-1)break;
        if(module_disc_path(executable_path,sizeof(executable_path),"",candidate)){
            handle=CreateFileA(executable_path,0x80000000u,1,0,3,0x80,0);
            if(handle!=(void*)-1)break;
        }
        if(module_disc_path(executable_path,sizeof(executable_path),
                            "game.anyps1\\",candidate)){
            handle=CreateFileA(executable_path,0x80000000u,1,0,3,0x80,0);
            if(handle!=(void*)-1)break;
        }
    }
    if(handle==(void*)-1){result=0xffffffffu;return true;}
    for(unsigned slot=3u;slot<256u;++slot){
        if(!native_file_handles[slot]){
            native_file_handles[slot]=handle;
            result=slot;
            return true;
        }
    }
    CloseHandle(handle);result=0xffffffffu;return true;
}
static bool read_guest_file(uint32_t handle,uint32_t address,uint32_t size,uint32_t& result){
    if(handle>=256u||!native_file_handles[handle])return false;
    if(!anyps1::GuestMemoryRuntime::normalize_span(
           address,size,sizeof(ram),address)){
        result=0xffffffffu;return true;
    }
    uint32_t bytes=0;
    result=ReadFile(native_file_handles[handle],(uint8_t*)ram+address,size,&bytes,0)?bytes:0xffffffffu;
    return true;
}
static bool write_guest_file(uint32_t handle,uint32_t address,uint32_t size,uint32_t& result){
    uint32_t physical=0u;
    if(!anyps1::GuestFileRuntime::normalize_buffer(address,size,sizeof(ram),physical)){
        result=0xffffffffu;return true;
    }
    if(anyps1::GuestFileRuntime::is_standard_output(handle)){
        uint32_t bytes=0;
        void* output=GetStdHandle(handle==1u?0xfffffff5u:0xfffffff4u);
        result=WriteFile(output,(const uint8_t*)ram+physical,size,&bytes,0)?bytes:0xffffffffu;
        return true;
    }
    if(handle>=256u||!native_file_handles[handle])return false;
    uint32_t bytes=0;
    result=WriteFile(native_file_handles[handle],(const uint8_t*)ram+physical,size,&bytes,0)?bytes:0xffffffffu;
    return true;
}
static bool seek_guest_file(uint32_t handle,uint32_t offset,uint32_t method,uint32_t& result){
    if(handle>=256u||!native_file_handles[handle])return false;
    result=SetFilePointer(native_file_handles[handle],(int32_t)offset,0,method&3u);
    return true;
}
static bool close_guest_file(uint32_t handle,uint32_t& result){
    if(handle>=256u||!native_file_handles[handle])return false;
    CloseHandle(native_file_handles[handle]);native_file_handles[handle]=0;
    result=0;return true;
}
static bool load_guest_executable(
    uint32_t path_address,uint32_t stack_base,uint32_t stack_offset,
    uint32_t& entry,uint32_t& gp,uint32_t& sp){
    uint32_t handle=0,result=0;
    if(!open_guest_file(path_address,handle))return false;
    if(handle>=256u||!native_file_handles[handle])return false;
    uint8_t header[2048]{};
    uint32_t bytes=0;
    if(!ReadFile(native_file_handles[handle],header,sizeof(header),&bytes,0)||
       bytes!=sizeof(header)||header[0]!='P'||header[1]!='S'||
       header[2]!='-'||header[3]!='X'||header[4]!=' '||
       header[5]!='E'||header[6]!='X'||header[7]!='E')
        {CloseHandle(native_file_handles[handle]);native_file_handles[handle]=0;return false;}
    entry=*(uint32_t*)(header+0x10u);
    gp=*(uint32_t*)(header+0x14u);
    uint32_t load=*(uint32_t*)(header+0x18u)&0x1fffffffu;
    uint32_t size=*(uint32_t*)(header+0x1cu);
    uint32_t header_sp=*(uint32_t*)(header+0x30u)+*(uint32_t*)(header+0x34u);
    sp=stack_base?(stack_base+stack_offset):header_sp;
    if(!size||size%4u||load>=sizeof(ram)||size>sizeof(ram)-load||
       entry<(load|0x80000000u)||entry>=(load|0x80000000u)+size||
       (entry&3u)!=0u){
        CloseHandle(native_file_handles[handle]);native_file_handles[handle]=0;return false;
    }
    const bool read=ReadFile(native_file_handles[handle],(uint8_t*)ram+load,size,&bytes,0)&&bytes==size;
    if(!close_guest_file(handle,result)||!read)return false;
    return true;
}
static bool compare_guest_strings(
    uint32_t first,uint32_t second,uint32_t length,uint32_t& result){
    if(!anyps1::GuestMemoryRuntime::normalize_address(
           first,sizeof(ram),first)||
       !anyps1::GuestMemoryRuntime::normalize_address(
           second,sizeof(ram),second))return false;
    const uint8_t* bytes=(const uint8_t*)ram;
    for(uint32_t index=0;index<length;++index){
        if(first+index>=sizeof(ram)||second+index>=sizeof(ram))return false;
        const uint32_t left=bytes[first+index];
        const uint32_t right=bytes[second+index];
        if(left!=right){
            result=(uint32_t)(left-right);
            return true;
        }
        if(left==0u){result=0;return true;}
    }
    result=0;return true;
}
static bool compare_guest_strings_unbounded(
    uint32_t first,uint32_t second,uint32_t& result){
    return compare_guest_strings(first,second,sizeof(ram),result);
}
static void finish_bios_call(uint32_t vector,uint32_t function,uint32_t resume){
    if(trace_bios_events_native||native_contains(trace_categories_native,"bios")){
        write_windows_trace("runtime_bios_call_vector=",vector);
        write_windows_trace("runtime_bios_call_function=",function);
        write_windows_trace("runtime_bios_call_pc=",pc);
        write_windows_trace("runtime_bios_call_a0=",regs[4]);
        write_windows_trace("runtime_bios_call_a1=",regs[5]);
        write_windows_trace("runtime_bios_call_a2=",regs[6]);
        write_windows_trace("runtime_bios_call_a3=",regs[7]);
    }
    if(trace_bios_events_native&&vector==0xb0u&&
       (function>=0x07u&&function<=0x16u)){
        write_windows_trace("runtime_bios_event_function=",function);
        write_windows_trace("runtime_bios_event_pc=",pc);
        write_windows_trace("runtime_bios_event_resume=",resume);
        write_windows_trace("runtime_bios_event_a0=",regs[4]);
        write_windows_trace("runtime_bios_event_a1=",regs[5]);
        write_windows_trace("runtime_bios_event_a2=",regs[6]);
        write_windows_trace("runtime_bios_event_a3=",regs[7]);
    }
    if(!host_bios_supported(vector,function)){
        write_windows_trace("unsupported_bios_vector=",vector);
        write_windows_trace("unsupported_bios_function=",function);
        write_windows_trace("unsupported_bios_pc=",pc);
        write_windows_trace("unsupported_bios_a0=",regs[4]);
        write_windows_trace("unsupported_bios_a1=",regs[5]);
        write_windows_trace("unsupported_bios_a2=",regs[6]);
        write_windows_trace("unsupported_bios_a3=",regs[7]);
        if((regs[5]&0x1fffffffu)<sizeof(ram))
            write_windows_trace("unsupported_bios_a1_word=",ram[(regs[5]&0x1fffffffu)>>2]);
        native_exit(17u);
    }
    write_windows_trace("runtime_pad_milestone_init=",regs[4]);
    if(vector==0xa0u&&function==0x00u){
        if(!open_guest_file(regs[4],regs[2]))regs[2]=0xffffffffu;
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x01u){
        if(!seek_guest_file(regs[4],regs[5],regs[6],regs[2]))regs[2]=0xffffffffu;
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x02u){
        if(!read_guest_file(regs[4],regs[5],regs[6],regs[2]))regs[2]=0xffffffffu;
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x03u){
        if(!write_guest_file(regs[4],regs[5],regs[6],regs[2]))regs[2]=0xffffffffu;
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x04u){
        if(!close_guest_file(regs[4],regs[2]))regs[2]=0xffffffffu;
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x13u){
        uint32_t* context=jump_buffer(regs[4]);
        for(unsigned i=0;i<sizeof(jump_regs)/sizeof(jump_regs[0]);++i)context[i]=regs[jump_regs[i]];
    }else if(vector==0xa0u&&function==0x72u){
        cd_port.remove();xa_decoder_native={};xa_resampler_native={};
    }else if(vector==0xa0u&&function==0x49u){
        regs[2]=(uint32_t)host_mmio_write(0x1F801810u,regs[4]);
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x17u){
        if(!compare_guest_strings_unbounded(regs[4],regs[5],regs[2])){
            write_windows_trace("invalid_bios_string_compare_first=",regs[4]);
            write_windows_trace("invalid_bios_string_compare_second=",regs[5]);
            native_exit(17u);
        }
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x18u){
        if(!compare_guest_strings(regs[4],regs[5],regs[6],regs[2])){
            write_windows_trace("invalid_bios_string_compare_first=",regs[4]);
            write_windows_trace("invalid_bios_string_compare_second=",regs[5]);
            write_windows_trace("invalid_bios_string_compare_size=",regs[6]);
            native_exit(17u);
        }
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x19u){
        if(!copy_guest_string(regs[4],regs[5],regs[2])){
            write_windows_trace("invalid_bios_string_copy_destination=",regs[4]);
            write_windows_trace("invalid_bios_string_copy_source=",regs[5]);
            native_exit(17u);
        }
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x1bu){
        uint32_t address=0;
        if(!anyps1::GuestMemoryRuntime::normalize_address(
               regs[4],sizeof(ram),address)){
            write_windows_trace("invalid_bios_strlen_address=",regs[4]);
            native_exit(17u);
        }
        uint32_t length=0;
        while(address+length<sizeof(ram)&&((uint8_t*)ram)[address+length])++length;
        if(address+length>=sizeof(ram)){
            write_windows_trace("unterminated_bios_string=",regs[4]);
            native_exit(17u);
        }
        regs[2]=length;
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x2au){
        if(!copy_guest_memory(regs[4],regs[5],regs[6])){
            write_windows_trace("invalid_bios_memory_copy_destination=",regs[4]);
            write_windows_trace("invalid_bios_memory_copy_source=",regs[5]);
            write_windows_trace("invalid_bios_memory_copy_size=",regs[6]);
            native_exit(17u);
        }
        regs[2]=regs[4];
    }else if(vector==0xa0u&&function==0x2bu){
        uint32_t address=0,value=regs[5]&0xffu,size=regs[6];
        if(!anyps1::GuestMemoryRuntime::normalize_span(
               regs[4],size,sizeof(ram),address)){
            write_windows_trace("invalid_bios_memset_destination=",regs[4]);
            write_windows_trace("invalid_bios_memset_size=",size);
            native_exit(17u);
        }
        for(uint32_t index=0;index<size;++index)((uint8_t*)ram)[address+index]=(uint8_t)value;
        regs[2]=regs[4];
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x2fu){
        bios_random_seed_native=bios_random_seed_native*0x41c64e6du+0x3039u;
        regs[2]=(bios_random_seed_native>>16)&0x7fffu;
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x30u){
        bios_random_seed_native=regs[4];
        regs[2]=0;
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x39u){
        if(!anyps1::initialize_ps1_bios_heap(
               ram,sizeof(ram)/sizeof(ram[0]),regs[4],regs[5])){
            write_windows_trace("invalid_bios_heap_address=",regs[4]);
            native_exit(17u);
        }
        regs[2]=0;
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x28u){
        uint32_t address=regs[4]&0x1fffffffu,size=regs[5];
        if(address>=sizeof(ram)||size>sizeof(ram)-address){
            write_windows_trace("invalid_bios_bzero_destination=",regs[4]);
            write_windows_trace("invalid_bios_bzero_size=",size);
            native_exit(17u);
        }
        for(uint32_t index=0;index<size;++index)((uint8_t*)ram)[address+index]=0;
        regs[2]=regs[4];
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x43u){
        uint32_t physical=regs[4]&0x1fffffffu;
        if(physical>sizeof(ram)-40u){
            write_windows_trace("invalid_bios_exec_address=",regs[4]);
            native_exit(17u);
        }
        uint32_t entry=ram[physical>>2];
        uint32_t gp=ram[(physical>>2)+1u];
        uint32_t sp=ram[(physical>>2)+8u];
        uint32_t fp=ram[(physical>>2)+9u];
        uint32_t entry_physical=entry&0x1fffffffu;
        uint32_t sp_physical=sp&0x1fffffffu;
        if((entry&3u)||entry_physical<0x10000u||entry_physical>=sizeof(ram)||
           sp_physical>=sizeof(ram)||(sp&3u)!=0){
            write_windows_trace("invalid_bios_exec_entry=",entry);
            write_windows_trace("invalid_bios_exec_stack=",sp);
            native_exit(17u);
        }
        uint32_t argc=regs[5],argv=regs[6];
        regs[2]=0;regs[4]=argc;regs[5]=argv;
        regs[28]=gp;regs[29]=sp;regs[30]=fp;
        pending_target=0;delay_remaining=0;next_pc=entry;regs[0]=0;
        return;
    }else if(vector==0xa0u&&function==0x51u){
        uint32_t entry=0,gp=0,sp=0;
        if(!load_guest_executable(regs[4],regs[5],regs[6],entry,gp,sp)){
            write_windows_trace("invalid_bios_load_exec_path=",regs[4]);
            native_exit(17u);
        }
        regs[28]=gp;regs[29]=sp;
        pending_target=0;delay_remaining=0;
        next_pc=entry;regs[0]=0;
        return;
    }else if(vector==0xb0u&&function==0x32u){
        if(open_guest_file(regs[4],regs[2])){
            next_pc=resume;delay_remaining=0;return;
        }
    }else if(vector==0xb0u&&function==0x33u){
        if(seek_guest_file(regs[4],regs[5],regs[6],regs[2])){
            next_pc=resume;delay_remaining=0;return;
        }
    }else if(vector==0xb0u&&function==0x34u){
        if(read_guest_file(regs[4],regs[5],regs[6],regs[2])){
            next_pc=resume;delay_remaining=0;return;
        }
    }else if(vector==0xb0u&&function==0x35u){
        if(write_guest_file(regs[4],regs[5],regs[6],regs[2])){
            next_pc=resume;delay_remaining=0;return;
        }
    }else if(vector==0xb0u&&function==0x36u){
        if(close_guest_file(regs[4],regs[2])){
            next_pc=resume;delay_remaining=0;return;
        }
    }else if(vector==0xb0u&&(function==0x56u||function==0x57u)){
        regs[2]=bios_tables.initialize(
            function==0x56u?0xc0u:0xb0u,ram,sizeof(ram)/sizeof(ram[0]));
    }else if(vector==0xb0u&&function==0x12u){
        int pad_initialize_status=pad_runtime.initialize(
            regs[4],regs[5],regs[6],regs[7]);
        if(pad_initialize_status){
            write_windows_trace(
                "runtime_pad_initialize_error=",
                (uint32_t)pad_initialize_status);
            native_exit(17u);
        }
    }else if(vector==0xb0u&&function==0x13u){
        pad_runtime.start();
    }else if(vector==0xb0u&&function==0x14u){
        pad_runtime.stop();
    }else if(vector==0xb0u&&function==0x19u){
        uint32_t* context=jump_buffer(regs[4]);
        memcpy(irq_context,context,sizeof(irq_context));
        irq_buffer=regs[4];
    }else if(vector==0xb0u&&function==0x18u){
        irq_buffer=0;
    }else if(vector==0xb0u&&function==0x17u){
        if(!irq_active){next_pc=regs[31];pending_target=regs[31];delay_remaining=0u;return;}
        const unsigned depth=--irq_active;
        if(trace_irq_native){
            write_windows_trace("runtime_irq_return_pc=",pc);
            write_windows_trace("runtime_irq_return_saved_pc=",irq_saved_pc[depth]);
            write_windows_trace("runtime_irq_return_depth=",depth);
        }
        memcpy(regs,irq_saved_regs[depth],sizeof(regs));
        hi_value=irq_saved_hi[depth];lo_value=irq_saved_lo[depth];cop0[12]=irq_saved_status[depth];
        if(!irq_active)irq_last_status=0;
        next_pc=irq_saved_pc[depth];delay_remaining=0;return;
    }else if(vector==0xb0u&&(function==0x4au||function==0x4bu||function==0x4cu||function==0x4du||function==0x4eu||function==0x4fu||function==0x50u||function==0x5cu||function==0x5du)){
        if(function==0x4au)regs[2]=joy_port.bios_init(regs[4]);
        else if(function==0x4bu)regs[2]=joy_port.bios_start();
        else if(function==0x4cu)regs[2]=joy_port.bios_stop();
        else if(function==0x4du)regs[2]=(uint32_t)joy_port.bios_info(regs[4]);
        else if(function==0x4eu||function==0x4fu){
            uint32_t address=regs[6]&0x1fffffffu;
            if(address>sizeof(ram)-128u)regs[2]=0;
            else if(function==0x4eu)regs[2]=(uint32_t)joy_port.bios_write(
                regs[4],regs[5],(const uint8_t*)ram+address,128u);
            else regs[2]=(uint32_t)joy_port.bios_read(
                regs[4],regs[5],(uint8_t*)ram+address,128u);
        }else if(function==0x50u){joy_port.bios_allow_new();regs[2]=0;}
        else if(function==0x5cu)regs[2]=joy_port.bios_status(regs[4]&1u);
        else regs[2]=joy_port.bios_wait(regs[4]&1u);
    }else if(vector==0xb0u&&(function==0x32u||function==0x33u||function==0x34u||function==0x35u||function==0x36u||function==0x37u||function==0x45u)){
        regs[2]=0;
    }else if(vector==0xb0u&&(function==0x12u||function==0x13u||function==0x14u||function==0x15u||function==0x16u)){
        regs[2]=0;
    }else if(vector==0xb0u&&(function==0x02u||function==0x04u||function==0x05u)){
        regs[2]=0;
    }else if(vector==0xc0u&&
             anyps1::build_ps1_bios_execution_plan(vector,function).effect==
                 anyps1::Ps1BiosEffect::InitializeMemory){
        if(!bios_tables.initialize_system(ram,sizeof(ram)/sizeof(ram[0]))){
            write_windows_trace("bios_sys_init_memory_failed=",0u);
            native_exit(17u);
        }
        bios_events={};
        regs[2]=0;
    }else if(vector==0xc0u&&function==0x0au){
        regs[2]=0;
    }else     if(vector==0xb0u&&(function>=0x07u&&function<=0x0du)){
        regs[2]=function==0x07u
            ? bios_events.deliver_event(regs[4],regs[5])
            : function==0x08u
            ? bios_events.open_event(regs[4],regs[5],regs[6],regs[7])
            : function==0x09u
            ? bios_events.close_event(regs[4])
            : function==0x0au||function==0x0bu
            ? bios_events.test_event(regs[4])
            : function==0x0cu
            ? bios_events.enable_event(regs[4])
            : bios_events.disable_event(regs[4]);
        if(trace_bios_events_native)
            write_windows_trace("runtime_bios_event_v0=",regs[2]);
        if(function==0x07u){
            const uint32_t callback=bios_events.take_event_callback(
                regs[4],regs[5]);
            if(begin_bios_event_callback(callback,resume))return;
        }
        next_pc=resume;delay_remaining=0;return;
    }
    regs[2]=0;next_pc=resume;delay_remaining=0;
    if(trace_bios_events_native||native_contains(trace_categories_native,"bios"))
        write_windows_trace("runtime_bios_result=",regs[2]);
}
)";
    source << "extern \"C\" void native_execute_ir(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);\n";
    source << "extern \"C\" void execute_windows_delay_slot(uint32_t);\n";
    source << "extern \"C\" void native_execute_ir(uint32_t kind,uint32_t address,uint32_t word,uint32_t rs,uint32_t rt,uint32_t rd,uint32_t shamt,uint32_t immediate,uint32_t target,uint32_t size_value,uint32_t special){\n";
    source << "switch(kind){\n";
    source << "case 1:return;\n";
    source << "case 2:\n";
    source << "if(special==0)regs[rd]=regs[rt]<<shamt;\n";
    source << "else if(special==2)regs[rd]=regs[rt]>>shamt;\n";
    source << "else if(special==3)regs[rd]=(uint32_t)((int32_t)regs[rt]>>shamt);\n";
    source << "else if(special==4)regs[rd]=regs[rt]<<(regs[rs]&31u);\n";
    source << "else if(special==6)regs[rd]=regs[rt]>>(regs[rs]&31u);\n";
    source << "else regs[rd]=(uint32_t)((int32_t)regs[rt]>>(regs[rs]&31u));\n";
    source << "return;\n";
    source << "case 3:\n";
    source << "if(special==33||special==32)regs[rd]=regs[rs]+regs[rt];\n";
    source << "else regs[rd]=regs[rs]-regs[rt];\n";
    source << "return;\n";
    source << "case 4:\n";
    source << "if(special==36)regs[rd]=regs[rs]&regs[rt];\n";
    source << "else if(special==37)regs[rd]=regs[rs]|regs[rt];\n";
    source << "else if(special==38)regs[rd]=regs[rs]^regs[rt];\n";
    source << "else regs[rd]=~(regs[rs]|regs[rt]);\n";
    source << "return;\n";
    source << "case 5:\n";
    source << "if(special==42)regs[rd]=(int32_t)regs[rs]<(int32_t)regs[rt]?1u:0u;\n";
    source << "else regs[rd]=regs[rs]<regs[rt]?1u:0u;\n";
    source << "return;\n";
    source << "case 6:\n";
    source << "{uint64_t value=special==24?(uint64_t)((int64_t)(int32_t)regs[rs]*(int32_t)regs[rt]):(uint64_t)regs[rs]*(uint64_t)regs[rt];lo_value=(uint32_t)value;hi_value=(uint32_t)(value>>32u);}\n";
    source << "return;\n";
    source << "case 7:\n";
    source << "if(regs[rt]!=0){if(special==26){lo_value=(uint32_t)((int32_t)regs[rs]/(int32_t)regs[rt]);hi_value=(uint32_t)((int32_t)regs[rs]%(int32_t)regs[rt]);}else{lo_value=regs[rs]/regs[rt];hi_value=regs[rs]%regs[rt];}}\n";
    source << "return;\n";
    source << "case 8:\n";
    source << "if(special==16)regs[rd]=hi_value;else if(special==17)hi_value=regs[rs];else if(special==18)regs[rd]=lo_value;else lo_value=regs[rs];\n";
    source << "return;\n";
    source << "case 9:\n";
    source << "{uint32_t cop_rs=(word>>21)&31u;uint32_t cop_rd=(word>>11)&31u;uint32_t function=word&63u;\n";
    source << "if(cop_rs==8u||cop_rs==12u){uint32_t take=((cop0[12]&1u)!=0u)==((rt&1u)!=0u);if(take){uint32_t branch_target=address+4u+(uint32_t)(int32_t)(int16_t)immediate*4u;pending_target=branch_target;delay_remaining=2u;}}\n";
    source << "else if(cop_rs==0u||cop_rs==2u)regs[rt]=cop0[cop_rd];\n";
    source << "else if(cop_rs==4u||cop_rs==6u)cop0[cop_rd]=regs[rt];\n";
    source << "else if(cop_rs==16u){if(function==0x10u)cop0[12]=anyps1::restore_ps1_exception_status(cop0[12]);else if(function==0x01u||function==0x02u||function==0x06u||function==0x08u){}else{write_windows_trace(\"unsupported_cop0_word=\",word);native_exit(16u);}}\n";
    source << "else{write_windows_trace(\"unsupported_cop0_word=\",word);native_exit(16u);}}\n";
    source << "return;\n";
    source << "case 11:\n";
    source << "{uint32_t cop_rs=(word>>21)&31u;uint32_t cop_rd=(word>>11)&31u;uint32_t function=word&63u;\n";
    source << "if(cop_rs==0)regs[rt]=gte_data[cop_rd];\n";
    source << "else if(cop_rs==2)regs[rt]=gte_ctrl[cop_rd];\n";
    source << "else if(cop_rs==4)gte_data[cop_rd]=regs[rt];\n";
    source << "else if(cop_rs==6)gte_ctrl[cop_rd]=regs[rt];\n";
    source << "else if(cop_rs>=16u){if(anyps1_gte_execute(word,gte_data,gte_ctrl)==0){write_windows_trace(\"unsupported_cop2_word=\",word);native_exit(16u);}}\n";
    source << "else{write_windows_trace(\"unsupported_cop2_word=\",word);native_exit(16u);}\n";
    source << "return;}\n";
    source << "case 13:\n";
    source << "if((word>>26)==8||((word>>26)==9))regs[rt]=regs[rs]+(uint32_t)(int32_t)(int16_t)immediate;\n";
    source << "else if((word>>26)==10)regs[rt]=(int32_t)regs[rs]<(int32_t)(int16_t)immediate?1u:0u;\n";
    source << "else if((word>>26)==11)regs[rt]=regs[rs]<((uint32_t)(uint16_t)immediate)?1u:0u;\n";
    source << "else if((word>>26)==12)regs[rt]=regs[rs]&immediate;\n";
    source << "else if((word>>26)==13)regs[rt]=regs[rs]|immediate;\n";
    source << "else if((word>>26)==14)regs[rt]=regs[rs]^immediate;\n";
    source << "else if((word>>26)==15)regs[rt]=immediate<<16;\n";
    source << "return;\n";
    source << "case 14:\n";
    source << "{uint32_t take=0;bool linked=false;if((word>>26)==4)take=regs[rs]==regs[rt];else if((word>>26)==5)take=regs[rs]!=regs[rt];else if((word>>26)==6)take=(int32_t)regs[rs]<=0;else if((word>>26)==7)take=(int32_t)regs[rs]>0;else if((word>>26)==1u){uint32_t rt=(word>>16)&31u;if(rt==0u)take=(int32_t)regs[rs]<0;else if(rt==1u)take=(int32_t)regs[rs]>=0;else if(rt==16u){regs[31]=address+8u;linked=true;take=(int32_t)regs[rs]<0;}else if(rt==17u){regs[31]=address+8u;linked=true;take=(int32_t)regs[rs]>=0;}}else if((word>>26)==0x12u){uint32_t cop_rs=(word>>21)&31u;uint32_t bc_rt=(word>>16)&31u;if((cop_rs==8u||cop_rs==12u)&&bc_rt<=3u){take=((gte_data[31]&0x80000000u)!=0u)==((bc_rt&1u)!=0u);}}if(take){if(linked)anyps1_host_loop_trace_guest_call(address,target,regs[31]);pending_target=target;delay_remaining=2u;}}\n";
    source << "return;\n";
    source << "case 15:\n";
    source << "{uint32_t vector=is_bios_target(target)?bios_vector(target):0u;if(vector){if((word>>26)==3u)regs[31]=address+8u;execute_windows_delay_slot(address+4u);finish_bios_call(vector,bios_function(target),regs[31]);return;}}\n";
    source << "if(target==0x32u||target==0x33u||target==0x34u||target==0x35u||target==0x36u){if((word>>26)==3)regs[31]=address+8u;uint32_t vector=target;uint32_t fd=regs[4];if(vector==0x32u){uint32_t path_address=regs[4]&0x1FFFFFFFu;char path_native[260];uint32_t path_index=0u;while(path_index<259u&&path_address+path_index<0x00200000u){char ch=(char)*((uint8_t*)ram+(path_address+path_index));path_native[path_index++]=ch;if(ch==0)break;}path_native[path_index<260u?path_index:259u]=0;if(path_index==0u||path_native[0]==0)regs[2]=0xffffffffu;else{void* handle_native=CreateFileA(path_native,(uint32_t)(regs[5]&0x3u)==1u?0x40000000u:0x80000000u,1u,0,regs[5]&0x1u?2u:3u,0x80u,0);if(handle_native==(void*)-1)regs[2]=0xffffffffu;else{uint32_t slot=1u;for(;slot<256u&&native_file_handles[slot]!=0;++slot);if(slot>=256u){CloseHandle(handle_native);regs[2]=0xffffffffu;}else{native_file_handles[slot]=handle_native;regs[2]=slot;}}}}else if(vector==0x33u){uint32_t distance=regs[5];uint32_t method=regs[6]&3u;uint32_t handle_slot=fd;if(handle_slot>=256u||native_file_handles[handle_slot]==0)regs[2]=0xffffffffu;else{int32_t result=(int32_t)SetFilePointer(native_file_handles[handle_slot],(int32_t)distance,0,method);regs[2]=(uint32_t)result;}}else if(vector==0x34u){uint32_t handle_slot=fd;uint32_t buffer_address=regs[5]&0x1FFFFFFFu;uint32_t size=regs[6];if(handle_slot>=256u||native_file_handles[handle_slot]==0||buffer_address+size>0x00200000u)regs[2]=0xffffffffu;else{uint32_t bytes=0;if(ReadFile(native_file_handles[handle_slot],(void*)((uint8_t*)ram+buffer_address),size,&bytes,0))regs[2]=bytes;else regs[2]=0xffffffffu;}}else if(vector==0x35u){uint32_t handle_slot=fd;uint32_t buffer_address=regs[5]&0x1FFFFFFFu;uint32_t size=regs[6];if(handle_slot>=256u||native_file_handles[handle_slot]==0||buffer_address+size>0x00200000u)regs[2]=0xffffffffu;else{uint32_t bytes=0;if(WriteFile(native_file_handles[handle_slot],(const void*)((uint8_t*)ram+buffer_address),size,&bytes,0))regs[2]=bytes;else regs[2]=0xffffffffu;}}else if(vector==0x36u){uint32_t handle_slot=fd;if(handle_slot>=256u||native_file_handles[handle_slot]==0)regs[2]=0xffffffffu;else{CloseHandle(native_file_handles[handle_slot]);native_file_handles[handle_slot]=0;regs[2]=0u;}}pending_target=address+8u;delay_remaining=2u;return;}\n";
    source << "if((word>>26)==3){regs[31]=address+8u;if(target<0x100u||target>=0x80010000u){anyps1_host_loop_trace_guest_call(address,target,regs[31]);pending_target=target;delay_remaining=2u;}else{write_windows_trace(\"invalid_static_jal_target=\",target);native_exit(17u);}}else if(target<0x100u||target>=0x80010000u){pending_target=target;delay_remaining=2u;}else{write_windows_trace(\"invalid_static_jal_target=\",target);native_exit(17u);}\n";
    source << "return;\n";
    source << "case 16:\n";
    source << "{uint32_t raw_target=regs[rs];uint32_t target=canonical_program_target(raw_target);if(!is_bios_target(raw_target)&&target!=raw_target){if(rs==31u)anyps1_host_loop_trace_guest_return(address,target);trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;execute_windows_delay_slot(address+4u);pending_target=target;next_pc=target;delay_remaining=0u;return;}}\n";
    source << "{uint32_t target=regs[rs];if(rs==31u)anyps1_host_loop_trace_guest_return(address,target);trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;write_windows_trace(\"jr_source_pc=\",address);write_windows_trace(\"jr_target_register=\",rs);write_windows_trace(\"jr_target_value=\",target);write_windows_trace(\"jr_stack_depth=\",native_call_depth);}\n";
    source << "{uint32_t target=regs[rs];if(target==bios_event_callback_return){if(!continue_pending_bios_event_callback())restore_bios_event_callback_context();return;}}\n";
    source << "{uint32_t target=regs[rs];uint32_t vector=is_bios_target(target)?bios_vector(target):0u;if(vector){execute_windows_delay_slot(address+4u);finish_bios_call(vector,bios_function(target),regs[31]);return;} }\n";
    source << "{uint32_t target=regs[rs];uint32_t vector=target<0x100u?target:(target&0xFF000000u)>>24u;if(vector==0xA0u){uint32_t function=regs[9];if(function==0x00u){uint32_t path_address=regs[4]&0x1FFFFFFFu;char path_native[260];uint32_t path_index=0u;while(path_index<259u&&path_address+path_index<0x00200000u){char ch=(char)*((uint8_t*)ram+(path_address+path_index));path_native[path_index++]=ch;if(ch==0)break;}path_native[path_index<260u?path_index:259u]=0;void* handle_native=CreateFileA(path_native,regs[5]&0x1u?0x40000000u:0x80000000u,1u,0,regs[5]&0x1u?2u:3u,0x80u,0);if(handle_native==(void*)-1)regs[2]=0xffffffffu;else{uint32_t slot=1u;for(;slot<256u&&native_file_handles[slot]!=0;++slot);if(slot<256u){native_file_handles[slot]=handle_native;regs[2]=slot;}else{CloseHandle(handle_native);regs[2]=0xffffffffu;}}}else if(function==0x01u){uint32_t fd=regs[4];uint32_t distance=regs[5];uint32_t method=regs[6]&3u;if(fd>=256u||native_file_handles[fd]==0)regs[2]=0xffffffffu;else regs[2]=(uint32_t)SetFilePointer(native_file_handles[fd],(int32_t)distance,0,method);}else if(function==0x02u){uint32_t fd=regs[4];uint32_t address=regs[5]&0x1FFFFFFFu;uint32_t size=regs[6];if(fd>=256u||native_file_handles[fd]==0||address+size>0x00200000u)regs[2]=0xffffffffu;else{uint32_t bytes=0;if(ReadFile(native_file_handles[fd],(void*)((uint8_t*)ram+address),size,&bytes,0))regs[2]=bytes;else regs[2]=0xffffffffu;}}else if(function==0x03u){uint32_t fd=regs[4];uint32_t address=regs[5]&0x1FFFFFFFu;uint32_t size=regs[6];if(fd>=256u||native_file_handles[fd]==0||address+size>0x00200000u)regs[2]=0xffffffffu;else{uint32_t bytes=0;if(WriteFile(native_file_handles[fd],(const void*)((uint8_t*)ram+address),size,&bytes,0))regs[2]=bytes;else regs[2]=0xffffffffu;}}else if(function==0x04u){uint32_t fd=regs[4];if(fd>=256u||native_file_handles[fd]==0)regs[2]=0xffffffffu;else{CloseHandle(native_file_handles[fd]);native_file_handles[fd]=0;regs[2]=0u;}}pending_target=address+8u;delay_remaining=2u;return;}}\n";
    source << "{uint32_t target=regs[rs];trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;execute_windows_delay_slot(address+4u);uint32_t vector=target<0x100u?target:(target&0xFF000000u)>>24u;if(target==0u||(target>=0x00200000u&&target<0x80010000u)){write_windows_trace(\"runtime_error_invalid_jr_pc=\",address);write_windows_trace(\"runtime_error_invalid_jr_target=\",target);write_windows_trace(\"runtime_error_invalid_jr_register=\",rs);write_windows_trace(\"runtime_error_invalid_jr_stack_depth=\",native_call_depth);native_exit(17u);}if(vector==0xB0u||vector==0xC0u){uint32_t function=regs[9];if(host_bios_supported(vector,function)){regs[2]=0u;pending_target=address+8u;delay_remaining=2u;}else{write_windows_trace(\"bios_pc=\",address);write_windows_trace(\"unsupported_bios_vector=\",vector);write_windows_trace(\"unsupported_bios_function=\",function);native_exit(17u);}}else if(vector==0xA0u){write_windows_trace(\"bios_pc=\",address);write_windows_trace(\"unsupported_bios_vector=\",vector);write_windows_trace(\"unsupported_bios_function=\",regs[9]);native_exit(17u);}else{pending_target=target;next_pc=target;delay_remaining=0u;}return;}\n";
    source << "return;\n";
    source << "case 17:\n";
    source << "{uint32_t raw_target=regs[rs];uint32_t target=canonical_program_target(raw_target);if(!is_bios_target(raw_target)&&target!=raw_target){regs[rd]=address+8u;anyps1_host_loop_trace_guest_call(address,target,regs[rd]);trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;execute_windows_delay_slot(address+4u);pending_target=target;next_pc=target;delay_remaining=0u;return;}}\n";
    source << "{uint32_t target=regs[rs];uint32_t vector=is_bios_target(target)?bios_vector(target):0u;if(vector){if(rd)regs[rd]=address+8u;execute_windows_delay_slot(address+4u);finish_bios_call(vector,bios_function(target),regs[31]);return;} }\n";
    source << "{uint32_t target=regs[rs];trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;execute_windows_delay_slot(address+4u);uint32_t vector=target<0x100u?target:(target&0xFF000000u)>>24u;if(target==0u||(target>=0x00200000u&&target<0x80010000u)){write_windows_trace(\"runtime_error_invalid_jalr_pc=\",address);write_windows_trace(\"runtime_error_invalid_jalr_target=\",target);write_windows_trace(\"runtime_error_invalid_jalr_register=\",rs);write_windows_trace(\"runtime_error_invalid_jalr_stack_depth=\",native_call_depth);if(address>=0x80010000u&&address<0x80020000u){write_windows_trace(\"runtime_error_invalid_jalr_overlay_word=\",ram[0xA0000u>>2u]);}native_exit(17u);}if(vector==0xB0u||vector==0xC0u){uint32_t function=regs[9];if(host_bios_supported(vector,function)){regs[rd]=address+8u;regs[2]=0u;pending_target=address+8u;delay_remaining=2u;return;}write_windows_trace(\"bios_pc=\",address);write_windows_trace(\"unsupported_bios_vector=\",vector);write_windows_trace(\"unsupported_bios_function=\",function);native_exit(17u);}}\n";
    source << "regs[rd]=address+8u;anyps1_host_loop_trace_guest_call(address,trace_target_value,regs[rd]);pending_target=trace_target_value;next_pc=trace_target_value;delay_remaining=0u;\n";
    source << "return;\n";
    source << R"(case 18: case 19:{
        const uint32_t ea=(regs[rs]+(int16_t)immediate)&0x1fffffffu, opcode=word>>26;
        const bool load=kind==18;
        uint32_t value=regs[rt];
        if(ea==0x1ffe0130u){
            if(load)regs[rt]=host_mmio_read(ea);
            else{
                if(opcode==0x28u)value&=0xffu;
                else if(opcode==0x29u)value&=0xffffu;
                if(host_mmio_write(ea,value))native_exit(17u);
            }
            return;
        }
        if(ea>=0x1fc00000u){if(load)regs[rt]=0;return;}
        if(ea>=0x1f801000u && ea<0x1f802000u){
            if(opcode==0x22u || opcode==0x26u || opcode==0x2au || opcode==0x2eu){
                write_windows_trace(load?"unsupported_mmio_load_address=":"unsupported_mmio_store_address=",ea);
                native_exit(17u);return;
            }
            if(load)value=host_mmio_read(ea);
            else{
                if(opcode==0x28u)value&=0xffu;
                else if(opcode==0x29u)value&=0xffffu;
                int status=host_mmio_write(ea,value);
                if(status){
                    write_windows_trace("mmio_store_error_address=",ea);
                    write_windows_trace("mmio_store_error_value=",value);
                    write_windows_trace("mmio_store_error_status=",status);
                    native_exit(17u);
                }
                return;
            }
        }else{
            uint32_t* cell;
            if(ea>=0x10000000u && ea<0x10010000u &&
               size_value<=0x10010000u-ea)
                cell=(uint32_t*)(bios_stub_memory+(ea-0x10000000u));
            else if(ea<0x00900000u)cell=&ram[(ea&0x1fffffu)>>2];
            else if(ea>=0x1f800000u && ea<0x1f800400u)cell=&scratchpad[(ea&1023u)>>2];
            else{write_windows_trace(load?"invalid_load_address=":"invalid_store_address=",ea);native_exit(17u);return;}
            const uint32_t shift=(ea&3u)*8u;
            if(opcode==0x22u){const unsigned n=24u-shift;regs[rt]=(value&~(~0u<<n))|(*cell<<n);return;}
            if(opcode==0x26u){regs[rt]=(value&~(~0u>>shift))|(*cell>>shift);return;}
            if(opcode==0x2au){const unsigned n=24u-shift;*cell=(*cell&~(~0u>>n))|(value>>n);return;}
            if(opcode==0x2eu){*cell=(*cell&~(~0u<<shift))|(value<<shift);return;}
            if(ea&(size_value-1u)){write_windows_trace(load?"unaligned_load_address=":"unaligned_store_address=",ea);native_exit(17u);return;}
            if(load)value=*cell>>shift;
            else{
                if(native_trace_ram_enabled(ea)){
                    write_windows_trace("runtime_ram_store_pc=",address);
                    write_windows_trace("runtime_ram_store_address=",ea);
                    write_windows_trace("runtime_ram_store_value=",value);
                }
                const uint32_t mask=size_value==1?255u:size_value==2?65535u:~0u;
                *cell=(*cell&~(mask<<shift))|((value&mask)<<shift);
                return;
            }
        }
        if(load&&native_trace_ram_enabled(ea)&&
           (!trace_ram_value_seen_native||
            value!=trace_ram_last_value_native)){
            write_windows_trace("runtime_ram_load_pc=",address);
            write_windows_trace("runtime_ram_load_address=",ea);
            write_windows_trace("runtime_ram_load_value=",value);
            trace_ram_last_value_native=value;
            trace_ram_value_seen_native=1u;
        }
        if(size_value==1)value=opcode==0x20u?(uint32_t)(int8_t)value:(uint8_t)value;
        if(size_value==2)value=opcode==0x21u?(uint32_t)(int16_t)value:(uint16_t)value;
        regs[rt]=value;
        return;
    }
)";
    source << "case 20:\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;uint32_t cop_rd=rt;uint32_t opcode=(word>>26)&63u;uint32_t cop_rs=(word>>21)&31u;if(opcode==0x30u){uint32_t value=ea<0x00200000u?ram[ea>>2u]:0u;cop0[cop_rd]=value;}else if(opcode==0x33u)cop3_data[cop_rd]=ea<0x00200000u?ram[ea>>2u]:0u;else if(opcode==0x32u)gte_data[cop_rd]=ea<0x00200000u?ram[ea>>2u]:0u;else if(opcode==0x10u&&(cop_rs!=0u&&cop_rs!=2u&&cop_rs!=4u&&cop_rs!=6u&&cop_rs!=16u)){write_windows_trace(\"unsupported_cop0_word=\",word);native_exit(16u);}else if(ea>=0x1F800000u&&ea<0x1F800400u){}else{write_windows_trace(\"cop_load_address=\",ea);native_exit(17u);}}\n";
    source << "return;\n";
    source << "case 21:\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;uint32_t cop_rd=rt;uint32_t opcode=(word>>26)&63u;if(opcode==0x38u)ram[ea>>2u]=cop0[cop_rd];else if(opcode==0x39u){}else if(opcode==0x3Au)ram[ea>>2u]=gte_data[cop_rd];else if(opcode==0x3Bu)ram[ea>>2u]=cop3_data[cop_rd];else if(ea<0x00200000u)ram[ea>>2u]=gte_data[cop_rd];else if(ea>=0x1F800000u&&ea<0x1F800400u)scratchpad[(ea&0x3FFu)>>2u]=gte_data[cop_rd];else{write_windows_trace(\"cop_store_address=\",ea);native_exit(17u);}}\n";
    source << "return;\n";
    source << "case 22:\n";
    source << "if(special==12u){if(regs[4]==0u){if(native_present_frame()!=0)native_exit(18u);native_exit(0u);}else if(regs[4]==1u){regs[2]=(cop0[12]&0x401u)==0x401u;cop0[12]&=~0x401u;}else if(regs[4]==2u){cop0[12]|=0x401u;}else{write_windows_trace(\"unsupported_syscall=\",regs[4]);native_exit(17u);}pending_target=address+4u;}\n";
    source << "if(special==13u){uint32_t break_code=(word>>6u)&0xfffffu;write_windows_trace(\"break_address=\",address);if(break_code!=0u)native_exit(17u);pending_target=address+4u;delay_remaining=2u;}\n";
    source << "return;\n";
    source << "default:write_windows_trace(\"unsupported_instruction_pc=\",address);write_windows_trace(\"unsupported_instruction_word=\",word);native_exit(16u);\n";
    source << "}\n}\n";
    source << "extern \"C\" void execute_windows_delay_slot(uint32_t address){\n";
    source << "switch(address){\n";
    std::set<std::uint32_t> emitted_delay_slot_switches;
    const auto emit_delay_slot_switch =
        [&](std::uint32_t control_address, std::uint32_t jump_word) {
        std::uint32_t slot_word = 0u;
        const std::uint32_t slot_address = control_address + 4u;
        if (!read_mips_planned_word(
                plan, data, slot_address, slot_word) ||
            !emitted_delay_slot_switches.insert(slot_address).second) {
            return;
        }
        const MipsInstructionIr* planned_jump =
            find_native_instruction(lowering_ir, control_address);
        const MipsInstructionIr jump =
            planned_jump == nullptr
                ? build_mips_instruction_ir(control_address, jump_word)
                : *planned_jump;
        if ((jump.kind != MipsInstructionKind::Jr &&
             jump.kind != MipsInstructionKind::Jalr) &&
            !(jump.kind == MipsInstructionKind::Jump &&
              (jump.target == 0xb0u || jump.target == 0xc0u ||
               (jump.target >> 24) == 0xb0u ||
               (jump.target >> 24) == 0xc0u))) {
            return;
        }
        const MipsInstructionIr* planned_slot =
            find_native_instruction(lowering_ir, slot_address);
        const MipsInstructionIr slot =
            planned_slot == nullptr
                ? build_mips_instruction_ir(slot_address, slot_word)
                : *planned_slot;
        if (!slot.supported || (slot.kind >= MipsInstructionKind::Branch &&
            slot.kind <= MipsInstructionKind::Jalr)) {
            return;
        }
        source << "case " << slot.address << "u:\n";
        emit_windows_instruction_ir(source, slot);
        source << "return;\n";
    };
    for (std::uint32_t offset = 0u;
         offset + 4u <= file_size;
         offset += 4u) {
        emit_delay_slot_switch(
            load_address + offset,
            read_psx32(data, PSX_HEADER_SIZE + offset));
    }
    for (const MipsExecutableOverlay& overlay : plan.overlays) {
        if (overlay.raw_relocated) continue;
        for (std::uint32_t offset = 0u;
             offset + 4u <= overlay.data.size();
             offset += 4u) {
            emit_delay_slot_switch(
                overlay.load_address + offset,
                read_psx32(overlay.data, offset));
        }
    }
    for (const MipsExecutableOverlay& primary_overlay : plan.overlays) {
        if (!primary_overlay.raw_relocated) continue;
        for (std::uint32_t offset = 4u;
             offset + 4u <= primary_overlay.data.size();
             offset += 4u) {
            const std::uint32_t slot_address =
                primary_overlay.load_address + offset;
            if (!emitted_delay_slot_switches.insert(slot_address).second) {
                continue;
            }
            bool delayed_control = false;
            std::vector<std::pair<std::uint32_t, MipsInstructionIr>>
                slot_variants;
            for (const MipsExecutableOverlay& overlay : plan.overlays) {
                if (!overlay.raw_relocated ||
                    slot_address - 4u < overlay.load_address ||
                    slot_address + 4u >
                        overlay.load_address + overlay.data.size()) {
                    continue;
                }
                const std::uint32_t control_offset =
                    slot_address - 4u - overlay.load_address;
                const MipsInstructionIr control =
                    build_mips_instruction_ir(
                        slot_address - 4u,
                        read_psx32(overlay.data, control_offset));
                delayed_control =
                    delayed_control ||
                    control.kind == MipsInstructionKind::Jr ||
                    control.kind == MipsInstructionKind::Jalr ||
                    (control.kind == MipsInstructionKind::Jump &&
                     (control.target == 0xb0u ||
                      control.target == 0xc0u ||
                      (control.target >> 24) == 0xb0u ||
                      (control.target >> 24) == 0xc0u));
                const std::uint32_t slot_word =
                    read_psx32(overlay.data, control_offset + 4u);
                const MipsInstructionIr slot =
                    build_mips_instruction_ir(slot_address, slot_word);
                if (!slot.supported ||
                    (slot.kind >= MipsInstructionKind::Branch &&
                     slot.kind <= MipsInstructionKind::Jalr) ||
                    std::any_of(
                        slot_variants.begin(), slot_variants.end(),
                        [slot_word](const auto& variant) {
                            return variant.first == slot_word;
                        })) {
                    continue;
                }
                slot_variants.emplace_back(slot_word, slot);
            }
            if (!delayed_control || slot_variants.empty()) continue;
            source << "case " << slot_address << "u:{uint32_t runtime_word="
                   << "ram[(0x" << std::hex
                   << (slot_address & 0x1FFFFCu)
                   << std::dec << "u)>>2u];\n";
            for (const auto& variant : slot_variants) {
                source << "if(runtime_word==0x" << std::hex
                       << variant.first << std::dec << "u){";
                emit_windows_instruction_ir(source, variant.second);
                source << "return;}\n";
            }
            source << "write_windows_trace(\"unsupported_raw_delay_slot=\","
                   << "runtime_word);native_exit(16u);return;}\n";
        }
    }
    source << "default:write_windows_trace(\"unsupported_delay_slot=\",address);native_exit(16u);}}\n";
    for (std::size_t chunk_index = 0; chunk_index < plan.leader_chunks.size(); ++chunk_index) {
        source << "extern \"C\" bool native_chunk_" << chunk_index << "(void);\n";
    }
    source << "#ifdef _WIN32\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_Init(unsigned int);\n";
    source << "extern \"C\" __declspec(dllimport) void __stdcall SDL_SetLogOutputFunction(void(*)(void*,int,int,const char*),void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_SetHint(const char*,const char*);\n";
    source << "extern \"C\" __declspec(dllimport) void* __stdcall SDL_CreateWindow(const char*,int,int,unsigned long long);\n";
    source << "extern \"C\" __declspec(dllimport) void* __stdcall SDL_CreateRenderer(void*,const char*);\n";
    source << "extern \"C\" __declspec(dllimport) const char* __stdcall SDL_GetRendererName(void*);\n";
    source << "extern \"C\" __declspec(dllimport) void* __stdcall SDL_CreateTexture(void*,unsigned int,int,int,int);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_UpdateTexture(void*,const void*,const void*,int);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_RenderClear(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_RenderTexture(void*,void*,const void*,const void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_RenderPresent(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_PollEvent(void*);\n";
    source << "extern \"C\" __declspec(dllimport) void __stdcall SDL_Quit(void);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_DestroyTexture(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_DestroyRenderer(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_DestroyWindow(void*);\n";
    source << "extern \"C\" __declspec(dllimport) void* __stdcall SDL_OpenAudioDeviceStream(uint32_t,const void*,void*,void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_PutAudioStreamData(void*,const void*,int);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_GetAudioStreamQueued(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_ResumeAudioStreamDevice(void*);\n";
    source << "extern \"C\" __declspec(dllimport) void __stdcall SDL_Delay(uint32_t);\n";
    source << "extern \"C\" __declspec(dllimport) const char* __stdcall SDL_GetError(void);\n";
    source << "extern \"C\" __declspec(dllimport) uint64_t __stdcall SDL_GetTicks(void);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_SetWindowTitle(void*,const char*);\n";
    source << "static void* host_window_native;\n";
    source << "static void* host_renderer_native;\n";
    source << "static void* host_texture_native;\n";
    source << "static uint32_t host_texture_width_native;\n";
    source << "static uint32_t host_texture_height_native;\n";
    source << "static void* host_audio_native;\n";
    source << "static uint32_t host_headless_native;\n";
    source << "static const char* host_title_native;\n";
    source << "static uint64_t host_fps_start_native;\n";
    source << "static uint32_t host_fps_frames_native;\n";
    source << "static void sdl_log_callback_native(void*,int category,int priority,const char* message){Anyps1LogLevel level=ANYPS1_LOG_INFO;if(priority<=1)level=ANYPS1_LOG_TRACE;else if(priority==2)level=ANYPS1_LOG_DEBUG;else if(priority==4)level=ANYPS1_LOG_WARNING;else if(priority>=5)level=ANYPS1_LOG_ERROR;char fields[64];char digits[16];uint32_t count=0,value=(uint32_t)category;do{digits[count++]=(char)('0'+value%10u);value/=10u;}while(value);uint32_t position=0;const char* prefix=\"{\\\"category\\\":\";while(prefix[position]){fields[position]=prefix[position];++position;}while(count&&position+1u<sizeof(fields))fields[position++]=digits[--count];if(position+1u<sizeof(fields)){fields[position++]='}';fields[position]=0;}anyps1_log_record(\"sdl\",level,\"sdl_message\",message,fields);}\n";
    source << "static void write_windows_sdl_error(const char* prefix){const char* error=SDL_GetError();char text[512];uint32_t position=0;while(prefix[position]){text[position]=prefix[position];++position;}text[position++]=':';text[position++]=' ';uint32_t error_position=0;while(error&&error[error_position]&&position<sizeof(text)-1u)text[position++]=error[error_position++];text[position]=0;anyps1_log_record(\"sdl\",ANYPS1_LOG_ERROR,\"sdl_error\",text,0);}\n";
    source << "extern \"C\" int anyps1_host_loop_init(const char* title){\n";
    source << "SDL_SetLogOutputFunction(sdl_log_callback_native,0);\n";
    source << "host_title_native=title;\n";
    source << "char force_audio[2];force_cd_audio_native=GetEnvironmentVariableA(\"ANYPS1_FORCE_CD_AUDIO\",force_audio,sizeof(force_audio))!=0;\n";
    source << "trace_jumps_native=anyps1_log_enabled(\"cfg\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_cd_native=anyps1_log_enabled(\"cd\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_gpu_native=anyps1_log_enabled(\"gpu\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_bios_events_native=anyps1_log_enabled(\"bios\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "char test_headless[2];const uint32_t headless=GetEnvironmentVariableA(\"ANYPS1_TEST_HEADLESS\",test_headless,sizeof(test_headless))!=0;\n";
    source << "host_headless_native=headless;\n";
    source << "char fast_headless[2];host_fast_headless_native=headless&&GetEnvironmentVariableA(\"ANYPS1_FAST_HEADLESS\",fast_headless,sizeof(fast_headless))!=0;\n";
    source << "char scripted_cross[2];scripted_cross_native=headless&&GetEnvironmentVariableA(\"ANYPS1_TEST_PRESS_CROSS\",scripted_cross,sizeof(scripted_cross))!=0;\n";
    source << "if(SDL_Init(0x20u|0x10u|0x4000u)==0){write_windows_sdl_error(\"SDL_Init failed\");return 18;}\n";
    source << "if(!headless&&!SDL_SetHint(\"SDL_RENDER_DRIVER\",\"vulkan\")){write_windows_trace(\"SDL_SetHint failed=\",1);return 18;}\n";
    source << "host_window_native=SDL_CreateWindow(title,960,720,headless?0ull:0x10000020ull);if(!host_window_native){write_windows_sdl_error(\"SDL_CreateWindow failed\");return 18;}\n";
    source << "host_renderer_native=SDL_CreateRenderer(host_window_native,0);if(!host_renderer_native){write_windows_sdl_error(\"SDL_CreateRenderer failed\");return 18;}\n";
    source << "const char* renderer_name=SDL_GetRendererName(host_renderer_native);if(!headless&&(!renderer_name||renderer_name[0]!='v'||renderer_name[1]!='u'||renderer_name[2]!='l'||renderer_name[3]!='k'||renderer_name[4]!='a'||renderer_name[5]!='n'||renderer_name[6]!=0)){write_windows_sdl_error(\"SDL non-Vulkan renderer\");write_windows_trace(\"SDL non-Vulkan renderer=\",1);return 18;}\n";
    source << "host_texture_width_native=headless?1024u:640u;host_texture_height_native=headless?512u:480u;\n";
    source << "host_texture_native=host_renderer_native?SDL_CreateTexture(host_renderer_native,0x16762004u,1,(int)host_texture_width_native,(int)host_texture_height_native):0;if(host_texture_native==0){write_windows_sdl_error(\"SDL_CreateTexture failed\");return 18;}\n";
    source << "uint32_t audio_spec[3];audio_spec[0]=0x8010u;audio_spec[1]=2u;audio_spec[2]=44100u;host_audio_native=SDL_OpenAudioDeviceStream(0xFFFFFFFFu,audio_spec,0,0);if(host_audio_native){SDL_ResumeAudioStreamDevice(host_audio_native);}else{write_windows_sdl_error(\"SDL_OpenAudioDeviceStream failed\");}\n";
    source << "return 0;}\n";
    source << "static uint32_t host_closed_native;\n";
    source << "extern \"C\" uint32_t anyps1_host_loop_controller_state(void){return controller_state_native;}\n";
    source << "static uint32_t delivered_controller_state_native=0xffffffffu;\n";
    source << "extern \"C\" int anyps1_host_loop_poll(void){uint32_t event[32];while(SDL_PollEvent(event)){if(event[0]==0x100u)host_closed_native=1u;if(event[0]==0x300u||event[0]==0x301u){uint32_t mask=0u;switch(event[6]){case 40u:mask=1u<<3u;break;case 26u:case 82u:mask=1u<<4u;break;case 7u:case 79u:mask=1u<<5u;break;case 22u:case 81u:mask=1u<<6u;break;case 4u:case 80u:mask=1u<<7u;break;case 12u:mask=1u<<12u;break;case 14u:mask=1u<<13u;break;case 13u:mask=1u<<14u;break;case 24u:mask=1u<<15u;break;}if(mask){if(event[0]==0x300u)controller_state_native&=~mask;else controller_state_native|=mask;}}}if(controller_state_native!=delivered_controller_state_native){delivered_controller_state_native=controller_state_native;bios_events.deliver_event(0xf0000009u,0x20u);}return host_closed_native?1:0;}\n";
    source << "extern \"C\" int anyps1_host_loop_tick(uint32_t){if(!host_headless_native)SDL_Delay(16u);return 0;}\n";
    source << "static int anyps1_host_fps_update(void){uint64_t now=SDL_GetTicks();if(host_fps_start_native==0u)host_fps_start_native=now;++host_fps_frames_native;if(now-host_fps_start_native<1000u)return 0;uint64_t fps=(uint64_t)host_fps_frames_native*1000u/(now-host_fps_start_native);host_fps_start_native=now;host_fps_frames_native=0u;char text[96];uint32_t position=0;while(host_title_native[position]&&position<64u){text[position]=host_title_native[position];++position;}text[position++]=' ';text[position++]='(';char digits[24];uint32_t count=0;do{digits[count++]=(char)('0'+fps%10u);fps/=10u;}while(fps!=0u&&count<sizeof(digits));while(count>0u)text[position++]=digits[--count];text[position++]=' ';text[position++]='F';text[position++]='P';text[position++]='S';text[position++]=')';text[position]=0;if(SDL_SetWindowTitle(host_window_native,text)==0){write_windows_sdl_error(\"SDL_SetWindowTitle failed\");return 18;}return 0;}\n";
    source << "extern \"C\" int anyps1_host_loop_present(const uint32_t* pixels,uint32_t width,uint32_t height){if(!pixels||host_renderer_native==0||width==0u||height==0u){write_windows_sdl_error(\"SDL host presentation state invalid\");return 18;}if(!host_texture_native||host_texture_width_native!=width||host_texture_height_native!=height){void* replacement=SDL_CreateTexture(host_renderer_native,0x16762004u,1,(int)width,(int)height);if(!replacement){write_windows_sdl_error(\"SDL texture resize failed\");return 18;}if(host_texture_native)SDL_DestroyTexture(host_texture_native);host_texture_native=replacement;host_texture_width_native=width;host_texture_height_native=height;}if(SDL_UpdateTexture(host_texture_native,0,pixels,(int)(width*4u))==0){write_windows_sdl_error(\"SDL_UpdateTexture failed\");return 18;}if(SDL_RenderClear(host_renderer_native)==0){write_windows_sdl_error(\"SDL_RenderClear failed\");return 18;}if(SDL_RenderTexture(host_renderer_native,host_texture_native,0,0)==0){write_windows_sdl_error(\"SDL_RenderTexture failed\");return 18;}if(SDL_RenderPresent(host_renderer_native)==0){write_windows_sdl_error(\"SDL_RenderPresent failed\");return 18;}return anyps1_host_fps_update();}\n";
    source << "static int native_present_frame(void){const uint32_t output_width=headless_native?1024u:640u;const uint32_t output_height=headless_native?512u:480u;gpu_renderer.vram=gpu_vram_native;gpu_renderer.render_scanout(gpu_vram_native,gpu_frame_native,output_width,output_height);if(anyps1_host_loop_present(gpu_frame_native,output_width,output_height)!=0)return 18;write_windows_trace(\"runtime_gpu=\",gpu_counter_native);write_windows_trace(\"runtime_gpu_vram=\",gpu_vram_write_count_native);write_windows_trace(\"runtime_gpu_dma_block_words=\",gpu_dma_block_words_native);write_windows_trace(\"runtime_gpu_dma_linked_nodes=\",gpu_dma_linked_nodes_native);write_windows_trace(\"runtime_gpu_polygons=\",gpu_renderer.gp0_polygon_count);write_windows_trace(\"runtime_gpu_rectangles=\",gpu_renderer.gp0_rectangle_count);write_windows_trace(\"runtime_gpu_transfers=\",gpu_renderer.gp0_transfer_count);write_windows_trace(\"runtime_gp1_commands=\",gpu_renderer.gp1_command_count);write_windows_trace(\"runtime_frame=\",++native_frame_counter);uint32_t checksum=(uint32_t)1469598103934665603ull;for(uint32_t index=0;index<output_width*output_height;++index){uint32_t pixel=gpu_frame_native[index];checksum=(checksum^pixel)*(uint32_t)1099511628211ull;}write_windows_trace(\"runtime_viewport_checksum=\",checksum);if(native_frame_counter>1u&&checksum!=native_previous_checksum)++native_changed_frames;native_previous_checksum=checksum;write_windows_trace(\"runtime_changed_frames=\",native_changed_frames);if((native_frame_counter%60u)==0u){write_windows_trace(\"runtime_blocker_checkpoint_frame=\",native_frame_counter);write_windows_trace(\"runtime_blocker_checkpoint_changed_frames=\",native_changed_frames);write_windows_trace(\"runtime_blocker_checkpoint_cd_writes=\",cd_counter_native);write_windows_trace(\"runtime_blocker_checkpoint_gpu_commands=\",gpu_counter_native);write_windows_trace(\"runtime_blocker_checkpoint_spu_writes=\",spu_counter_native);}return 0;}\n";
    source << R"(static uint32_t native_summary_written;
    static void native_write_blocker_summary(uint32_t exit_code){
        if(native_summary_written)return;
        native_summary_written=1u;trace_summary_native=1u;
        write_windows_trace("runtime_blocker_summary_exit_code=",exit_code);
        write_windows_trace("runtime_blocker_summary_pc=",pc);
        write_windows_trace("runtime_blocker_summary_next_pc=",next_pc);
        write_windows_trace("runtime_blocker_summary_sequence=",(uint32_t)trace_sequence_native);
        write_windows_trace("runtime_blocker_summary_last_error_pc=",trace_last_error_pc_native);
        write_windows_trace("runtime_blocker_summary_frames=",native_frame_counter);
        write_windows_trace("runtime_blocker_summary_changed_frames=",native_changed_frames);
        write_windows_trace("runtime_blocker_summary_gpu_commands=",gpu_counter_native);
        write_windows_trace("runtime_blocker_summary_gpu_transfers=",gpu_renderer.gp0_transfer_count);
        write_windows_trace("runtime_blocker_summary_gpu_vram_writes=",gpu_vram_write_count_native);
        write_windows_trace("runtime_blocker_summary_cd_writes=",cd_counter_native);
        write_windows_trace("runtime_blocker_summary_spu_writes=",spu_counter_native);
        write_windows_trace("runtime_blocker_summary_spu_dma_words=",(uint32_t)spu_runtime.dma_word_count);
        write_windows_trace("runtime_blocker_summary_irq_entries=",irq_count);
        write_windows_trace("runtime_blocker_summary_v0=",regs[2]);
        write_windows_trace("runtime_blocker_summary_a0=",regs[4]);
        write_windows_trace("runtime_blocker_summary_sp=",regs[29]);
        write_windows_trace("runtime_blocker_summary_ra=",regs[31]);
        write_windows_trace("runtime_blocker_call_stack_depth=",diagnostic_call_depth+diagnostic_call_dropped);
        write_windows_trace("runtime_blocker_call_stack_visible_depth=",diagnostic_call_depth);
        write_windows_trace("runtime_blocker_call_completed=",diagnostic_call_completed);
        write_windows_trace("runtime_blocker_return_unmatched=",diagnostic_return_unmatched);
        write_windows_trace("runtime_blocker_return_mismatch=",diagnostic_return_mismatch);
        write_windows_trace("runtime_blocker_call_truncated=",diagnostic_call_truncated);
        write_windows_trace("runtime_blocker_call_dropped=",diagnostic_call_dropped);
        for(uint32_t index=0;index<diagnostic_call_depth;++index){
            write_windows_trace("runtime_blocker_call_stack_pc=",diagnostic_call_pc[index]);
            write_windows_trace("runtime_blocker_call_stack_target=",diagnostic_call_target[index]);
            write_windows_trace("runtime_blocker_call_stack_ra=",diagnostic_call_ra[index]);
        }
        const uint32_t start=(trace_recent_pc_index_native+64u-trace_recent_pc_count_native)&63u;
        for(uint32_t index=0;index<trace_recent_pc_count_native;++index)
            write_windows_trace("runtime_blocker_recent_pc=",trace_recent_pcs_native[(start+index)&63u]);
        const uint32_t mmio_start=(trace_mmio_index_native+16u-trace_mmio_count_native)&15u;
        for(uint32_t index=0;index<trace_mmio_count_native;++index){
            const uint32_t slot=(mmio_start+index)&15u;
            write_windows_trace("runtime_blocker_recent_mmio_address=",trace_mmio_addresses_native[slot]);
            write_windows_trace("runtime_blocker_recent_mmio_before=",trace_mmio_before_native[slot]);
            write_windows_trace("runtime_blocker_recent_mmio_after=",trace_mmio_after_native[slot]);
            write_windows_trace("runtime_blocker_recent_mmio_status=",trace_mmio_status_native[slot]);
        }
        if(exit_code==17u&&gpu_counter_native==0u&&cd_counter_native!=0u)
            write_windows_trace("runtime_blocker_likely_missing_cd_video_progress=",1u);
        if(exit_code==17u&&gpu_counter_native!=0u&&native_changed_frames==0u)
            write_windows_trace("runtime_blocker_likely_missing_scanout_progress=",1u);
        if(exit_code==16u)
            write_windows_trace("runtime_blocker_likely_missing_instruction_or_state=",1u);
        trace_summary_native=0u;
    }
    void native_exit(unsigned int code){
        native_write_blocker_summary((uint32_t)code);
        ExitProcess(code);
    }
)";
    source << "#endif\n";
    source << "int main(int argc,char** argv) {\n";
    source << "#ifdef _WIN32\n";
    source << "if(!anyps1_log_configure(argc,argv)){anyps1_log_configuration_failed();return 2;}\n";
    source << "anyps1_log_embedded_report(diagnostics,sizeof(diagnostics)-1u);\n";
    source << "#endif\n";
    source << "regs[29]=0x" << std::hex << initial_sp << std::dec << "u;\n";
    source << "regs[28]=0x" << std::hex << initial_gp << std::dec << "u;\n";
    source << "for(uint32_t i=0;i<sizeof(payload)/sizeof(payload[0]);++i) "
               "ram[" << (plan.payload_ram_offset / 4u)
            << "+i]=payload[i];\n";
    for (const auto& initializer : plan.ram_pointer_initializers) {
        source << "ram[" << (initializer.first / 4u) << "]=0x"
               << std::hex << initializer.second << std::dec << "u;\n";
    }
    source << "if(anyps1_host_loop_init(\"AnyPS1\")!=0)native_exit(18u);\n";
    source << "load_cd_manifest_toc();\n";
    source << "write_windows_trace(\"runtime_cd_toc_sectors=\",cd_port.disc_sector_count);\n";
    source << "char force_audio_env[2];force_cd_audio_native=GetEnvironmentVariableA(\"ANYPS1_FORCE_CD_AUDIO\",force_audio_env,sizeof(force_audio_env))!=0;\n";
    source << "trace_jumps_native=anyps1_log_enabled(\"cfg\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_cd_native=anyps1_log_enabled(\"cd\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_gpu_native=anyps1_log_enabled(\"gpu\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_irq_native=anyps1_log_enabled(\"irq\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_spu_native=anyps1_log_enabled(\"spu\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_input_native=anyps1_log_enabled(\"pad\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_timer_native=anyps1_log_enabled(\"timer\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "char headless_env[2];char fast_headless_env[2];headless_native=GetEnvironmentVariableA(\"ANYPS1_TEST_HEADLESS\",headless_env,sizeof(headless_env))!=0;host_fast_headless_native=headless_native&&GetEnvironmentVariableA(\"ANYPS1_FAST_HEADLESS\",fast_headless_env,sizeof(fast_headless_env))!=0;\n";
    source << "cd_port.enable=anyps1::CdStatusPort::executable_entry_enable;\n";
    source << "if(!load_memory_cards_native())native_exit(18u);\n";
    source << "if(trace_cd_native)write_windows_trace(\"runtime_cd_enable_init=\",cd_port.enable);\n";
    source << "cop0[12]|=0x401u;\n";
    source << "pc=0x" << std::hex << initial_pc << std::dec << "u;\n";
    source << "next_pc=pc+4u;\n";
    source << "pending_target=0u;\n";
    source << "delay_remaining=0u;\n";
    source << "native_call_depth=0u;\n";
    source << "gpu_display_x_native=0u;\n";
    source << "gpu_display_y_native=0u;\n";
    source << "gpu_display_width_native=320u;\n";
    source << "gpu_display_height_native=240u;\n";
    source << "for(uint64_t steps=0;steps<1000000000u;++steps){\n";
    source << "#ifdef _WIN32\n";
    source << "if(!headless_native&&((steps+1u)&0x1fffu)==0u&&((steps+1u)&0x7ffffu)!=0u){if(anyps1_host_loop_poll()!=0)native_exit(0u);}\n";
    source << "if(!headless_native&&((steps+1u)&0xffffu)==0u&&((steps+1u)&0x7ffffu)!=0u){if(native_present_frame()!=0)native_exit(18u);}\n";
    source << "if(!headless_native&&((steps+1u)&0x3ffu)==0u){const uint32_t device_cycles=anyps1::NativeRuntimeCadence::host_slice_cycles;joy_port.tick(device_cycles,mmio_state[0x70u>>2u]);flush_memory_cards_native();deliver_card_events_native();uint32_t previous_cd_flags=cd_port.flags;cd_port.advance(mmio_state[0x70u>>2u],device_cycles);if(cd_port.flags!=previous_cd_flags&&cd_port.flags)bios_events.deliver_cd_interrupt(cd_port.flags);previous_cd_flags=cd_port.flags;int cd_read_status=cd_port.advance_read_timed(device_cycles,mmio_state[0x70u>>2u],read_cd_sector);if(cd_read_status){write_windows_trace(\"runtime_cd_read_error=\",(uint32_t)cd_read_status);native_exit(17u);}if(cd_port.flags!=previous_cd_flags&&cd_port.flags)bios_events.deliver_cd_interrupt(cd_port.flags);if(service_gpu_timing_native(device_cycles)){write_windows_trace(\"runtime_gpu_dma_error=\",(uint32_t)dma_runtime.dma_channel_chcr[2]);native_exit(17u);}}\n";
    source << "if(((steps+1u)&((host_fast_headless_native||!headless_native)?0x7ffffu:1023u))==0u){\n";
    source << "if(" << trace_ram_ranges.size()
           << "u)write_windows_trace(\"runtime_ram_sample_value=\",ram[(trace_ram_start_native[0]&0x1ffffcu)>>2]);\n";
    source << "runtime_vram_nonzero_native=0u;runtime_vram_checksum_native=2166136261u;for(uint32_t vram_index=0u;vram_index<524288u;++vram_index){uint16_t texel=gpu_vram_native[vram_index];if(texel!=0u){++runtime_vram_nonzero_native;runtime_vram_checksum_native^=(uint32_t)texel;runtime_vram_checksum_native*=16777619u;}}\n";
    source << "if(trace_gpu_native){uint32_t bounds_min_x=1024u,bounds_min_y=512u,bounds_max_x=0u,bounds_max_y=0u,display_nonzero=0u,quadrants[8]={};for(uint32_t bounds_y=0;bounds_y<512u;++bounds_y)for(uint32_t bounds_x=0;bounds_x<1024u;++bounds_x)if(gpu_vram_native[bounds_y*1024u+bounds_x]){if(bounds_x<bounds_min_x)bounds_min_x=bounds_x;if(bounds_x>bounds_max_x)bounds_max_x=bounds_x;if(bounds_y<bounds_min_y)bounds_min_y=bounds_y;if(bounds_y>bounds_max_y)bounds_max_y=bounds_y;++quadrants[(bounds_y>>8)*4u+(bounds_x>>8)];if(bounds_x>=gpu_display_x_native&&bounds_x<(gpu_display_x_native+gpu_display_width_native)&&bounds_y>=gpu_display_y_native&&bounds_y<(gpu_display_y_native+gpu_display_height_native))++display_nonzero;}write_windows_trace(\"runtime_vram_bounds=\",(bounds_min_y<<20u)|(bounds_max_y<<10u)|bounds_min_x);write_windows_trace(\"runtime_vram_bounds_xmax=\",bounds_max_x);write_windows_trace(\"runtime_display_nonzero=\",display_nonzero);for(uint32_t quadrant=0;quadrant<8u;++quadrant)write_windows_trace(\"runtime_vram_quadrant=\",(quadrant<<24u)|quadrants[quadrant]);}\n";
    source << "write_windows_trace(\"runtime_pc=\",pc);write_windows_trace(\"runtime_next_pc=\",next_pc);write_windows_trace(\"runtime_stack_depth=\",native_call_depth);write_windows_trace(\"runtime_steps=\",(uint32_t)(steps+1));write_windows_trace(\"runtime_dma=\",dma_runtime.dma_write_count);write_windows_trace(\"runtime_dma_source=\",dma_source_native);write_windows_trace(\"runtime_dma_bcr=\",dma_bcr_native);write_windows_trace(\"runtime_dma_chcr=\",dma_chcr_native);write_windows_trace(\"runtime_dma_count=\",dma_count_native);write_windows_trace(\"runtime_gpu=\",gpu_counter_native);write_windows_trace(\"runtime_gpu_vram=\",gpu_vram_write_count_native);write_windows_trace(\"runtime_vram_nonzero=\",runtime_vram_nonzero_native);write_windows_trace(\"runtime_vram_checksum=\",runtime_vram_checksum_native);write_windows_trace(\"runtime_display=\",(gpu_display_y_native<<16u)|gpu_display_x_native);write_windows_trace(\"runtime_display_size=\",(gpu_display_height_native<<16u)|gpu_display_width_native);write_windows_trace(\"runtime_cd=\",cd_counter_native);write_windows_trace(\"runtime_spu=\",spu_counter_native);\n";
    source << "if(scripted_cross_native){const uint32_t previous_controller_state=controller_state_native;++scripted_controller_frames_native;controller_state_native=anyps1::update_scripted_cross(controller_state_native,scripted_controller_frames_native,true);if(controller_state_native!=previous_controller_state)bios_events.deliver_event(0xf0000009u,0x20u);write_windows_trace(\"runtime_pad_scripted_cross_frames=\",scripted_controller_frames_native);write_windows_trace(\"runtime_pad_controller_state=\",controller_state_native);}\n";
    source << "int pad_update_status=pad_runtime.update((uint8_t*)ram,controller_state_native);if(pad_update_status){write_windows_trace(\"runtime_pad_update_error=\",(uint32_t)pad_update_status);native_exit(17u);}\n";
    source << "if(headless_native){const uint32_t device_cycles=anyps1::NativeRuntimeCadence::device_cycles(true,host_fast_headless_native);joy_port.tick(device_cycles,mmio_state[0x70u>>2u]);flush_memory_cards_native();deliver_card_events_native();uint32_t previous_cd_flags=cd_port.flags;cd_port.advance(mmio_state[0x70u>>2],device_cycles);if(cd_port.flags!=previous_cd_flags&&cd_port.flags)bios_events.deliver_cd_interrupt(cd_port.flags);previous_cd_flags=cd_port.flags;int cd_read_status=cd_port.advance_read_timed(device_cycles,mmio_state[0x70u>>2],read_cd_sector);if(cd_read_status){write_windows_trace(\"runtime_cd_read_error=\",(uint32_t)cd_read_status);native_exit(17u);}if(cd_port.flags!=previous_cd_flags&&cd_port.flags)bios_events.deliver_cd_interrupt(cd_port.flags);if(service_gpu_timing_native(device_cycles)){write_windows_trace(\"runtime_gpu_dma_error=\",(uint32_t)dma_runtime.dma_channel_chcr[2]);native_exit(17u);}}\n";
    source << "(void)queue_native_cd_audio();";
    source << "uint32_t voice_frames_native=mix_native_spu_audio();";
    source << "if(voice_frames_native&&host_audio_native&&SDL_GetAudioStreamQueued(host_audio_native)<176400u&&SDL_PutAudioStreamData(host_audio_native,runtime_audio_interleaved_native,(int)(voice_frames_native*4u))==0)native_exit(18u);\n";
    source << "write_windows_trace(\"runtime_audio_frames=\",(uint32_t)spu_runtime.audio_output_frame_count);write_windows_trace(\"runtime_audio_peak=\",spu_runtime.audio_output_peak);write_windows_trace(\"runtime_audio_checksum=\",(uint32_t)spu_runtime.audio_output_checksum);write_windows_trace(\"runtime_spu_key_on=\",spu_runtime.key_on_event_count);write_windows_trace(\"runtime_spu_key_off=\",spu_runtime.key_off_event_count);write_windows_trace(\"runtime_spu_dma_words=\",(uint32_t)spu_runtime.dma_word_count);write_windows_trace(\"runtime_spu_direct_words=\",(uint32_t)spu_runtime.direct_word_count);\n";
    source << "write_windows_trace(\"runtime_cd_command=\",cd_port.last_command);write_windows_trace(\"runtime_cd_flags=\",cd_port.flags);write_windows_trace(\"runtime_cd_enable=\",cd_port.enable);write_windows_trace(\"runtime_irq_status=\",mmio_state[0x70u>>2]);write_windows_trace(\"runtime_irq_mask=\",mmio_state[0x74u>>2]);\n";
    source << "write_windows_trace(\"runtime_cd_next_lba=\",cd_port.next_lba);write_windows_trace(\"runtime_cd_sector_size=\",cd_port.sector_size);write_windows_trace(\"runtime_cd_staged_size=\",cd_port.staged_size);write_windows_trace(\"runtime_dma3_address=\",dma_runtime.dma_channel_source[3]);\n";
    source << "write_windows_trace(\"runtime_irq_entries=\",irq_count);\n";
    source << "if(anyps1_host_loop_tick(headless_native&&!host_fast_headless_native?anyps1::NativeRuntimeCadence::host_slice_cycles:anyps1::HostTiming::native_frame_cycles)!=0)native_exit(18u);\n";
    source << "if(native_present_frame()!=0)native_exit(18u);\n";
    source << "if(!headless_native&&anyps1_host_loop_poll()!=0)native_exit(0u);\n";
    source << "}\n";
    source << "#endif\n";
    source << "if(delay_remaining==1u){pc=pending_target;delay_remaining=0u;}\n";
    source << "else if(delay_remaining==2u){pc=next_pc;delay_remaining=1u;}\n";
    source << "bool dispatched=false;\n";
    source << "dispatch_pending_irq();\n";
    for (std::size_t chunk_index = 0; chunk_index < plan.leader_chunks.size(); ++chunk_index) {
        source << "if(!dispatched && native_chunk_" << chunk_index << "())dispatched=true;\n";
    }
    source << "if(!dispatched){if(native_present_frame()!=0)native_exit(18u);write_windows_trace(\"undispatched_pc=\",pc);write_windows_trace(\"undispatched_next_pc=\",next_pc);write_windows_trace(\"undispatched_pending_target=\",pending_target);write_windows_trace(\"undispatched_delay_remaining=\",delay_remaining);write_windows_trace(\"undispatched_ra=\",regs[31]);uint32_t undispatched_physical=pc&0x1fffffffu;for(uint32_t word=0;word<16u&&undispatched_physical+word*4u+4u<=sizeof(ram);++word)write_windows_trace(\"undispatched_ram_word=\",ram[(undispatched_physical>>2u)+word]);native_exit(17u);}\n";
    source << "pc=next_pc;\n";
    source << "}\n";
    source << "write_windows_trace(\"step_limit_pc=\",pc);\n";
    source << "native_exit(17u);\n";
    source << "return 17;\n";
    source << "}\n";
}

}
