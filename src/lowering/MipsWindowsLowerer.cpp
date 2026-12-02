#include "MipsWindowsLowerer.h"
#include "NativeDeviceSources.h"
#include "MipsLowerer.h"
#include "executable/PeWriter.h"
#include "format/PsExe.h"
#include "lowering/MipsLoweringSupport.h"
#include "lowering/NativeLoweringIr.h"
#include "lowering/UnsupportedInstructions.h"
#include "relinker/Relinker.h"
#include "diagnostics/DiagnosticReport.h"
#include "host/HostServices.h"
#include "host/NativeHostAbi.h"
#include "host/InterruptRuntime.h"

#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace anyps1 {

namespace {

std::uint32_t watched_ram_address()
{
#ifdef _WIN32
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, "ANYPS1_TRACE_RAM_ADDRESS") != 0 ||
        value == nullptr) {
        return 0u;
    }
#else
    const char* value = std::getenv("ANYPS1_TRACE_RAM_ADDRESS");
    if (value == nullptr || value[0] == '\0') return 0u;
#endif
    char* end = nullptr;
    const auto parsed = std::strtoull(value, &end, 0);
    const std::uint32_t address = end != value && *end == '\0'
        ? static_cast<std::uint32_t>(parsed & 0x1FFFFFFFu)
        : 0u;
#ifdef _WIN32
    std::free(value);
#endif
    return address;
}

}

void MipsWindowsLowerer::lower(
    const RelinkOptions& options,
    const std::vector<unsigned char>& data)
{
    const MipsExecutablePlan plan = build_mips_executable_plan(options, data);
    NativeLoweringIr lowering_ir =
        build_native_lowering_ir(TargetPlatform::Windows, plan, data);
    const std::uint32_t trace_ram_address = watched_ram_address();
    if (plan.leader_chunks.size() > 512u) {
        throw std::runtime_error(
            "unsupported native Windows lowering: executable requires "
            "more than 512 emission chunks");
    }
    const std::uint32_t file_size = plan.file_size;
    const std::uint32_t load_address = plan.load_address;
    const std::uint32_t initial_pc = plan.initial_pc;
    const std::uint32_t initial_gp = plan.initial_gp;
    const std::uint32_t initial_sp = plan.initial_sp;
    const std::uint32_t unsupported_count = plan.unsupported_count;
    const std::uint32_t first_address = plan.first_unsupported_address;
    const std::uint32_t first_word = plan.first_unsupported_word;
    const std::string& first_name = plan.first_unsupported_name;

    std::ostringstream diagnostics;
    diagnostics
        << "AnyPS1 native executable diagnostics\n"
        << "target=windows\n"
        << "load_address=0x" << std::hex << load_address << "\n"
        << "entry_point=0x" << std::hex << initial_pc << "\n"
        << "initial_gp=0x" << std::hex << initial_gp << "\n"
        << "payload_size=" << std::dec << file_size << "\n"
        << "reachable_words=" << plan.reachable_count << "\n"
        << "supported_reachable_words=" << plan.supported_count << "\n"
        << "unsupported_instructions=" << unsupported_count << "\n";
    if (unsupported_count != 0) {
        diagnostics
            << "first_unsupported_gap=0x" << std::hex << first_address
            << " instruction=0x" << std::hex << first_word
            << " name=" << first_name << "\n";
    } else {
        diagnostics << "first_unsupported_gap=none\n";
    }
    if (unsupported_count == 0) {
        if (plan.native_host_loop_required) {
            diagnostics
                << "next_runtime_blocker=PS1 MMIO/host-device state progression\n";
        } else if (plan.supported_count != 0) {
            diagnostics
                << "next_runtime_blocker=Windows MIPS execution loop completion\n";
        }
    }
    const std::string mode = get_diagnostic_mode();
    DiagnosticReport report{
        TargetPlatform::Windows,
        plan,
        {},
        plan.native_host_loop_required,
    };
    diagnostics << "\n" << format_diagnostic_report(report, mode);
    for (const std::string& diagnostic : plan.diagnostics) {
        diagnostics << diagnostic << "\n";
    }
    for (const MipsExecutableOverlay& overlay : plan.overlays) {
        diagnostics << "guest_overlay=0x" << std::hex
                    << overlay.load_address << " size="
                    << std::dec << overlay.data.size()
                    << " source=" << overlay.source_path << "\n";
    }
    std::ostringstream source;
    source << "#include <stddef.h>\n";
    source << "#include <stdint.h>\n";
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
    source << "extern \"C\" __declspec(dllimport) void __stdcall ExitProcess(unsigned int);\n";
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
    source << "static const char diagnostics[] = {";
    for (unsigned char byte : diagnostics.str()) {
        source << static_cast<unsigned int>(byte) << ",";
    }
    source << "0};\n";
    source << "uint32_t regs[32];\n";
    source << "uint32_t gte_data[32];\n";
    source << "uint32_t gte_ctrl[32];\n";
    source << "uint32_t cop0[32];\n";
    source << "uint32_t cop3_data[32];\n";
    source << "uint32_t ram[524288];\n";
    source << "uint32_t scratchpad[256];\n";
    source << "uint32_t mmio_state[1024];\n";
    source << "uint32_t controller_state_native=0xFFFFFFFFu;\n";
    source << "uint32_t dma_counter_native;\n";
    source << "uint32_t gpu_counter_native;\n";
    source << "uint32_t gpu_vram_write_count_native;\n";
    source << "uint32_t gpu_dma_block_words_native;\n";
    source << "uint32_t gpu_dma_linked_nodes_native;\n";
    source << "uint32_t runtime_vram_nonzero_native;\n";
    source << "uint32_t runtime_vram_checksum_native;\n";
    source << "uint32_t cd_counter_native;\n";
    source << "uint32_t spu_counter_native;\n";
    source << "uint32_t spu_key_on_events_native;\n";
    source << "uint32_t spu_key_off_events_native;\n";
    source << "uint32_t spu_dma_words_native;\n";
    source << "uint32_t spu_direct_words_native;\n";
    source << "uint8_t spu_ram_native[524288];\n";
    source << "uint32_t spu_transfer_address_native;\n";
    source << "uint32_t spu_voice_volume_left_native[24];\n";
    source << "uint32_t spu_voice_volume_right_native[24];\n";
    source << "uint32_t spu_voice_pitch_native[24];\n";
    source << "uint32_t spu_voice_start_native[24];\n";
    source << "uint32_t spu_voice_repeat_native[24];\n";
    source << "uint32_t spu_voice_adsr_lo_native[24];\n";
    source << "uint32_t spu_voice_adsr_hi_native[24];\n";
    source << "uint32_t spu_voice_env_native[24];\n";
    source << "uint32_t spu_voice_phase_native[24];\n";
    source << "uint32_t spu_voice_block_native[24];\n";
    source << "int32_t spu_voice_old_native[24];\n";
    source << "int32_t spu_voice_older_native[24];\n";
    source << "int16_t spu_voice_samples_native[24*28];\n";
    source << "uint8_t spu_voice_stage_native[24];\n";
    source << "uint8_t spu_voice_active_native[24];\n";
    source << "uint8_t spu_voice_loaded_native[24];\n";
    source << "uint32_t spu_control_native;\n";
    source << "uint32_t force_cd_audio_native;\n";
    source << "uint32_t cd_last_channel_native;\n";
    source << "uint32_t cd_last_coding_native;\n";
    source << "uint32_t cd_last_mode_native;\n";
    source << "uint32_t cd_last_submode_native;\n";
    source << "uint32_t cd_last_audio_track_native;\n";
    source << "uint32_t spu_cd_volume_left_native;\n";
    source << "uint32_t spu_cd_volume_right_native;\n";
    source << "uint32_t spu_main_volume_left_native;\n";
    source << "uint32_t spu_main_volume_right_native;\n";
    source << "uint64_t runtime_audio_frames_native;\n";
    source << "uint64_t runtime_audio_checksum_native=2166136261u;\n";
    source << "uint32_t runtime_audio_peak_native;\n";
    source << "uint32_t runtime_audio_sector_native=0xffffffffu;\n";
    source << "int16_t runtime_audio_interleaved_native[2048];\n";
    source << "const uint32_t trace_ram_address_native=0x"
           << std::hex << trace_ram_address << std::dec << "u;\n";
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
    source << "uint32_t trace_spu_native;\n";
    source << "uint32_t trace_input_native;\n";
    source << "uint32_t trace_bios_events_native;\n";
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
    source << gpu_upload_source << "\nstatic anyps1::GpuUpload gpu_upload;\n";
    source << "uint32_t dma_source_native;\n";
    source << "uint32_t dma_count_native;\n";
    source << "uint32_t dma_bcr_native;\n";
    source << "uint32_t dma_chcr_native;\n";
    source << "uint32_t dma_channel_source_native[7];\n";
    source << "uint32_t dma_channel_bcr_native[7];\n";
    source << "uint32_t dma_channel_chcr_native[7];\n";
    source << "uint32_t dma_channel_completed_native[7];\n";
    source << "uint32_t dma_interrupt_control_native;\n";
    source << "uint32_t pc;\n";
    source << "uint32_t next_pc;\n";
    source << "uint32_t pending_target;\n";
    source << "uint32_t delay_remaining;\n";
    source << "uint32_t native_call_ra[256];\n";
    source << "uint32_t native_call_sp[256];\n";
    source << "uint32_t native_call_depth;\n";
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
    source << "extern \"C\" void write_windows_trace(const char* prefix,uint32_t value){\n";
    source << "if(!trace_jumps_native&&prefix[0]=='j'&&((prefix[1]=='r'&&prefix[2]=='_')||(prefix[1]=='a'&&prefix[2]=='l'&&prefix[3]=='r'&&prefix[4]=='_')))return;\n";
    source << "char text[48];uint32_t position=0;while(prefix[position]){text[position]=prefix[position];++position;}text[position++]='0';text[position++]='x';for(int shift=28;shift>=0;shift-=4){uint32_t digit=(value>>shift)&15u;text[position++]=(char)(digit<10u?'0'+digit:'a'+digit-10u);}text[position++]='\\n';void* handle=GetStdHandle(0xfffffff5u);uint32_t written=0;WriteFile(handle,text,position,&written,0);}\n";
    source << cd_status_source << "\nstatic anyps1::CdStatusPort cd_port;\n";
    source << interrupt_runtime_source << "\n";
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
    source << R"(static bool read_cd_sector(unsigned lba,unsigned char* data,unsigned size){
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
        }
        unsigned data_offset=sector_stride==2352u?(size==2340u?12u:24u):0u;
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
                cd_last_channel_native=header[5];cd_last_mode_native=header[3];cd_last_submode_native=header[6];cd_last_coding_native=header[7];
            }else{cd_last_channel_native=cd_last_mode_native=cd_last_submode_native=cd_last_coding_native=0u;}
            cd_last_audio_track_native=!raw_sync;
        }else{
            cd_last_channel_native=cd_last_mode_native=cd_last_submode_native=cd_last_coding_native=0u;
            cd_last_audio_track_native=0u;
        }
        if(sector_stride==2352u&&(cd_last_submode_native&4u)!=0u)read_size=2328u;
        if(cd_last_audio_track_native&&sector_stride==2352u){
            offset=(uint64_t)lba*sector_stride;
            read_size=2340u;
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
static int16_t clamp_audio(int value){return (int16_t)(value< -32768?-32768:value>32767?32767:value);}
static uint32_t decode_xa_audio(const uint8_t* sector,int16_t* interleaved,uint32_t capacity){
    uint32_t output=0;int previous[2]={0,0},older[2]={0,0};
    static const int filter0[4]={0,60,115,98};
    static const int filter1[4]={0,0,-52,-55};
    bool stereo=(cd_last_coding_native&1u)!=0;uint32_t selected=cd_last_channel_native&3u;
    uint32_t channels=stereo?2u:1u;
    for(uint32_t group=0;group<18u;group++){
        const uint8_t* block=sector+group*128u;
        for(uint32_t sample=0;sample<28u&&output<capacity;sample++){
            for(uint32_t channel=0;channel<channels;channel++){
                const uint8_t* unit=block+(selected*2u+channel)*16u;
                uint32_t filter=(unit[0]>>4)&3u,shift=unit[0]&15u;
                uint8_t packed=unit[2u+(sample>>1u)];
                int nibble=(int8_t)((sample&1u?packed>>4u:packed)<<4u)>>4;
                int64_t value=((int64_t)nibble<<(12u+shift))+(int64_t)previous[channel]*filter0[filter]+(int64_t)older[channel]*filter1[filter];
                int16_t decoded=clamp_audio((int)(value>>6));older[channel]=previous[channel];previous[channel]=decoded;
                if(channel==0)interleaved[output*2u]=decoded;
                if(stereo&&channel==1u)interleaved[output*2u+1u]=decoded;
            }
            if(!stereo)interleaved[output*2u+1u]=interleaved[output*2u];
            ++output;if((cd_last_coding_native&4u)!=0u)sample++;
        }
    }
    return output;
}
static uint32_t queue_native_cd_audio(){
    if(!(spu_control_native&0x8000u)&&!force_cd_audio_native)return 0;
    if(!cd_port.staged_size||runtime_audio_sector_native==cd_port.next_lba)return 0;
    runtime_audio_sector_native=cd_port.next_lba;
    uint32_t frames=0;
    bool xa=cd_last_mode_native==2u&&(cd_last_submode_native&4u)!=0u;
    if(force_cd_audio_native){write_windows_trace("runtime_audio_mode=",cd_last_mode_native);write_windows_trace("runtime_audio_submode=",cd_last_submode_native);write_windows_trace("runtime_audio_coding=",cd_last_coding_native);}
    if(xa){
        frames=decode_xa_audio(cd_port.sector,runtime_audio_interleaved_native,1024u);
        uint32_t source_rate=(cd_last_coding_native&4u)?18900u:37800u;
        uint32_t target=(frames*44100u+source_rate/2u)/source_rate;
        if(target>735u)target=735u;
        for(uint32_t i=target;i>0u;--i){
            uint32_t dest=i-1u;uint32_t position=(dest*source_rate);
            uint32_t base=position/44100u,next=base+1u;if(next>=frames)next=base;
            uint32_t fraction=position%44100u;
            for(uint32_t ch=0;ch<2;ch++){
                int32_t first=runtime_audio_interleaved_native[base*2u+ch];
                int32_t second=runtime_audio_interleaved_native[next*2u+ch];
                runtime_audio_interleaved_native[dest*2u+ch]=clamp_audio((first*(int32_t)(44100u-fraction)+second*(int32_t)fraction)/44100);
            }
        }
        frames=target;
    }
    else if(cd_last_audio_track_native){
        frames=cd_port.staged_size/4u;if(frames>1024u)frames=1024u;
        for(uint32_t i=0;i<frames;i++){runtime_audio_interleaved_native[i*2u]=(int16_t)(cd_port.sector[i*4u]|(cd_port.sector[i*4u+1u]<<8));runtime_audio_interleaved_native[i*2u+1u]=(int16_t)(cd_port.sector[i*4u+2u]|(cd_port.sector[i*4u+3u]<<8));}
    }
    for(uint32_t i=0;i<frames;i++){
        for(uint32_t channel=0;channel<2u;channel++){
            int32_t volume=(int16_t)(channel?spu_cd_volume_right_native:spu_cd_volume_left_native);
            int32_t main=(int16_t)(channel?spu_main_volume_right_native:spu_main_volume_left_native);
            if(force_cd_audio_native&&!volume)volume=0x4000;
            if(force_cd_audio_native&&!main)main=0x4000;
            int32_t value=(runtime_audio_interleaved_native[i*2u+channel]*volume)>>15;
            value=(value*main)>>15;
            int16_t sample=clamp_audio(value);runtime_audio_interleaved_native[i*2u+channel]=sample;
            uint32_t magnitude=sample<0?(uint32_t)(-sample):(uint32_t)sample;
            if(magnitude>runtime_audio_peak_native)runtime_audio_peak_native=magnitude;
            uint16_t bytes=(uint16_t)sample;runtime_audio_checksum_native^=bytes&255u;runtime_audio_checksum_native*=16777619u;runtime_audio_checksum_native^=bytes>>8;runtime_audio_checksum_native*=16777619u;
        }
    }
    runtime_audio_frames_native+=frames;
    if(force_cd_audio_native&&cd_last_audio_track_native&&frames>=2u){
        write_windows_trace("runtime_audio_cdda_0=",runtime_audio_interleaved_native[0]&0xffffu);
        write_windows_trace("runtime_audio_cdda_1=",runtime_audio_interleaved_native[1]&0xffffu);
        write_windows_trace("runtime_audio_cdda_2=",runtime_audio_interleaved_native[2]&0xffffu);
        write_windows_trace("runtime_audio_cdda_3=",runtime_audio_interleaved_native[3]&0xffffu);
    }
    return frames;
}
static uint32_t mix_native_spu_audio(){
    if(!(spu_control_native&0x8000u))return 0;
    uint32_t frames=735u,active=0;
    uint32_t active_voices=0;
    for(uint32_t frame=0;frame<frames;++frame){
        int32_t left=0,right=0;uint32_t frame_voices=0;
        for(uint32_t voice=0;voice<24u;++voice){
            if(!spu_voice_active_native[voice]||!spu_voice_pitch_native[voice])continue;
            ++frame_voices;
            if(!spu_voice_loaded_native[voice]){
                uint32_t block=spu_voice_block_native[voice];
                if(block>sizeof(spu_ram_native)-16u){spu_voice_active_native[voice]=0;continue;}
                uint8_t* data=spu_ram_native+block;uint32_t shift=data[0]&15u,filter=(data[0]>>4)&3u;
                static const int f0[4]={0,60,115,98},f1[4]={0,0,-52,-55};
                for(uint32_t sample=0;sample<28u;++sample){
                    uint8_t packed=data[2u+(sample>>1u)];
                    int nibble=(int8_t)((sample&1u?packed>>4u:packed)<<4u)>>4;
                    int64_t value=((int64_t)nibble<<(12u+shift))+(int64_t)spu_voice_old_native[voice]*f0[filter]+(int64_t)spu_voice_older_native[voice]*f1[filter];
                    int16_t decoded=clamp_audio((int)(value>>6));spu_voice_older_native[voice]=spu_voice_old_native[voice];spu_voice_old_native[voice]=decoded;
                    spu_voice_samples_native[voice*28u+sample]=decoded;
                }
                spu_voice_loaded_native[voice]=1;
            }
            uint32_t sample=(spu_voice_phase_native[voice]>>12u)%28u;
            int32_t wave=spu_voice_samples_native[voice*28u+sample];
            spu_voice_phase_native[voice]+=spu_voice_pitch_native[voice];
            if((spu_voice_phase_native[voice]>>12u)>=28u){
                uint32_t block=spu_voice_block_native[voice];
                if(block>sizeof(spu_ram_native)-16u){spu_voice_active_native[voice]=0;continue;}
                uint8_t flags=spu_ram_native[block+1u];spu_voice_phase_native[voice]%=28u<<12;
                spu_voice_loaded_native[voice]=0;
                if((flags&1u)!=0u&&(flags&2u)==0u){spu_voice_active_native[voice]=0;continue;}
                spu_voice_block_native[voice]=(flags&1u)!=0u?spu_voice_repeat_native[voice]:block+16u;
            }
            uint32_t& envelope=spu_voice_env_native[voice];
            uint32_t sustain=(((spu_voice_adsr_lo_native[voice])&15u)+1u)*0x800u;if(sustain>0x7fffu)sustain=0x7fffu;
            if(spu_voice_stage_native[voice]==0u){
                uint32_t step=0x2000u>>((spu_voice_adsr_lo_native[voice]>>10)&31u);if(!step)step=1;
                envelope=envelope>0x7fffu-step?0x7fffu:envelope+step;if(envelope==0x7fffu)spu_voice_stage_native[voice]=1;
            }else if(spu_voice_stage_native[voice]==1u){
                uint32_t step=0x400u>>((spu_voice_adsr_lo_native[voice]>>4)&15u);if(!step)step=1;
                envelope=envelope>sustain?((envelope-sustain<step)?sustain:envelope-step):envelope;if(envelope<=sustain)spu_voice_stage_native[voice]=2;
            }else if(spu_voice_stage_native[voice]==3u){
                uint32_t step=0x400u>>(spu_voice_adsr_hi_native[voice]&31u);if(!step)step=1;
                envelope=envelope>step?envelope-step:0;if(!envelope)spu_voice_active_native[voice]=0;
            }
            int32_t level=(wave*(int32_t)envelope)>>15;
            left+=(level*(int16_t)spu_voice_volume_left_native[voice])>>15;
            right+=(level*(int16_t)spu_voice_volume_right_native[voice])>>15;
        }
        left=(left*(int16_t)spu_main_volume_left_native)>>15;
        right=(right*(int16_t)spu_main_volume_right_native)>>15;
        int16_t l=clamp_audio(left),r=clamp_audio(right);
        runtime_audio_interleaved_native[frame*2u]=l;runtime_audio_interleaved_native[frame*2u+1u]=r;
        uint32_t magnitude=l<0?(uint32_t)(-l):(uint32_t)l;if(magnitude>runtime_audio_peak_native)runtime_audio_peak_native=magnitude;
        magnitude=r<0?(uint32_t)(-r):(uint32_t)r;if(magnitude>runtime_audio_peak_native)runtime_audio_peak_native=magnitude;
        if(l||r){
            ++active;
            uint16_t samples[2]={(uint16_t)l,(uint16_t)r};
            for(uint32_t sample=0;sample<2u;sample++){runtime_audio_checksum_native^=samples[sample]&255u;runtime_audio_checksum_native*=16777619u;runtime_audio_checksum_native^=samples[sample]>>8;runtime_audio_checksum_native*=16777619u;}
        }
        if(frame_voices>active_voices)active_voices=frame_voices;
    }
    runtime_audio_frames_native+=active?frames:0;
    write_windows_trace("runtime_audio_voices=",active_voices);
    return active?frames:0;
}
)";
    source << mdec_source << "\nstatic anyps1::MdecPort mdec;\n";
    source << gpu_renderer_source << "\nstatic anyps1::Ps1GpuRenderer gpu_renderer;\n";
    source << "static uint32_t irq_last_status;\n";
    source << "extern \"C\" uint32_t anyps1_host_loop_controller_state(void);\n";
    source << "static uint32_t host_mmio_read(uint32_t address){\n";
    source << "uint32_t offset=address-0x1F801000u;\n";
    source << "if(address>=0x1F801040u&&address<=0x1F80104Cu){controller_state_native=anyps1_host_loop_controller_state();if(trace_input_native){write_windows_trace(\"runtime_input_read_pc=\",pc);write_windows_trace(\"runtime_input_read_address=\",address);write_windows_trace(\"runtime_input_read_value=\",controller_state_native);}return controller_state_native;}\n";
    source << "if(address==0x1F801810u){gpu_renderer.vram=gpu_vram_native;return gpu_renderer.read_gp0();}\n";
    source << "if(address==0x1F801824u)return mdec.status;\n";
    source << "if(address==0x1F801080u)return mdec.dma_address;if(address==0x1F801084u)return mdec.dma_blocks;if(address==0x1F801088u)return mdec.dma_control;\n";
    source << "if(address==0x1F8010F4u){uint32_t completed_enabled=((dma_interrupt_control_native>>24u)&(dma_interrupt_control_native>>16u))&127u;return (dma_interrupt_control_native&0x7fffffffu)|(((dma_interrupt_control_native&0x8000u)||((dma_interrupt_control_native&0x800000u)&&completed_enabled))?0x80000000u:0u);}\n";
    source << "if(address==0x1F801814u)return 0x1C000000u|gpu_renderer.draw_status|(gpu_renderer.dma_direction<<29u)|(gpu_renderer.irq_pending?0x01000000u:0u);\n";
    source << "if(address>=0x1F801800u&&address<=0x1F801803u){uint32_t value=cd_port.read(address&3u);if(trace_cd_native){write_windows_trace(\"runtime_cd_read_address=\",address);write_windows_trace(\"runtime_cd_read_index=\",cd_port.index);write_windows_trace(\"runtime_cd_read_value=\",value);write_windows_trace(\"runtime_cd_read_flags=\",cd_port.flags);}return value;}\n";
    source << "if(address>=0x1F801C00u&&address<0x1F801D80u)return mmio_state[(offset>>2u)];\n";
    source << "if(trace_spu_native&&address>=0x1F801D80u&&address<0x1F801E00u){uint32_t value=mmio_state[offset>>2u];write_windows_trace(\"runtime_spu_read_pc=\",pc);write_windows_trace(\"runtime_spu_read_address=\",address);write_windows_trace(\"runtime_spu_read_value=\",value);return value;}\n";
    source << "if(offset<4096u)return mmio_state[offset>>2u];\n";
    source << "return 0u;}\n";
    source << "static void gpu_copy_ram_to_vram(uint32_t source,uint32_t destination,uint32_t count){uint32_t x=destination&1023u;uint32_t y=(destination>>10)&511u;for(uint32_t i=0;i<count&&i<0x100000u;i+=1u){uint32_t src=source+i*4u;if(src>=0x00200000u)break;uint32_t value=ram[src>>2u];uint32_t dx=(x+(i*2u))&1023u;uint32_t dy=y+((i*2u)/1024u);if(dy<512u){gpu_vram_native[dy*1024u+dx]=(uint16_t)(value&0xffffu);if(dx+1u<1024u)gpu_vram_native[dy*1024u+dx+1u]=(uint16_t)((value>>16)&0xffffu);}}gpu_counter_native+=1u;gpu_vram_write_count_native+=count*2u;}\n";
    source << "static int host_mmio_write(uint32_t address,uint32_t value);\n";
    source << gpu_dma_source << "\n";
    source << "static int host_mmio_write(uint32_t address,uint32_t value){\n";
    source << "if(address==0x1F801824u){mdec.write_control(value);return 0;}\n";
    source << "if(address==0x1F801820u){int error=mdec.write_word(value);if(error)write_windows_trace(\"unsupported_mdec_word=\",value);return error;}\n";
    source << "uint32_t offset=address-0x1F801000u;\n";
    source << "if(address==0x1F801814u){if(trace_gpu_native){write_windows_trace(\"runtime_gpu_gp1_pc=\",pc);write_windows_trace(\"runtime_gpu_gp1=\",value);}int status=gpu_renderer.write_gp1(value);gpu_display_x_native=gpu_renderer.display_x;gpu_display_y_native=gpu_renderer.display_y;gpu_display_width_native=gpu_renderer.display_width;gpu_display_height_native=gpu_renderer.display_height;return status;}\n";
    source << "if(address==0x1F801810u){if(trace_gpu_native){write_windows_trace(\"runtime_gpu_gp0_pc=\",pc);write_windows_trace(\"runtime_gpu_gp0=\",value);}++gpu_counter_native;int status=gpu_renderer.write_gp0(gpu_vram_native,value);gpu_vram_write_count_native=gpu_renderer.write_count;return status;}\n";
    source << R"(if(address>=0x1F801800u&&address<=0x1F801803u){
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
        int status=cd_port.write(address&3u,value,mmio_state[0x70u>>2]);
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
        ++dma_counter_native;
        mmio_state[offset>>2]=value;
        if(address==0x1F8010B8u && (value&0x01000000u)){
            unsigned& target=mmio_state[0xb0u>>2];
            unsigned words=mmio_state[0xb4u>>2]&65535u;
            if(!(value&0x10000000u) || (value&0x703u) || !cd_port.data_requested ||
               !words || words>(cd_port.sector_size-cd_port.cursor)/4u){
                write_windows_trace("unsupported_cd_dma=",value);return 17;
            }
            for(unsigned i=0;i<words;++i){
                unsigned packed=0;
                for(unsigned j=0;j<4;++j)packed|=cd_port.read_data()<<(8*j);
                ram[(target&0x1ffffcu)>>2]=packed;
                target=(target+4u)&0xffffffu;
            }
            mmio_state[offset>>2]&=~0x11000000u;
            dma_channel_source_native[3]=mmio_state[0xb0u>>2]&0x00ffffffu;
            dma_channel_bcr_native[3]=mmio_state[0xb4u>>2];
            dma_channel_chcr_native[3]=mmio_state[offset>>2];
            dma_channel_completed_native[3]=1u;
            dma_interrupt_control_native|=1u<<27u;
            if((dma_interrupt_control_native&0x8000u)||
               ((dma_interrupt_control_native&0x800000u)&&
                (dma_interrupt_control_native&(1u<<19u))))mmio_state[0x70u>>2]|=8u;
            return 0;
        }
        if(address==0x1F801080u)mdec.dma_address=value&0xfffffcu;
        if(address==0x1F801084u)mdec.dma_blocks=value;
        if(address==0x1F801088u){
            int error=mdec.start_dma(value,ram);
            if(error)write_windows_trace("unsupported_mdec_dma=",value);
            return error;
        }
        uint32_t channel=7u,base=0u;
        if(address>=0x1F801080u&&address<0x1F801090u){channel=0u;base=0x1F801080u;}
        else if(address>=0x1F801090u&&address<0x1F8010A0u){channel=1u;base=0x1F801090u;}
        else if(address>=0x1F8010A0u&&address<0x1F8010B0u){channel=2u;base=0x1F8010A0u;}
        else if(address>=0x1F8010B0u&&address<0x1F8010C0u){channel=3u;base=0x1F8010B0u;}
        else if(address>=0x1F8010C0u&&address<0x1F8010D0u){channel=4u;base=0x1F8010C0u;}
        else if(address>=0x1F8010D0u&&address<0x1F8010E0u){channel=5u;base=0x1F8010D0u;}
        else if(address>=0x1F8010E0u&&address<0x1F8010F0u){channel=6u;base=0x1F8010E0u;}
        if(channel<7u){
            uint32_t register_offset=(address-base)&0xCu;
            if(register_offset==0u)dma_channel_source_native[channel]=value&0x00ffffffu;
            else if(register_offset==4u)dma_channel_bcr_native[channel]=value;
            else if(register_offset==8u){
                dma_channel_chcr_native[channel]=value;
                if(!(value&0x01000000u))return 0;
                if(channel==2u){
                    dma_source_native=dma_channel_source_native[channel];
                    dma_bcr_native=dma_channel_bcr_native[channel];
                    dma_chcr_native=dma_channel_chcr_native[channel];
                    uint32_t transferred_nodes=0;
                    int status=anyps1::transfer_gpu_dma(ram,dma_source_native,dma_bcr_native,mmio_state[offset>>2],dma_count_native,
                        [](unsigned word){return host_mmio_write(0x1F801810u,word);},
                        &transferred_nodes);
                    if(status==0){
                        const uint32_t mode=(value>>9u)&3u;
                        if(mode==2u)gpu_dma_linked_nodes_native+=transferred_nodes;
                        else gpu_dma_block_words_native+=dma_count_native;
                        dma_channel_completed_native[channel]=1u;
                        dma_interrupt_control_native|=1u<<(24u+channel);
                        if((dma_interrupt_control_native&0x8000u)||
                           ((dma_interrupt_control_native&0x800000u)&&
                            (dma_interrupt_control_native&(1u<<(16u+channel)))))mmio_state[0x70u>>2]|=8u;
                    }
                    return status;
                }
                if(channel==0u){
                    int status=mdec.start_dma(value,ram);
                    if(status==0){
                        dma_channel_completed_native[channel]=1u;
                        dma_interrupt_control_native|=1u<<(24u+channel);
                        if((dma_interrupt_control_native&0x8000u)||
                           ((dma_interrupt_control_native&0x800000u)&&
                            (dma_interrupt_control_native&(1u<<(16u+channel)))))mmio_state[0x70u>>2]|=8u;
                    }
                    return status;
                }
                if(channel==4u){
                    uint32_t words=dma_channel_bcr_native[channel]&0xffffu;
                    uint32_t mode=(value>>9u)&3u;
                    uint32_t blocks=mode==1u?(dma_channel_bcr_native[channel]>>16u):1u;
                    if((mode!=0u&&mode!=1u)||!words||!blocks||
                       words>(0x80000u/4u)/blocks)
                        {write_windows_trace("unsupported_spu_dma=",value);return 17;}
                    uint32_t address=dma_channel_source_native[channel]&0x00fffffcu;
                    uint32_t spu_address=spu_transfer_address_native;
                    uint32_t transferred=0;
                    for(uint32_t block=0;block<blocks;++block){
                        for(uint32_t word=0;word<words;++word){
                            if(address>=sizeof(ram)||spu_address>sizeof(spu_ram_native)-4u)
                                {write_windows_trace("spu_dma_bounds=",spu_address);return 17;}
                            if(value&1u){
                                uint32_t data=ram[address>>2u];for(uint32_t byte=0;byte<4u;++byte)spu_ram_native[spu_address+byte]=(uint8_t)(data>>(byte*8u));
                            }else{
                                uint32_t data=0;for(uint32_t byte=0;byte<4u;++byte)data|=(uint32_t)spu_ram_native[spu_address+byte]<<(byte*8u);ram[address>>2u]=data;
                            }
                            address+=4u;spu_address+=4u;++transferred;
                        }
                    }
                    spu_transfer_address_native=spu_address&0x7ffffu;
                    dma_channel_chcr_native[channel]&=~0x11000000u;
                    mmio_state[offset>>2u]=dma_channel_chcr_native[channel];
                    dma_channel_completed_native[channel]=1u;
                    dma_interrupt_control_native|=1u<<(24u+channel);
                    if((dma_interrupt_control_native&0x8000u)||
                       ((dma_interrupt_control_native&0x800000u)&&
                        (dma_interrupt_control_native&(1u<<(16u+channel)))))mmio_state[0x70u>>2]|=8u;
                    spu_counter_native+=transferred;
                    spu_dma_words_native+=transferred;
                    return 0;
                }
                write_windows_trace("unsupported_dma_channel=",channel);
                write_windows_trace("dma_channel_source=",dma_channel_source_native[channel]);
                write_windows_trace("dma_channel_bcr=",dma_channel_bcr_native[channel]);
                write_windows_trace("dma_channel_chcr=",dma_channel_chcr_native[channel]);
                return 17;
            }
        }
        if(address==0x1F8010F4u){
            dma_interrupt_control_native=(dma_interrupt_control_native&~(value&0x7f000000u)&0x7f000000u)|(value&0x00ffffffu);
            uint32_t completed_enabled=((dma_interrupt_control_native>>24u)&(dma_interrupt_control_native>>16u))&127u;
            if((value&0x8000u)||((value&0x800000u)&&completed_enabled))mmio_state[0x70u>>2]|=8u;
            return 0;
        }
        return 0;
    }
)";
    source << R"(if(address>=0x1F801C00u&&address<0x1F801E00u){
        spu_counter_native+=1u;mmio_state[offset>>2u]=value;
        if(address==0x1F801DA6u)spu_transfer_address_native=(value&0xffffu)*8u;
        if(address==0x1F801DA8u){
            if(spu_transfer_address_native>sizeof(spu_ram_native)-2u)return 17;
            spu_ram_native[spu_transfer_address_native]=(uint8_t)value;
            spu_ram_native[spu_transfer_address_native+1u]=(uint8_t)(value>>8);
            spu_transfer_address_native=(spu_transfer_address_native+2u)&0x7ffffu;
            spu_direct_words_native++;
        }
        if(address==0x1F801DAAu)spu_control_native=value&0xffffu;
        if(address==0x1F801D80u)spu_main_volume_left_native=value&0xffffu;
        if(address==0x1F801D82u)spu_main_volume_right_native=value&0xffffu;
        if(address==0x1F801DB0u)spu_cd_volume_left_native=value&0xffffu;
        if(address==0x1F801DB2u)spu_cd_volume_right_native=value&0xffffu;
        if(trace_spu_native&&(address==0x1F801D80u||address==0x1F801D82u||address==0x1F801DAAu||
            address==0x1F801DA6u||address==0x1F801DA8u||
            address<0x1F801D80u||
            (address>=0x1F801D88u&&address<=0x1F801D8Eu))){
            write_windows_trace("runtime_spu_write_pc=",pc);
            write_windows_trace("runtime_spu_write_address=",address);
            write_windows_trace("runtime_spu_write_value=",value);
            write_windows_trace("runtime_spu_write_control=",spu_control_native);
        }
        if(address>=0x1F801C00u&&address<0x1F801D80u){
            uint32_t voice_offset=address-0x1F801C00u,voice=voice_offset/16u,reg=voice_offset%16u;
            if(voice<24u){
                if(reg==0u)spu_voice_volume_left_native[voice]=value&0xffffu;
                else if(reg==2u)spu_voice_volume_right_native[voice]=value&0xffffu;
                else if(reg==4u)spu_voice_pitch_native[voice]=value&0xffffu;
                else if(reg==6u)spu_voice_start_native[voice]=(value&0xffffu)*8u;
                else if(reg==8u)spu_voice_adsr_lo_native[voice]=value&0xffffu;
                else if(reg==10u)spu_voice_adsr_hi_native[voice]=value&0xffffu;
                else if(reg==12u)spu_voice_env_native[voice]=value&0x7fffu;
                else if(reg==14u)spu_voice_repeat_native[voice]=(value&0xffffu)*8u;
            }
        }
        if(address==0x1F801D88u||address==0x1F801D8Au||address==0x1F801D8Cu||address==0x1F801D8Eu){
            uint32_t first=address==0x1F801D8Au||address==0x1F801D8Eu?16u:0u;
            bool key_on=address==0x1F801D88u||address==0x1F801D8Au;
            if(value&&key_on)spu_key_on_events_native++;
            else if(value)spu_key_off_events_native++;
            for(uint32_t bit=0;bit<16u;++bit)if((value&(1u<<bit))!=0u){
                uint32_t voice=first+bit;if(voice>=24u)continue;
                if(key_on){spu_voice_active_native[voice]=1;spu_voice_env_native[voice]=0;spu_voice_stage_native[voice]=0;spu_voice_phase_native[voice]=0;spu_voice_block_native[voice]=spu_voice_start_native[voice];spu_voice_old_native[voice]=spu_voice_older_native[voice]=0;spu_voice_loaded_native[voice]=0;}
                else spu_voice_stage_native[voice]=3;
                if(key_on){
                    write_windows_trace("runtime_spu_key_voice=",voice);
                    write_windows_trace("runtime_spu_key_pitch=",spu_voice_pitch_native[voice]);
                    write_windows_trace("runtime_spu_key_start=",spu_voice_start_native[voice]);
                    write_windows_trace("runtime_spu_key_adsr_lo=",spu_voice_adsr_lo_native[voice]);
                    write_windows_trace("runtime_spu_key_adsr_hi=",spu_voice_adsr_hi_native[voice]);
                    write_windows_trace("runtime_spu_key_control=",spu_control_native);
                }
            }
        }
        return 0;
    }
)";
    source << "if(offset<4096u){mmio_state[offset>>2u]=value;return 0;}return 17;}\n";
    source << "static int host_bios_supported(uint32_t vector,uint32_t function){\n";
    for (const std::uint32_t vector_id : {0xA0u, 0xB0u, 0xC0u}) {
        emit_ps1_bios_dispatch(
            source,
            vector_id,
            [](std::ostringstream& output, std::uint32_t vector) {
                output << "if(vector==" << vector << "u){";
            },
            [](std::ostringstream& output,
               std::uint32_t,
               std::uint32_t function) {
                output << "if(function==0x" << std::hex << function
                       << std::dec << "u)return 1;";
            },
            [](std::ostringstream& output, std::uint32_t) {
                output << "} \n";
            });
    }
    source << "return 0;}\n";
    source << R"(
static uint32_t irq_buffer, irq_active, irq_count;
static uint32_t irq_saved_pc[8];
static uint32_t irq_saved_regs[8][32], irq_saved_hi[8], irq_saved_lo[8], irq_saved_status[8];
static const unsigned jump_regs[]={31,29,30,16,17,18,19,20,21,22,23,28};
static bool is_bios_target(uint32_t target){
    if(target==0xa0u||target==0xb0u||target==0xc0u)return true;
    const uint32_t low=target&0x00ffffffu;
    return low<=0xffu&&((target&0xff000000u)==0xa0000000u||
        (target&0xff000000u)==0xb0000000u||(target&0xff000000u)==0xc0000000u);
}
static uint32_t bios_vector(uint32_t target){
    return target<0x100u?target:target>>24;
}
static uint32_t bios_function(uint32_t target){
    return target<0x100u?regs[9]:target&0xffu;
}
static uint32_t canonical_program_target(uint32_t target){
    const uint32_t physical=target&0x1fffffffu;
    if(!is_bios_target(target)&&target>=0xa0000000u&&target<0xc0000000u&&physical<0x00200000u)
        return 0x80000000u|physical;
    return target;
}
static uint32_t* jump_buffer(uint32_t address){
    uint32_t physical=address&0x1fffffffu;
    if(!address||(address&3u)||physical>sizeof(ram)-sizeof(jump_regs)||
       (address>=0x20000000u&&(address<0x80000000u||address>=0xc0000000u))){
        write_windows_trace("invalid_jump_buffer=",address);ExitProcess(17u);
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
        write_windows_trace("invalid_irq_buffer=",irq_buffer);ExitProcess(17u);
    }
    if(action==anyps1::Ps1InterruptDispatchAction::InvalidDepth){
        write_windows_trace("invalid_irq_depth=",irq_active);ExitProcess(17u);
    }
    uint32_t* context=jump_buffer(irq_buffer);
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
    regs[2]=1;pc=regs[31];next_pc=pc+4;cop0[12]&=~1u;
    ++irq_active;++irq_count;
}
static bool copy_guest_memory(uint32_t destination,uint32_t source,uint32_t size){
    destination&=0x1fffffffu;source&=0x1fffffffu;
    if(destination>=sizeof(ram)||source>=sizeof(ram)||size>sizeof(ram)||
       destination>sizeof(ram)-size||source>sizeof(ram)-size)return false;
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
    source&=0x1fffffffu;destination&=0x1fffffffu;
    if(source>=sizeof(ram)||destination>=sizeof(ram))return false;
    const uint8_t* bytes=(const uint8_t*)ram;
    uint32_t size=0;
    while(source+size<sizeof(ram)&&bytes[source+size]!=0)++size;
    if(source+size>=sizeof(ram)||!copy_guest_memory(destination,source,size+1u))return false;
    result=regs[4];return true;
}
static bool guest_file_path(uint32_t address,char* path,unsigned capacity){
    address&=0x1fffffffu;
    if(address>=sizeof(ram)||capacity<2u)return false;
    const uint8_t* bytes=(const uint8_t*)ram;
    unsigned length=0;
    while(address+length<sizeof(ram)&&length+1u<capacity&&
          bytes[address+length]){
        char ch=(char)bytes[address+length];
        path[length++]=ch;
    }
    path[length]=0;
    if(length==0u||length+1u>=capacity)return false;
    auto lower=[](char value){
        return value>='A'&&value<='Z'?(char)(value+32):value;
    };
    const bool sim=length>=4u&&lower(path[0])=='s'&&
        lower(path[1])=='i'&&lower(path[2])=='m'&&path[3]==':';
    const bool cdrom=length>=6u&&lower(path[0])=='c'&&
        lower(path[1])=='d'&&lower(path[2])=='r'&&
        lower(path[3])=='o'&&lower(path[4])=='m'&&path[5]==':';
    if(!sim&&!cdrom)return false;
    unsigned offset=sim?4u:6u;
    while(offset<length&&(path[offset]=='\\'||path[offset]=='/'))++offset;
    if(offset+1u<length&&path[offset+1u]==':')offset+=2u;
    while(offset<length&&(path[offset]=='\\'||path[offset]=='/'))++offset;
    unsigned output=0;
    for(;offset<length&&path[offset]!=';';++offset){
        char value=path[offset];
        path[output++]=value=='/'?'\\':value;
    }
    path[output]=0;
    return output!=0u;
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
    for(unsigned slot=1u;slot<256u;++slot){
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
    address&=0x1fffffffu;
    if(address>=sizeof(ram)||size>sizeof(ram)-address){result=0xffffffffu;return true;}
    uint32_t bytes=0;
    result=ReadFile(native_file_handles[handle],(uint8_t*)ram+address,size,&bytes,0)?bytes:0xffffffffu;
    return true;
}
static bool write_guest_file(uint32_t handle,uint32_t address,uint32_t size,uint32_t& result){
    if(handle>=256u||!native_file_handles[handle])return false;
    address&=0x1fffffffu;
    if(address>=sizeof(ram)||size>sizeof(ram)-address){result=0xffffffffu;return true;}
    uint32_t bytes=0;
    result=WriteFile(native_file_handles[handle],(const uint8_t*)ram+address,size,&bytes,0)?bytes:0xffffffffu;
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
    first&=0x1fffffffu;second&=0x1fffffffu;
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
        ExitProcess(17u);
    }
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
        cd_port.remove();
    }else if(vector==0xa0u&&function==0x49u){
        regs[2]=(uint32_t)host_mmio_write(0x1F801810u,regs[4]);
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x17u){
        if(!compare_guest_strings_unbounded(regs[4],regs[5],regs[2])){
            write_windows_trace("invalid_bios_string_compare_first=",regs[4]);
            write_windows_trace("invalid_bios_string_compare_second=",regs[5]);
            ExitProcess(17u);
        }
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x18u){
        if(!compare_guest_strings(regs[4],regs[5],regs[6],regs[2])){
            write_windows_trace("invalid_bios_string_compare_first=",regs[4]);
            write_windows_trace("invalid_bios_string_compare_second=",regs[5]);
            write_windows_trace("invalid_bios_string_compare_size=",regs[6]);
            ExitProcess(17u);
        }
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x19u){
        if(!copy_guest_string(regs[4],regs[5],regs[2])){
            write_windows_trace("invalid_bios_string_copy_destination=",regs[4]);
            write_windows_trace("invalid_bios_string_copy_source=",regs[5]);
            ExitProcess(17u);
        }
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x1bu){
        uint32_t address=regs[4]&0x1fffffffu;
        if(address>=sizeof(ram)){
            write_windows_trace("invalid_bios_strlen_address=",regs[4]);
            ExitProcess(17u);
        }
        uint32_t length=0;
        while(address+length<sizeof(ram)&&((uint8_t*)ram)[address+length])++length;
        if(address+length>=sizeof(ram)){
            write_windows_trace("unterminated_bios_string=",regs[4]);
            ExitProcess(17u);
        }
        regs[2]=length;
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x2au){
        if(!copy_guest_memory(regs[4],regs[5],regs[6])){
            write_windows_trace("invalid_bios_memory_copy_destination=",regs[4]);
            write_windows_trace("invalid_bios_memory_copy_source=",regs[5]);
            write_windows_trace("invalid_bios_memory_copy_size=",regs[6]);
            ExitProcess(17u);
        }
        regs[2]=regs[4];
    }else if(vector==0xa0u&&function==0x2bu){
        uint32_t address=regs[4]&0x1fffffffu,value=regs[5]&0xffu,size=regs[6];
        if(address>=sizeof(ram)||size>sizeof(ram)-address){
            write_windows_trace("invalid_bios_memset_destination=",regs[4]);
            write_windows_trace("invalid_bios_memset_size=",size);
            ExitProcess(17u);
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
    }else if(vector==0xa0u&&function==0x28u){
        uint32_t address=regs[4]&0x1fffffffu,size=regs[5];
        if(address>=sizeof(ram)||size>sizeof(ram)-address){
            write_windows_trace("invalid_bios_bzero_destination=",regs[4]);
            write_windows_trace("invalid_bios_bzero_size=",size);
            ExitProcess(17u);
        }
        for(uint32_t index=0;index<size;++index)((uint8_t*)ram)[address+index]=0;
        regs[2]=regs[4];
        next_pc=resume;delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0x43u){
        uint32_t physical=regs[4]&0x1fffffffu;
        if(physical>sizeof(ram)-40u){
            write_windows_trace("invalid_bios_exec_address=",regs[4]);
            ExitProcess(17u);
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
            ExitProcess(17u);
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
            ExitProcess(17u);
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
    }else if(vector==0xb0u&&function==0x19u){
        jump_buffer(regs[4]);irq_buffer=regs[4];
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
    }else if(vector==0xb0u&&(function==0x32u||function==0x33u||function==0x34u||function==0x35u||function==0x36u||function==0x37u||function==0x45u)){
        regs[2]=0;
    }else if(vector==0xb0u&&(function==0x12u||function==0x13u||function==0x14u||function==0x15u||function==0x16u)){
        regs[2]=0;
    }else if(vector==0xb0u&&(function==0x02u||function==0x04u||function==0x05u)){
        regs[2]=0;
    }else if(vector==0xc0u&&function==0x0au){
        regs[2]=0;
    }else     if(vector==0xb0u&&(function>=0x07u&&function<=0x0du)){
        regs[2]=1;
        if(trace_bios_events_native)
            write_windows_trace("runtime_bios_event_v0=",regs[2]);
        next_pc=resume;delay_remaining=0;return;
    }
    regs[2]=0;next_pc=resume;delay_remaining=0;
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
    source << "else if(cop_rs==16u){if(function==0x10u)cop0[12]&=~3u;else if(function==0x01u||function==0x02u||function==0x06u||function==0x08u){}else{write_windows_trace(\"unsupported_cop0_word=\",word);ExitProcess(16u);}}\n";
    source << "else{write_windows_trace(\"unsupported_cop0_word=\",word);ExitProcess(16u);}}\n";
    source << "return;\n";
    source << "case 11:\n";
    source << "{uint32_t cop_rs=(word>>21)&31u;uint32_t cop_rd=(word>>11)&31u;uint32_t function=word&63u;\n";
    source << "if(cop_rs==0)regs[rt]=gte_data[cop_rd];\n";
    source << "else if(cop_rs==2)regs[rt]=gte_ctrl[cop_rd];\n";
    source << "else if(cop_rs==4)gte_data[cop_rd]=regs[rt];\n";
    source << "else if(cop_rs==6)gte_ctrl[cop_rd]=regs[rt];\n";
    source << "else if(cop_rs==17&&function==0x30u){\n";
    source << "for(uint32_t vertex=0;vertex<3;vertex++){int32_t vx=(int16_t)(gte_data[vertex*2u]&0xFFFFu);int32_t vy=(int16_t)((gte_data[vertex*2u]>>16)&0xFFFFu);int32_t vz=(int16_t)(gte_data[vertex*2u+1u]&0xFFFFu);\n";
    source << "int64_t x=(int64_t)((int32_t)gte_ctrl[0]*(int32_t)vx+(int32_t)gte_ctrl[1]*(int32_t)vy+(int32_t)gte_ctrl[2]*(int32_t)vz)>>12;int64_t y=(int64_t)((int32_t)gte_ctrl[3]*(int32_t)vx+(int32_t)gte_ctrl[4]*(int32_t)vy+(int32_t)gte_ctrl[5]*(int32_t)vz)>>12;int64_t z=(int64_t)((int32_t)gte_ctrl[6]*(int32_t)vx+(int32_t)gte_ctrl[7]*(int32_t)vy+(int32_t)gte_ctrl[8]*(int32_t)vz)>>12;\n";
    source << "gte_data[25]=x>>0;gte_data[26]=y>>0;gte_data[27]=z>>0;gte_data[12+vertex]=(uint32_t)x;gte_data[16+vertex]=(uint32_t)z;}\n";
    source << "}\n";
    source << "else if(cop_rs==24&&function==0x1Bu){\n";
    source << "int32_t vx=(int16_t)(gte_data[0]&0xFFFFu);int32_t vy=(int16_t)(gte_data[0]>>16);int32_t vz=(int16_t)gte_data[1];\n";
    source << "int64_t x=(int64_t)((int32_t)gte_ctrl[0]*vx+(int32_t)gte_ctrl[1]*vy+(int32_t)gte_ctrl[2]*vz)>>12;int64_t y=(int64_t)((int32_t)gte_ctrl[3]*vx+(int32_t)gte_ctrl[4]*vy+(int32_t)gte_ctrl[5]*vz)>>12;int64_t z=(int64_t)((int32_t)gte_ctrl[6]*vx+(int32_t)gte_ctrl[7]*vy+(int32_t)gte_ctrl[8]*vz)>>12;\n";
    source << "int32_t r=(int32_t)x+(int32_t)gte_ctrl[24];int32_t g=(int32_t)y+(int32_t)gte_ctrl[25];int32_t b=(int32_t)z+(int32_t)gte_ctrl[26];\n";
    source << "gte_data[9]=(uint32_t)(r<0?0:r>32767?32767:r);gte_data[10]=(uint32_t)(g<0?0:g>32767?32767:g);gte_data[11]=(uint32_t)(b<0?0:b>32767?32767:b);gte_data[22]=gte_data[9];gte_data[23]=gte_data[10];gte_data[24]=gte_data[11];}\n";
    source << "else if(function==0x2Du&&(word==0x4A58002Du||word==0x4B58002Du)){int64_t z=(int32_t)gte_data[16]+(int32_t)gte_data[17]+(int32_t)gte_data[18];int64_t mac=(int32_t)gte_ctrl[29]*z>>12;gte_data[25]=(uint32_t)mac;gte_data[7]=(uint32_t)(mac<0?0:mac>65535?65535:mac);}\n";
    source << "else if(function==0x2Eu&&(word==0x4A68002Eu||word==0x4B68002Eu)){int64_t z=(int32_t)gte_data[16]+(int32_t)gte_data[17]+(int32_t)gte_data[18]+(int32_t)gte_data[19];int64_t mac=(int32_t)gte_ctrl[30]*z>>12;gte_data[25]=(uint32_t)mac;gte_data[7]=(uint32_t)(mac<0?0:mac>65535?65535:mac);}\n";
    source << "else if(word==0x4B18043Fu){for(uint32_t v=0;v<3;v++){gte_data[0]=gte_data[v*2u];gte_data[1]=gte_data[v*2u+1u];gte_data[9+v]=gte_data[25];gte_data[16+v]=gte_data[27];}}\n";
    source << "else if(word==0x4B380413u||word==0x4B400014u||word==0x4B48001Cu||word==0x4B08041Eu||word==0x4B200020u||word==0x4A680029u||word==0x4B78002Au||word==0x4A68003Du||word==0x4A68003Eu){gte_data[9]=gte_data[25];gte_data[10]=gte_data[26];gte_data[11]=gte_data[27];gte_data[22]=gte_data[9];gte_data[23]=gte_data[10];gte_data[24]=gte_data[11];}\n";
    source << "else if(function==0x06u||function==0x10u||function==0x11u||function==0x12u||function==0x13u||function==0x14u||function==0x16u||function==0x1Cu||function==0x1Eu||function==0x20u||function==0x28u||function==0x29u||function==0x2Au||function==0x3Du||function==0x3Eu){gte_data[25]=gte_data[0];gte_data[26]=gte_data[1];gte_data[27]=gte_data[2];gte_data[9]=gte_data[25];gte_data[10]=gte_data[26];gte_data[11]=gte_data[27];}\n";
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
    source << "{uint32_t take=0;if((word>>26)==4)take=regs[rs]==regs[rt];else if((word>>26)==5)take=regs[rs]!=regs[rt];else if((word>>26)==6)take=(int32_t)regs[rs]<=0;else if((word>>26)==7)take=(int32_t)regs[rs]>0;else if((word>>26)==1u){uint32_t rt=(word>>16)&31u;if(rt==0u)take=(int32_t)regs[rs]<0;else if(rt==1u)take=(int32_t)regs[rs]>=0;else if(rt==16u){regs[31]=address+8u;take=(int32_t)regs[rs]<0;}else if(rt==17u){regs[31]=address+8u;take=(int32_t)regs[rs]>=0;}}else if((word>>26)==0x12u){uint32_t cop_rs=(word>>21)&31u;uint32_t bc_rt=(word>>16)&31u;if((cop_rs==8u||cop_rs==12u)&&bc_rt<=3u){take=((gte_data[31]&0x80000000u)!=0u)==((bc_rt&1u)!=0u);}}if(take){pending_target=target;delay_remaining=2u;}}\n";
    source << "return;\n";
    source << "case 15:\n";
    source << "{uint32_t vector=is_bios_target(target)?bios_vector(target):0u;if(vector){if((word>>26)==3u)regs[31]=address+8u;execute_windows_delay_slot(address+4u);finish_bios_call(vector,bios_function(target),regs[31]);return;}}\n";
    source << "if(target==0x32u||target==0x33u||target==0x34u||target==0x35u||target==0x36u){if((word>>26)==3)regs[31]=address+8u;uint32_t vector=target;uint32_t fd=regs[4];if(vector==0x32u){uint32_t path_address=regs[4]&0x1FFFFFFFu;char path_native[260];uint32_t path_index=0u;while(path_index<259u&&path_address+path_index<0x00200000u){char ch=(char)*((uint8_t*)ram+(path_address+path_index));path_native[path_index++]=ch;if(ch==0)break;}path_native[path_index<260u?path_index:259u]=0;if(path_index==0u||path_native[0]==0)regs[2]=0xffffffffu;else{void* handle_native=CreateFileA(path_native,(uint32_t)(regs[5]&0x3u)==1u?0x40000000u:0x80000000u,1u,0,regs[5]&0x1u?2u:3u,0x80u,0);if(handle_native==(void*)-1)regs[2]=0xffffffffu;else{uint32_t slot=1u;for(;slot<256u&&native_file_handles[slot]!=0;++slot);if(slot>=256u){CloseHandle(handle_native);regs[2]=0xffffffffu;}else{native_file_handles[slot]=handle_native;regs[2]=slot;}}}}else if(vector==0x33u){uint32_t distance=regs[5];uint32_t method=regs[6]&3u;uint32_t handle_slot=fd;if(handle_slot>=256u||native_file_handles[handle_slot]==0)regs[2]=0xffffffffu;else{int32_t result=(int32_t)SetFilePointer(native_file_handles[handle_slot],(int32_t)distance,0,method);regs[2]=(uint32_t)result;}}else if(vector==0x34u){uint32_t handle_slot=fd;uint32_t buffer_address=regs[5]&0x1FFFFFFFu;uint32_t size=regs[6];if(handle_slot>=256u||native_file_handles[handle_slot]==0||buffer_address+size>0x00200000u)regs[2]=0xffffffffu;else{uint32_t bytes=0;if(ReadFile(native_file_handles[handle_slot],(void*)((uint8_t*)ram+buffer_address),size,&bytes,0))regs[2]=bytes;else regs[2]=0xffffffffu;}}else if(vector==0x35u){uint32_t handle_slot=fd;uint32_t buffer_address=regs[5]&0x1FFFFFFFu;uint32_t size=regs[6];if(handle_slot>=256u||native_file_handles[handle_slot]==0||buffer_address+size>0x00200000u)regs[2]=0xffffffffu;else{uint32_t bytes=0;if(WriteFile(native_file_handles[handle_slot],(const void*)((uint8_t*)ram+buffer_address),size,&bytes,0))regs[2]=bytes;else regs[2]=0xffffffffu;}}else if(vector==0x36u){uint32_t handle_slot=fd;if(handle_slot>=256u||native_file_handles[handle_slot]==0)regs[2]=0xffffffffu;else{CloseHandle(native_file_handles[handle_slot]);native_file_handles[handle_slot]=0;regs[2]=0u;}}pending_target=address+8u;delay_remaining=2u;return;}\n";
    source << "if((word>>26)==3)regs[31]=address+8u;if(target<0x100u||target>=0x80010000u){pending_target=target;delay_remaining=2u;}else{write_windows_trace(\"invalid_static_jal_target=\",target);ExitProcess(17u);}\n";
    source << "return;\n";
    source << "case 16:\n";
    source << "{uint32_t raw_target=regs[rs];uint32_t target=canonical_program_target(raw_target);if(!is_bios_target(raw_target)&&target!=raw_target){trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;execute_windows_delay_slot(address+4u);pending_target=target;next_pc=target;delay_remaining=0u;return;}}\n";
    source << "{uint32_t target=regs[rs];trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;write_windows_trace(\"jr_source_pc=\",address);write_windows_trace(\"jr_target_register=\",rs);write_windows_trace(\"jr_target_value=\",target);write_windows_trace(\"jr_stack_depth=\",native_call_depth);}\n";
    source << "{uint32_t target=regs[rs];uint32_t vector=is_bios_target(target)?bios_vector(target):0u;if(vector){execute_windows_delay_slot(address+4u);finish_bios_call(vector,bios_function(target),regs[31]);return;} }\n";
    source << "{uint32_t target=regs[rs];uint32_t vector=target<0x100u?target:(target&0xFF000000u)>>24u;if(vector==0xA0u){uint32_t function=regs[9];if(function==0x00u){uint32_t path_address=regs[4]&0x1FFFFFFFu;char path_native[260];uint32_t path_index=0u;while(path_index<259u&&path_address+path_index<0x00200000u){char ch=(char)*((uint8_t*)ram+(path_address+path_index));path_native[path_index++]=ch;if(ch==0)break;}path_native[path_index<260u?path_index:259u]=0;void* handle_native=CreateFileA(path_native,regs[5]&0x1u?0x40000000u:0x80000000u,1u,0,regs[5]&0x1u?2u:3u,0x80u,0);if(handle_native==(void*)-1)regs[2]=0xffffffffu;else{uint32_t slot=1u;for(;slot<256u&&native_file_handles[slot]!=0;++slot);if(slot<256u){native_file_handles[slot]=handle_native;regs[2]=slot;}else{CloseHandle(handle_native);regs[2]=0xffffffffu;}}}else if(function==0x01u){uint32_t fd=regs[4];uint32_t distance=regs[5];uint32_t method=regs[6]&3u;if(fd>=256u||native_file_handles[fd]==0)regs[2]=0xffffffffu;else regs[2]=(uint32_t)SetFilePointer(native_file_handles[fd],(int32_t)distance,0,method);}else if(function==0x02u){uint32_t fd=regs[4];uint32_t address=regs[5]&0x1FFFFFFFu;uint32_t size=regs[6];if(fd>=256u||native_file_handles[fd]==0||address+size>0x00200000u)regs[2]=0xffffffffu;else{uint32_t bytes=0;if(ReadFile(native_file_handles[fd],(void*)((uint8_t*)ram+address),size,&bytes,0))regs[2]=bytes;else regs[2]=0xffffffffu;}}else if(function==0x03u){uint32_t fd=regs[4];uint32_t address=regs[5]&0x1FFFFFFFu;uint32_t size=regs[6];if(fd>=256u||native_file_handles[fd]==0||address+size>0x00200000u)regs[2]=0xffffffffu;else{uint32_t bytes=0;if(WriteFile(native_file_handles[fd],(const void*)((uint8_t*)ram+address),size,&bytes,0))regs[2]=bytes;else regs[2]=0xffffffffu;}}else if(function==0x04u){uint32_t fd=regs[4];if(fd>=256u||native_file_handles[fd]==0)regs[2]=0xffffffffu;else{CloseHandle(native_file_handles[fd]);native_file_handles[fd]=0;regs[2]=0u;}}pending_target=address+8u;delay_remaining=2u;return;}}\n";
    source << "{uint32_t target=regs[rs];trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;execute_windows_delay_slot(address+4u);uint32_t vector=target<0x100u?target:(target&0xFF000000u)>>24u;if(target==0u||(target>=0x00200000u&&target<0x80010000u)){write_windows_trace(\"jr_source_pc=\",address);write_windows_trace(\"jr_target_register=\",rs);write_windows_trace(\"jr_target_value=\",target);write_windows_trace(\"jr_stack_depth=\",native_call_depth);ExitProcess(17u);}if(vector==0xB0u||vector==0xC0u){uint32_t function=regs[9];if(host_bios_supported(vector,function)){regs[2]=0u;pending_target=address+8u;delay_remaining=2u;}else{write_windows_trace(\"bios_pc=\",address);write_windows_trace(\"unsupported_bios_vector=\",vector);write_windows_trace(\"unsupported_bios_function=\",function);ExitProcess(17u);}}else if(vector==0xA0u){write_windows_trace(\"bios_pc=\",address);write_windows_trace(\"unsupported_bios_vector=\",vector);write_windows_trace(\"unsupported_bios_function=\",regs[9]);ExitProcess(17u);}else{pending_target=target;next_pc=target;delay_remaining=0u;}return;}\n";
    source << "return;\n";
    source << "case 17:\n";
    source << "{uint32_t raw_target=regs[rs];uint32_t target=canonical_program_target(raw_target);if(!is_bios_target(raw_target)&&target!=raw_target){regs[rd]=address+8u;trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;execute_windows_delay_slot(address+4u);pending_target=target;next_pc=target;delay_remaining=0u;return;}}\n";
    source << "{uint32_t target=regs[rs];uint32_t vector=is_bios_target(target)?bios_vector(target):0u;if(vector){if(rd)regs[rd]=address+8u;execute_windows_delay_slot(address+4u);finish_bios_call(vector,bios_function(target),regs[31]);return;} }\n";
    source << "{uint32_t target=regs[rs];trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;execute_windows_delay_slot(address+4u);uint32_t vector=target<0x100u?target:(target&0xFF000000u)>>24u;if(target==0u||(target>=0x00200000u&&target<0x80010000u)){write_windows_trace(\"jalr_source_pc=\",address);write_windows_trace(\"jalr_target_register=\",rs);write_windows_trace(\"jalr_target_value=\",target);write_windows_trace(\"jalr_stack_depth=\",native_call_depth);if(address>=0x80010000u&&address<0x80020000u){write_windows_trace(\"jalr_ram_800a0000=\",ram[0xA0000u>>2u]);}ExitProcess(17u);}if(vector==0xB0u||vector==0xC0u){uint32_t function=regs[9];if(host_bios_supported(vector,function)){regs[rd]=address+8u;regs[2]=0u;pending_target=address+8u;delay_remaining=2u;return;}write_windows_trace(\"bios_pc=\",address);write_windows_trace(\"unsupported_bios_vector=\",vector);write_windows_trace(\"unsupported_bios_function=\",function);ExitProcess(17u);}}\n";
    source << "regs[rd]=address+8u;pending_target=trace_target_value;next_pc=trace_target_value;delay_remaining=0u;\n";
    source << "return;\n";
    source << R"(case 18: case 19:{
        const uint32_t ea=(regs[rs]+(int16_t)immediate)&0x1fffffffu, opcode=word>>26;
        const bool load=kind==18;
        uint32_t value=regs[rt];
        if(ea>=0x1fc00000u){if(load)regs[rt]=0;return;}
        if(ea>=0x1f801000u && ea<0x1f802000u){
            if(opcode==0x22u || opcode==0x26u || opcode==0x2au || opcode==0x2eu){
                write_windows_trace(load?"unsupported_mmio_load_address=":"unsupported_mmio_store_address=",ea);
                ExitProcess(17u);return;
            }
            if(load)value=host_mmio_read(ea);
            else{
                int status=host_mmio_write(ea,value);
                if(status){
                    write_windows_trace("mmio_store_error_address=",ea);
                    write_windows_trace("mmio_store_error_value=",value);
                    write_windows_trace("mmio_store_error_status=",status);
                    ExitProcess(17u);
                }
                return;
            }
        }else{
            uint32_t* cell;
            if(ea<0x00900000u)cell=&ram[(ea&0x1fffffu)>>2];
            else if(ea>=0x1f800000u && ea<0x1f800400u)cell=&scratchpad[(ea&1023u)>>2];
            else{write_windows_trace(load?"invalid_load_address=":"invalid_store_address=",ea);ExitProcess(17u);return;}
            const uint32_t shift=(ea&3u)*8u;
            if(opcode==0x22u){const unsigned n=24u-shift;regs[rt]=(value&~(~0u<<n))|(*cell<<n);return;}
            if(opcode==0x26u){regs[rt]=(value&~(~0u>>shift))|(*cell>>shift);return;}
            if(opcode==0x2au){const unsigned n=24u-shift;*cell=(*cell&~(~0u>>n))|(value>>n);return;}
            if(opcode==0x2eu){*cell=(*cell&~(~0u<<shift))|(value<<shift);return;}
            if(ea&(size_value-1u)){write_windows_trace(load?"unaligned_load_address=":"unaligned_store_address=",ea);ExitProcess(17u);return;}
            if(load)value=*cell>>shift;
            else{
                if(trace_ram_address_native && ea==trace_ram_address_native){
                    write_windows_trace("runtime_ram_store_pc=",address);
                    write_windows_trace("runtime_ram_store_address=",ea);
                    write_windows_trace("runtime_ram_store_value=",value);
                }
                const uint32_t mask=size_value==1?255u:size_value==2?65535u:~0u;
                *cell=(*cell&~(mask<<shift))|((value&mask)<<shift);
                return;
            }
        }
        if(load&&trace_ram_address_native&&ea==trace_ram_address_native&&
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
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;uint32_t cop_rd=rt;uint32_t opcode=(word>>26)&63u;uint32_t cop_rs=(word>>21)&31u;if(opcode==0x30u){uint32_t value=ea<0x00200000u?ram[ea>>2u]:0u;cop0[cop_rd]=value;}else if(opcode==0x33u)cop3_data[cop_rd]=ea<0x00200000u?ram[ea>>2u]:0u;else if(opcode==0x32u)gte_data[cop_rd]=ea<0x00200000u?ram[ea>>2u]:0u;else if(opcode==0x10u&&(cop_rs!=0u&&cop_rs!=2u&&cop_rs!=4u&&cop_rs!=6u&&cop_rs!=16u)){write_windows_trace(\"unsupported_cop0_word=\",word);ExitProcess(16u);}else if(ea>=0x1F800000u&&ea<0x1F800400u){}else{write_windows_trace(\"cop_load_address=\",ea);ExitProcess(17u);}}\n";
    source << "return;\n";
    source << "case 21:\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;uint32_t cop_rd=rt;uint32_t opcode=(word>>26)&63u;if(opcode==0x38u)ram[ea>>2u]=cop0[cop_rd];else if(opcode==0x39u){}else if(opcode==0x3Au)ram[ea>>2u]=gte_data[cop_rd];else if(opcode==0x3Bu)ram[ea>>2u]=cop3_data[cop_rd];else if(ea<0x00200000u)ram[ea>>2u]=gte_data[cop_rd];else if(ea>=0x1F800000u&&ea<0x1F800400u)scratchpad[(ea&0x3FFu)>>2u]=gte_data[cop_rd];else{write_windows_trace(\"cop_store_address=\",ea);ExitProcess(17u);}}\n";
    source << "return;\n";
    source << "case 22:\n";
    source << "if(special==12u){if(regs[4]==0u){if(native_present_frame()!=0)ExitProcess(18u);ExitProcess(0u);}else if(regs[4]==1u){regs[2]=(cop0[12]&0x401u)==0x401u;cop0[12]&=~0x401u;}else if(regs[4]==2u){cop0[12]|=0x401u;}else{write_windows_trace(\"unsupported_syscall=\",regs[4]);ExitProcess(17u);}pending_target=address+4u;}\n";
    source << "if(special==13u){write_windows_trace(\"break_address=\",address);pending_target=address+8u;delay_remaining=2u;}\n";
    source << "return;\n";
    source << "default:write_windows_trace(\"unsupported_instruction_pc=\",address);write_windows_trace(\"unsupported_instruction_word=\",word);ExitProcess(16u);\n";
    source << "}\n}\n";
    source << "extern \"C\" void execute_windows_delay_slot(uint32_t address){\n";
    const auto emit_instruction = [](std::ostream& out, const MipsInstructionIr& op) {
        out << "native_execute_ir(" << static_cast<unsigned>(op.kind) << ",0x"
            << std::hex << op.address << "u,0x" << op.word << std::dec << "u,"
            << op.rs << "u," << op.rt << "u," << op.rd << "u," << op.shamt
            << "u," << op.immediate << "u,0x" << std::hex << op.target << std::dec
            << "u," << op.size << "u," << op.special << "u);\nregs[0]=0u;\n";
    };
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
        if (jump.kind != MipsInstructionKind::Jr &&
            jump.kind != MipsInstructionKind::Jalr &&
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
        emit_instruction(source, slot);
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
        for (std::uint32_t offset = 0u;
             offset + 4u <= overlay.data.size();
             offset += 4u) {
            emit_delay_slot_switch(
                overlay.load_address + offset,
                read_psx32(overlay.data, offset));
        }
    }
    source << "default:write_windows_trace(\"unsupported_delay_slot=\",address);ExitProcess(16u);}}\n";
    for (std::size_t chunk_index = 0; chunk_index < plan.leader_chunks.size(); ++chunk_index) {
        source << "extern \"C\" bool native_chunk_" << chunk_index << "(void);\n";
    }
    source << "#ifdef _WIN32\n";
#ifdef _WIN32
    source << "extern \"C\" int anyps1_host_loop_init(const char*);\n";
    source << "extern \"C\" void anyps1_host_loop_set_external_framebuffer(int);\n";
    source << "extern \"C\" int anyps1_host_loop_poll(void);\n";
    source << "extern \"C\" uint32_t anyps1_host_loop_controller_state(void);\n";
    source << "extern \"C\" int anyps1_host_loop_present(const uint32_t*,uint32_t,uint32_t);\n";
    source << "extern \"C\" int anyps1_host_loop_tick(uint32_t);\n";
    source << "extern \"C\" int anyps1_host_loop_audio_queue(const int16_t*,size_t);\n";
    source << "static uint32_t host_fast_headless_native;\n";
#else
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_Init(unsigned int);\n";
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
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_ResumeAudioStreamDevice(void*);\n";
    source << "extern \"C\" __declspec(dllimport) void __stdcall SDL_Delay(uint32_t);\n";
    source << "extern \"C\" __declspec(dllimport) const char* __stdcall SDL_GetError(void);\n";
    source << "extern \"C\" __declspec(dllimport) uint64_t __stdcall SDL_GetTicks(void);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_SetWindowTitle(void*,const char*);\n";
    source << "static void* host_window_native;\n";
    source << "static void* host_renderer_native;\n";
    source << "static void* host_texture_native;\n";
    source << "static void* host_audio_native;\n";
    source << "static uint32_t host_headless_native;\n";
    source << "static uint32_t host_fast_headless_native;\n";
    source << "static const char* host_title_native;\n";
    source << "static uint64_t host_fps_start_native;\n";
    source << "static uint32_t host_fps_frames_native;\n";
    source << "static void write_windows_sdl_error(const char* prefix){const char* error=SDL_GetError();char text[512];uint32_t position=0;while(prefix[position]){text[position]=prefix[position];++position;}text[position++]=':';text[position++]=' ';uint32_t error_position=0;while(error&&error[error_position]&&position<sizeof(text)-2u)text[position++]=error[error_position++];text[position++]='\\n';void* handle=GetStdHandle(0xfffffff5u);uint32_t written=0;WriteFile(handle,text,position,&written,0);}\n";
    source << "extern \"C\" int anyps1_host_loop_init(const char* title){\n";
    source << "host_title_native=title;\n";
    source << "char force_audio[2];force_cd_audio_native=GetEnvironmentVariableA(\"ANYPS1_FORCE_CD_AUDIO\",force_audio,sizeof(force_audio))!=0;\n";
    source << "char trace_jumps[2];trace_jumps_native=GetEnvironmentVariableA(\"ANYPS1_TRACE_JUMPS\",trace_jumps,sizeof(trace_jumps))!=0;\n";
    source << "char trace_cd[2];trace_cd_native=GetEnvironmentVariableA(\"ANYPS1_TRACE_CD\",trace_cd,sizeof(trace_cd))!=0;\n";
    source << "char trace_gpu[2];trace_gpu_native=GetEnvironmentVariableA(\"ANYPS1_TRACE_GPU\",trace_gpu,sizeof(trace_gpu))!=0;\n";
    source << "char trace_bios_events[2];trace_bios_events_native=GetEnvironmentVariableA(\"ANYPS1_TRACE_BIOS_EVENTS\",trace_bios_events,sizeof(trace_bios_events))!=0;\n";
    source << "char test_headless[2];const uint32_t headless=GetEnvironmentVariableA(\"ANYPS1_TEST_HEADLESS\",test_headless,sizeof(test_headless))!=0;\n";
    source << "host_headless_native=headless;\n";
    source << "char fast_headless[2];host_fast_headless_native=headless&&GetEnvironmentVariableA(\"ANYPS1_FAST_HEADLESS\",fast_headless,sizeof(fast_headless))!=0;\n";
    source << "if(SDL_Init(0x20u|0x10u|0x4000u)==0){write_windows_sdl_error(\"SDL_Init failed\");return 18;}\n";
    source << "if(!headless&&!SDL_SetHint(\"SDL_RENDER_DRIVER\",\"vulkan\")){write_windows_trace(\"SDL_SetHint failed=\",1);return 18;}\n";
    source << "host_window_native=SDL_CreateWindow(title,960,720,headless?0ull:0x10000020ull);if(!host_window_native){write_windows_sdl_error(\"SDL_CreateWindow failed\");return 18;}\n";
    source << "host_renderer_native=SDL_CreateRenderer(host_window_native,0);if(!host_renderer_native){write_windows_sdl_error(\"SDL_CreateRenderer failed\");return 18;}\n";
    source << "const char* renderer_name=SDL_GetRendererName(host_renderer_native);if(!headless&&(!renderer_name||renderer_name[0]!='v'||renderer_name[1]!='u'||renderer_name[2]!='l'||renderer_name[3]!='k'||renderer_name[4]!='a'||renderer_name[5]!='n'||renderer_name[6]!=0)){write_windows_sdl_error(\"SDL non-Vulkan renderer\");write_windows_trace(\"SDL non-Vulkan renderer=\",1);return 18;}\n";
    source << "host_texture_native=host_renderer_native?SDL_CreateTexture(host_renderer_native,0x16762004u,1,1024,512):0;if(host_texture_native==0){write_windows_sdl_error(\"SDL_CreateTexture failed\");return 18;}\n";
    source << "uint32_t audio_spec[3];audio_spec[0]=0x8010u;audio_spec[1]=2u;audio_spec[2]=44100u;host_audio_native=SDL_OpenAudioDeviceStream(0xFFFFFFFFu,audio_spec,0,0);if(host_audio_native){SDL_ResumeAudioStreamDevice(host_audio_native);}else{write_windows_sdl_error(\"SDL_OpenAudioDeviceStream failed\");}\n";
    source << "return 0;}\n";
    source << "static uint32_t host_closed_native;\n";
    source << "extern \"C\" int anyps1_host_loop_poll(void){uint32_t event[32];while(SDL_PollEvent(event)){if(event[0]==0x100u)host_closed_native=1u;}return host_closed_native?1:0;}\n";
    source << "extern \"C\" int anyps1_host_loop_tick(uint32_t){if(!host_headless_native)SDL_Delay(16u);return 0;}\n";
    source << "static int anyps1_host_fps_update(void){uint64_t now=SDL_GetTicks();if(host_fps_start_native==0u)host_fps_start_native=now;++host_fps_frames_native;if(now-host_fps_start_native<1000u)return 0;uint64_t fps=(uint64_t)host_fps_frames_native*1000u/(now-host_fps_start_native);host_fps_start_native=now;host_fps_frames_native=0u;char text[96];uint32_t position=0;while(host_title_native[position]&&position<64u){text[position]=host_title_native[position];++position;}text[position++]=' ';text[position++]='(';char digits[24];uint32_t count=0;do{digits[count++]=(char)('0'+fps%10u);fps/=10u;}while(fps!=0u&&count<sizeof(digits));while(count>0u)text[position++]=digits[--count];text[position++]=' ';text[position++]='F';text[position++]='P';text[position++]='S';text[position++]=')';text[position]=0;if(SDL_SetWindowTitle(host_window_native,text)==0){write_windows_sdl_error(\"SDL_SetWindowTitle failed\");return 18;}return 0;}\n";
    source << "extern \"C\" int anyps1_host_loop_present(const uint32_t* pixels,uint32_t width,uint32_t height){if(host_renderer_native==0||host_texture_native==0){write_windows_sdl_error(\"SDL host presentation state invalid\");return 18;}uint32_t display_width=gpu_display_width_native?gpu_display_width_native:320u;uint32_t display_height=gpu_display_height_native?gpu_display_height_native:240u;for(uint32_t y=0;y<height&&y<512u;++y){uint32_t source_y=(gpu_display_y_native+(y*display_height/height))&511u;for(uint32_t x=0;x<width&&x<1024u;++x){uint32_t source_x=(gpu_display_x_native+(x*display_width/width))&1023u;uint16_t texel=gpu_vram_native[source_y*1024u+source_x];uint32_t red=((texel&31u)*255u+15u)/31u;uint32_t green=(((texel>>5u)&31u)*255u+15u)/31u;uint32_t blue=(((texel>>10u)&31u)*255u+15u)/31u;gpu_frame_native[y*width+x]=0xFF000000u|(blue<<16u)|(green<<8u)|red;}for(uint32_t i=height;i<512u;++i)(void)i;}if(SDL_UpdateTexture(host_texture_native,0,gpu_frame_native,(int)(width*4u))==0){write_windows_sdl_error(\"SDL_UpdateTexture failed\");return 18;}if(SDL_RenderClear(host_renderer_native)==0){write_windows_sdl_error(\"SDL_RenderClear failed\");return 18;}if(SDL_RenderTexture(host_renderer_native,host_texture_native,0,0)==0){write_windows_sdl_error(\"SDL_RenderTexture failed\");return 18;}if(SDL_RenderPresent(host_renderer_native)==0){write_windows_sdl_error(\"SDL_RenderPresent failed\");return 18;} (void)pixels;(void)height;return anyps1_host_fps_update();}\n";
#endif
    source << "static int native_present_frame(void){const uint32_t output_width=headless_native?1024u:640u;const uint32_t output_height=headless_native?512u:480u;gpu_renderer.vram=gpu_vram_native;gpu_renderer.render_scanout(gpu_vram_native,gpu_frame_native,output_width,output_height);if(anyps1_host_loop_present(gpu_frame_native,output_width,output_height)!=0)return 18;write_windows_trace(\"runtime_gpu=\",gpu_counter_native);write_windows_trace(\"runtime_gpu_vram=\",gpu_vram_write_count_native);write_windows_trace(\"runtime_gpu_dma_block_words=\",gpu_dma_block_words_native);write_windows_trace(\"runtime_gpu_dma_linked_nodes=\",gpu_dma_linked_nodes_native);write_windows_trace(\"runtime_gpu_polygons=\",gpu_renderer.gp0_polygon_count);write_windows_trace(\"runtime_gpu_rectangles=\",gpu_renderer.gp0_rectangle_count);write_windows_trace(\"runtime_gpu_transfers=\",gpu_renderer.gp0_transfer_count);write_windows_trace(\"runtime_gp1_commands=\",gpu_renderer.gp1_command_count);write_windows_trace(\"runtime_frame=\",++native_frame_counter);uint32_t checksum=(uint32_t)1469598103934665603ull;for(uint32_t index=0;index<output_width*output_height;++index){uint32_t pixel=gpu_frame_native[index];checksum=(checksum^pixel)*(uint32_t)1099511628211ull;}write_windows_trace(\"runtime_viewport_checksum=\",checksum);if(native_frame_counter>1u&&checksum!=native_previous_checksum)++native_changed_frames;native_previous_checksum=checksum;write_windows_trace(\"runtime_changed_frames=\",native_changed_frames);return 0;}\n";
    source << "#endif\n";
    source << "int main(void) {\n";
    source << "#ifdef _WIN32\n";
    source << "void* handle = GetStdHandle(0xfffffff5u);\n";
    source << "uint32_t written = 0;\n";
    source << "WriteFile(handle, diagnostics, sizeof(diagnostics) - 1, &written, 0);\n";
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
#ifdef _WIN32
    source << "anyps1_host_loop_set_external_framebuffer(1);\n";
#endif
    source << "if(anyps1_host_loop_init(\"AnyPS1\")!=0)ExitProcess(18u);\n";
    source << "char force_audio_env[2];force_cd_audio_native=GetEnvironmentVariableA(\"ANYPS1_FORCE_CD_AUDIO\",force_audio_env,sizeof(force_audio_env))!=0;\n";
    source << "char trace_jumps_env[2];trace_jumps_native=GetEnvironmentVariableA(\"ANYPS1_TRACE_JUMPS\",trace_jumps_env,sizeof(trace_jumps_env))!=0;\n";
    source << "char trace_cd_env[2];trace_cd_native=GetEnvironmentVariableA(\"ANYPS1_TRACE_CD\",trace_cd_env,sizeof(trace_cd_env))!=0;\n";
    source << "char trace_gpu_env[2];trace_gpu_native=GetEnvironmentVariableA(\"ANYPS1_TRACE_GPU\",trace_gpu_env,sizeof(trace_gpu_env))!=0;\n";
    source << "char trace_irq_env[2];trace_irq_native=GetEnvironmentVariableA(\"ANYPS1_TRACE_IRQ\",trace_irq_env,sizeof(trace_irq_env))!=0;\n";
    source << "char trace_spu_env[2];trace_spu_native=GetEnvironmentVariableA(\"ANYPS1_TRACE_SPU\",trace_spu_env,sizeof(trace_spu_env))!=0;\n";
    source << "char trace_input_env[2];trace_input_native=GetEnvironmentVariableA(\"ANYPS1_TRACE_INPUT\",trace_input_env,sizeof(trace_input_env))!=0;\n";
    source << "char headless_env[2];char fast_headless_env[2];headless_native=GetEnvironmentVariableA(\"ANYPS1_TEST_HEADLESS\",headless_env,sizeof(headless_env))!=0;host_fast_headless_native=headless_native&&GetEnvironmentVariableA(\"ANYPS1_FAST_HEADLESS\",fast_headless_env,sizeof(fast_headless_env))!=0;\n";
    source << "cd_port.enable=anyps1::CdStatusPort::executable_entry_enable;\n";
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
    source << "if(((steps+1u)&((host_fast_headless_native||!headless_native)?0x7ffffu:1023u))==0u){\n";
    source << "if(trace_ram_address_native)write_windows_trace(\"runtime_ram_sample_value=\",ram[(trace_ram_address_native&0x1ffffcu)>>2]);\n";
    source << "runtime_vram_nonzero_native=0u;runtime_vram_checksum_native=2166136261u;for(uint32_t vram_index=0u;vram_index<524288u;++vram_index){uint16_t texel=gpu_vram_native[vram_index];if(texel!=0u){++runtime_vram_nonzero_native;runtime_vram_checksum_native^=(uint32_t)texel;runtime_vram_checksum_native*=16777619u;}}\n";
    source << "if(trace_gpu_native){uint32_t bounds_min_x=1024u,bounds_min_y=512u,bounds_max_x=0u,bounds_max_y=0u,display_nonzero=0u,quadrants[8]={};for(uint32_t bounds_y=0;bounds_y<512u;++bounds_y)for(uint32_t bounds_x=0;bounds_x<1024u;++bounds_x)if(gpu_vram_native[bounds_y*1024u+bounds_x]){if(bounds_x<bounds_min_x)bounds_min_x=bounds_x;if(bounds_x>bounds_max_x)bounds_max_x=bounds_x;if(bounds_y<bounds_min_y)bounds_min_y=bounds_y;if(bounds_y>bounds_max_y)bounds_max_y=bounds_y;++quadrants[(bounds_y>>8)*4u+(bounds_x>>8)];if(bounds_x>=gpu_display_x_native&&bounds_x<(gpu_display_x_native+gpu_display_width_native)&&bounds_y>=gpu_display_y_native&&bounds_y<(gpu_display_y_native+gpu_display_height_native))++display_nonzero;}write_windows_trace(\"runtime_vram_bounds=\",(bounds_min_y<<20u)|(bounds_max_y<<10u)|bounds_min_x);write_windows_trace(\"runtime_vram_bounds_xmax=\",bounds_max_x);write_windows_trace(\"runtime_display_nonzero=\",display_nonzero);for(uint32_t quadrant=0;quadrant<8u;++quadrant)write_windows_trace(\"runtime_vram_quadrant=\",(quadrant<<24u)|quadrants[quadrant]);}\n";
    source << "write_windows_trace(\"runtime_pc=\",pc);write_windows_trace(\"runtime_next_pc=\",next_pc);write_windows_trace(\"runtime_stack_depth=\",native_call_depth);write_windows_trace(\"runtime_steps=\",(uint32_t)(steps+1));write_windows_trace(\"runtime_dma=\",dma_counter_native);write_windows_trace(\"runtime_dma_source=\",dma_source_native);write_windows_trace(\"runtime_dma_bcr=\",dma_bcr_native);write_windows_trace(\"runtime_dma_chcr=\",dma_chcr_native);write_windows_trace(\"runtime_dma_count=\",dma_count_native);write_windows_trace(\"runtime_gpu=\",gpu_counter_native);write_windows_trace(\"runtime_gpu_vram=\",gpu_vram_write_count_native);write_windows_trace(\"runtime_vram_nonzero=\",runtime_vram_nonzero_native);write_windows_trace(\"runtime_vram_checksum=\",runtime_vram_checksum_native);write_windows_trace(\"runtime_display=\",(gpu_display_y_native<<16u)|gpu_display_x_native);write_windows_trace(\"runtime_display_size=\",(gpu_display_height_native<<16u)|gpu_display_width_native);write_windows_trace(\"runtime_cd=\",cd_counter_native);write_windows_trace(\"runtime_spu=\",spu_counter_native);\n";
    source << "mmio_state[(0x1100u-0x1000u)>>2u]+=((host_fast_headless_native||!headless_native)?525312u:1024u);\n";
    source << "cd_port.advance(mmio_state[0x70u>>2]);\n";
    source << "if(cd_port.advance_read(mmio_state[0x70u>>2],read_cd_sector))ExitProcess(17u);\n";
    source << "if(cd_last_audio_track_native&&cd_port.staged_size)cd_port.staged_size=2340u;\n";
    source << "uint32_t audio_frames_native=queue_native_cd_audio();";
#ifdef _WIN32
    source << "if(audio_frames_native&&anyps1_host_loop_audio_queue(runtime_audio_interleaved_native,audio_frames_native*2u)!=0)ExitProcess(18u);\n";
#else
    source << "if(audio_frames_native&&host_audio_native&&SDL_PutAudioStreamData(host_audio_native,runtime_audio_interleaved_native,(int)(audio_frames_native*4u))==0)ExitProcess(18u);\n";
#endif
    source << "uint32_t voice_frames_native=mix_native_spu_audio();";
#ifdef _WIN32
    source << "if(voice_frames_native&&anyps1_host_loop_audio_queue(runtime_audio_interleaved_native,voice_frames_native*2u)!=0)ExitProcess(18u);\n";
#else
    source << "if(voice_frames_native&&host_audio_native&&SDL_PutAudioStreamData(host_audio_native,runtime_audio_interleaved_native,(int)(voice_frames_native*4u))==0)ExitProcess(18u);\n";
#endif
    source << "write_windows_trace(\"runtime_audio_frames=\",(uint32_t)runtime_audio_frames_native);write_windows_trace(\"runtime_audio_peak=\",runtime_audio_peak_native);write_windows_trace(\"runtime_audio_checksum=\",(uint32_t)runtime_audio_checksum_native);write_windows_trace(\"runtime_spu_key_on=\",spu_key_on_events_native);write_windows_trace(\"runtime_spu_key_off=\",spu_key_off_events_native);write_windows_trace(\"runtime_spu_dma_words=\",spu_dma_words_native);write_windows_trace(\"runtime_spu_direct_words=\",spu_direct_words_native);\n";
    source << "write_windows_trace(\"runtime_cd_command=\",cd_port.last_command);write_windows_trace(\"runtime_cd_flags=\",cd_port.flags);write_windows_trace(\"runtime_cd_enable=\",cd_port.enable);write_windows_trace(\"runtime_irq_status=\",mmio_state[0x70u>>2]);write_windows_trace(\"runtime_irq_mask=\",mmio_state[0x74u>>2]);\n";
    source << "write_windows_trace(\"runtime_cd_next_lba=\",cd_port.next_lba);write_windows_trace(\"runtime_cd_sector_size=\",cd_port.sector_size);write_windows_trace(\"runtime_cd_staged_size=\",cd_port.staged_size);write_windows_trace(\"runtime_dma3_address=\",dma_channel_source_native[3]);\n";
    source << "mmio_state[(0x1070u-0x1000u)>>2u]|=1u;\n";
    source << "write_windows_trace(\"runtime_irq_entries=\",irq_count);\n";
    source << "if(anyps1_host_loop_tick(host_fast_headless_native?524288u:1024u)!=0)ExitProcess(18u);\n";
    source << "if(native_present_frame()!=0)ExitProcess(18u);\n";
    source << "if(!headless_native&&anyps1_host_loop_poll()!=0)ExitProcess(0u);\n";
    source << "}\n";
    source << "#endif\n";
    source << "if(delay_remaining==1u){pc=pending_target;delay_remaining=0u;}\n";
    source << "else if(delay_remaining==2u){pc=next_pc;delay_remaining=1u;}\n";
    source << "bool dispatched=false;\n";
    source << "dispatch_pending_irq();\n";
    for (std::size_t chunk_index = 0; chunk_index < plan.leader_chunks.size(); ++chunk_index) {
        source << "if(!dispatched && native_chunk_" << chunk_index << "())dispatched=true;\n";
    }
    source << "if(!dispatched){if(native_present_frame()!=0)ExitProcess(18u);write_windows_trace(\"undispatched_pc=\",pc);write_windows_trace(\"undispatched_next_pc=\",next_pc);write_windows_trace(\"undispatched_pending_target=\",pending_target);write_windows_trace(\"undispatched_delay_remaining=\",delay_remaining);write_windows_trace(\"undispatched_ra=\",regs[31]);ExitProcess(17u);}\n";
    source << "pc=next_pc;\n";
    source << "}\n";
    source << "write_windows_trace(\"step_limit_pc=\",pc);\n";
    source << "ExitProcess(17u);\n";
    source << "return 17;\n";
    source << "}\n";

    std::vector<std::string> chunks;

    const std::uint32_t exit_status =
        unsupported_count != 0 ? 16 :
        plan.supported_count != 0 ? 17 : 17;

    lowering_ir.entry_symbol = "main";
    lowering_ir.chunks.push_back(source.str());
    for (std::size_t chunk_index = 0;
         chunk_index < plan.leader_chunks.size();
         ++chunk_index) {
        std::ostringstream chunk;
        chunk << "#include <stddef.h>\n";
        chunk << "#include <stdint.h>\n";
        chunk << "#ifdef _WIN32\n";
        chunk << "extern \"C\" __declspec(dllimport) void __stdcall ExitProcess(unsigned int);\n";
        chunk << "#endif\n";
        chunk << "extern uint32_t regs[32];\n";
        chunk << "extern uint32_t ram[524288];\n";
        chunk << "extern uint32_t scratchpad[256];\n";
        chunk << "extern uint32_t hi_value;\n";
        chunk << "extern uint32_t lo_value;\n";
        chunk << "extern uint32_t pc;\n";
        chunk << "extern uint32_t next_pc;\n";
        chunk << "extern uint32_t pending_target;\n";
        chunk << "extern uint32_t delay_remaining;\n";
        chunk << "extern uint32_t trace_source_pc;\n";
        chunk << "extern uint32_t trace_target_register;\n";
        chunk << "extern uint32_t trace_target_value;\n";
        chunk << "extern uint32_t trace_stack_depth;\n";
        chunk << "extern \"C\" void write_windows_trace(const char*,uint32_t);\n";
        chunk << "extern \"C\" void native_execute_ir(uint32_t kind,uint32_t address,uint32_t word,uint32_t rs,uint32_t rt,uint32_t rd,uint32_t shamt,uint32_t immediate,uint32_t target,uint32_t size_value,uint32_t special);\n";
        chunk << "extern \"C\" bool native_chunk_" << chunk_index << "(void){\n";
        chunk << "switch(pc){\n";
        std::set<std::uint32_t> emitted_addresses;
        for (std::uint32_t address : plan.leader_chunks[chunk_index]) {
            chunk << "case 0x" << std::hex << std::setfill('0')
                  << std::setw(8) << address << std::dec << "u:\n";
            std::uint32_t block_end = 0xFFFFFFFFu;
            const auto next_leader = plan.leaders.upper_bound(address);
            if (next_leader != plan.leaders.end()) {
                block_end = *next_leader;
            }
            std::uint32_t increment_word = 0u;
            std::uint32_t compare_word = 0u;
            std::uint32_t branch_word = 0u;
            if (read_mips_planned_word(
                    plan, data, address, increment_word) &&
                read_mips_planned_word(
                    plan, data, address + 4u, compare_word) &&
                read_mips_planned_word(
                    plan, data, address + 8u, branch_word)) {
                const std::uint32_t increment_opcode = increment_word >> 26;
                const std::uint32_t increment_rt = (increment_word >> 16) & 31u;
                const std::uint32_t increment_rs = (increment_word >> 21) & 31u;
                const std::uint32_t increment_immediate =
                    increment_word & 0xFFFFu;
                const std::uint32_t compare_opcode = compare_word >> 26;
                const std::uint32_t compare_rd = (compare_word >> 11) & 31u;
                const std::uint32_t compare_rt = (compare_word >> 16) & 31u;
                const std::uint32_t branch_opcode = branch_word >> 26;
                const std::uint32_t branch_rs = (branch_word >> 21) & 31u;
                const std::uint32_t branch_rt = (branch_word >> 16) & 31u;
                if (increment_opcode == 0x09u &&
                    increment_rt == increment_rs &&
                    increment_immediate == 4u &&
                    compare_opcode == 0u &&
                    compare_word == 0x0043082Bu &&
                    branch_opcode == 0x05u &&
                    branch_rs == compare_rd &&
                    branch_rt == 0u) {
                    chunk << "{uint32_t ea=regs[" << increment_rs
                          << "]&0x1FFFFFFFu;uint32_t end=regs["
                          << compare_rt << "]&0x1FFFFFFFu;"
                          << "while(ea<end&&ea<0x00200000u){ea+=4u;}"
                          << "regs[" << increment_rs << "]=(regs["
                          << increment_rs << "]&0xF0000000u)|end;"
                          << "regs[" << compare_rd << "] = 0u;"
                          << "next_pc=0x" << std::hex
                          << (address + 16u) << std::dec << "u;"
                          << "return true;}\n";
                    continue;
                }
            }
            for (std::uint32_t block_address = address;
                 block_address < block_end;
                 block_address += 4u) {
                if (!emitted_addresses.insert(block_address).second) continue;
                std::uint32_t word = 0u;
                if (!read_mips_planned_word(
                        plan, data, block_address, word)) {
                    break;
                }
                const MipsInstructionIr* planned_instruction =
                    find_native_instruction(lowering_ir, block_address);
                const MipsInstructionIr instruction_ir =
                    planned_instruction == nullptr
                        ? build_mips_instruction_ir(block_address, word)
                        : *planned_instruction;
                if (block_address != address) {
                    chunk << "case 0x" << std::hex << std::setfill('0')
                          << std::setw(8) << block_address << std::dec
                          << "u:\n";
                }
                std::uint32_t prior_compare_word = 0u;
                std::uint32_t prior_branch_word = 0u;
                if (read_mips_planned_word(
                        plan, data, block_address - 8u, prior_compare_word) &&
                    read_mips_planned_word(
                        plan, data, block_address - 4u, prior_branch_word)) {
                    const std::uint32_t compare_opcode =
                        prior_compare_word >> 26;
                    const std::uint32_t compare_rd =
                        (prior_compare_word >> 11) & 31u;
                    const std::uint32_t branch_opcode =
                        prior_branch_word >> 26;
                    const std::uint32_t branch_rs =
                        (prior_branch_word >> 21) & 31u;
                    const std::uint32_t branch_rt =
                        (prior_branch_word >> 16) & 31u;
                    const std::uint32_t branch_imm =
                        prior_branch_word & 0xFFFFu;
                    if (word == 0u &&
                        compare_opcode == 0u &&
                        prior_compare_word == 0x0043082Bu &&
                        branch_opcode == 0x05u &&
                        branch_rs == compare_rd &&
                        branch_rt == 0u) {
                        const std::int32_t signed_imm =
                            static_cast<std::int32_t>(
                                static_cast<std::int16_t>(branch_imm));
                        const std::uint32_t target =
                            static_cast<std::uint32_t>(
                                static_cast<std::int64_t>(
                                    block_address - 4u) + 4 +
                                static_cast<std::int64_t>(signed_imm) * 4);
                        chunk << "{if(regs[" << compare_rd
                              << "]!=0u)next_pc=0x" << std::hex
                              << target << std::dec << "u;"
                              << "else next_pc=0x" << std::hex
                              << (block_address + 4u) << std::dec
                              << "u;return true;}\n";
                        continue;
                    }
                }
                if (!instruction_ir.supported) {
                    chunk << "write_windows_trace("
                          << "\"unsupported_chunk_pc=\",0x"
                          << std::hex << block_address << std::dec
                          << "u);write_windows_trace("
                          << "\"unsupported_chunk_word=\",0x"
                          << std::hex << word << std::dec
                          << "u);write_windows_trace("
                          << "\"unsupported_chunk_source_pc=\",trace_source_pc);"
                          << "write_windows_trace("
                          << "\"unsupported_chunk_target_register=\","
                          << "trace_target_register);"
                          << "write_windows_trace("
                          << "\"unsupported_chunk_target_value=\","
                          << "trace_target_value);"
                          << "write_windows_trace("
                          << "\"unsupported_chunk_stack_depth=\","
                          << "trace_stack_depth);"
                          << "ExitProcess(16u);return true;\n";
                    break;
                }
                chunk << "next_pc=0x" << std::hex << block_address
                      << std::dec << "u+4u;\n";
                emit_instruction(chunk, instruction_ir);
                chunk << "if(delay_remaining==1u)return true;\n";
                const std::uint32_t instruction_kind =
                    static_cast<std::uint32_t>(instruction_ir.kind);
                if (instruction_kind >= 14u &&
                    instruction_kind <= 17u) {
                    chunk << "break;\n";
                } else if (instruction_kind == 22u) {
                    chunk << "break;\n";
                }
            }
            chunk << "return true;\n";
        }
        chunk << "default:return false;\n";
        chunk << "}\n";
        chunk << "return true;\n}\n";
        lowering_ir.chunks.push_back(chunk.str());
    }
    lowering_ir.diagnostics = diagnostics.str();
    lowering_ir.exit_status = exit_status;
    write_pe_ir(options, lowering_ir);
}

}
