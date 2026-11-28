#include "MipsWindowsLowerer.h"
#include "MipsLowerer.h"
#include "executable/PeWriter.h"
#include "format/PsExe.h"
#include "lowering/MipsLoweringSupport.h"
#include "lowering/NativeLoweringIr.h"
#include "lowering/UnsupportedInstructions.h"
#include "relinker/Relinker.h"
#include "diagnostics/DiagnosticReport.h"

#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace anyps1 {

void MipsWindowsLowerer::lower(
    const RelinkOptions& options,
    const std::vector<unsigned char>& data)
{
    const MipsExecutablePlan plan = build_mips_executable_plan(options, data);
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
    };
    diagnostics << "\n" << format_diagnostic_report(report, mode);
    std::ostringstream source;
    source << "#include <stddef.h>\n";
    source << "#include <stdint.h>\n";
    source << "#ifdef _WIN32\n";
    source << "extern \"C\" __declspec(dllimport) void* __stdcall GetStdHandle(unsigned long);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall WriteFile(void*, const void*, unsigned long, unsigned long*, void*);\n";
    source << "extern \"C\" __declspec(dllimport) void __stdcall ExitProcess(unsigned int);\n";
    source << "#endif\n";
    source << "extern \"C\" void* memcpy(void* destination, const void* source, size_t size) {\n";
    source << "unsigned char* dst=(unsigned char*)destination;\n";
    source << "const unsigned char* src=(const unsigned char*)source;\n";
    source << "for(size_t i=0;i<size;++i) dst[i]=src[i];\n";
    source << "return destination;\n}\n";
    source << "extern \"C\" void* memset(void* destination, int value, size_t size) {\n";
    source << "unsigned char* dst=(unsigned char*)destination;\n";
    source << "for(size_t i=0;i<size;++i) dst[i]=(unsigned char)value;\n";
    source << "return destination;\n}\n";
    source << "static const char diagnostics[] = {";
    for (unsigned char byte : diagnostics.str()) {
        source << static_cast<unsigned int>(byte) << ",";
    }
    source << "0};\n";
    source << "uint32_t regs[32];\n";
    source << "uint32_t native_saved_ea[8];\n";
    source << "uint32_t native_saved_value[8];\n";
    source << "uint32_t native_saved_active[8];\n";
    source << "uint32_t gte_data[32];\n";
    source << "uint32_t gte_ctrl[32];\n";
    source << "uint32_t cop0[32];\n";
    source << "uint32_t cop3_data[32];\n";
    source << "uint32_t ram[524288];\n";
    source << "uint32_t scratchpad[256];\n";
    source << "uint32_t hi_value;\n";
    source << "uint32_t lo_value;\n";
    source << "uint32_t native_event_status;\n";
    source << "uint32_t native_event_enabled;\n";
    source << "uint32_t mmio[2048];\n";
    source << "uint32_t timer_cycles;\n";
    source << "uint32_t frame_cycles;\n";
    source << "uint32_t interrupt_status;\n";
    source << "uint32_t interrupt_mask;\n";
    source << "uint32_t native_frame_counter;\n";
    source << "uint32_t gpu_status_native;\n";
    source << "uint32_t gpu_vram_native[524288];\n";
    source << "uint32_t gpu_frame_native[524288];\n";
    source << "uint32_t gpu_transfer_phase_native;\n";
    source << "uint32_t gpu_transfer_x_native;\n";
    source << "uint32_t gpu_transfer_y_native;\n";
    source << "uint32_t gpu_transfer_width_native;\n";
    source << "uint32_t gpu_transfer_height_native;\n";
    source << "uint32_t gpu_transfer_remaining_native;\n";
    source << "uint32_t gpu_transfer_offset_native;\n";
    source << "uint32_t spu_native[384];\n";
    source << "uint32_t spu_ram_native[131072];\n";
    source << "uint32_t spu_dma_address_native;\n";
    source << "uint32_t spu_voice_active_native[24];\n";
    source << "uint32_t spu_voice_address_native[24];\n";
    source << "uint32_t spu_voice_repeat_native[24];\n";
    source << "uint32_t spu_voice_phase_native[24];\n";
    source << "uint32_t spu_voice_pitch_native[24];\n";
    source << "int32_t spu_voice_previous_left_native[24];\n";
    source << "int32_t spu_voice_previous_right_native[24];\n";
    source << "uint32_t cd_parameters[16];\n";
    source << "uint32_t cd_responses[16];\n";
    source << "uint32_t cd_parameter_count;\n";
    source << "uint32_t cd_response_count;\n";
    source << "uint32_t cd_response_read;\n";
    source << "uint32_t cd_status_index;\n";
    source << "uint32_t cd_irq;\n";
    source << "uint32_t controller_rx[8];\n";
    source << "uint32_t controller_rx_read;\n";
    source << "uint32_t controller_rx_count;\n";
    source << "uint32_t pc;\n";
    source << "uint32_t next_pc;\n";
    source << "uint32_t pending_target;\n";
    source << "uint32_t delay_remaining;\n";
    source << "uint32_t native_call_ra[256];\n";
    source << "uint32_t native_call_sp[256];\n";
    source << "uint32_t native_call_depth;\n";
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
    source << "static uint32_t native_mmio_read(uint32_t ea){\n";
    source << "uint32_t n=ea&0x1FFFFFFFu;if(n>=0x1F801100u&&n<0x1F801130u){uint32_t base=n&~15u;uint32_t off=n-base;if(off==0u){uint32_t timer=(base-0x1F801100u)/16u;return timer_cycles+timer*0x400u;}return mmio[(n-0x1F801000u)>>2u];}if(n==0x1F801070u)return interrupt_status;if(n==0x1F801074u)return interrupt_mask;if(n==0x1F801040u){uint32_t value=controller_rx_read<controller_rx_count?controller_rx[controller_rx_read++]:0xFFu;return value;}if(n==0x1F801044u)return controller_rx_read<controller_rx_count?0x02u:0u;if(n==0x1F801810u||n==0x1F801814u)return gpu_status_native;if(n>=0x1F801800u&&n<0x1F801804u){if(n==0x1F801800u)return cd_status_index|(cd_parameter_count<16u?0x08u:0u)|(cd_response_read<cd_response_count?0x20u:0u)|0x02u;if(n==0x1F801801u&&cd_status_index==1u)return cd_response_read<cd_response_count?cd_responses[cd_response_read++]:0u;if(n==0x1F801803u)return cd_irq|0x10u;return 0u;}if(n>=0x1F801C00u&&n<0x1F801D80u)return spu_native[(n-0x1F801C00u)>>2u];if(n>=0x1F801000u&&n<0x1F802000u)return mmio[(n-0x1F801000u)>>2u];return 0u;}\n";
    source << "static void native_gpu_packet(uint32_t packet){uint32_t command=packet>>24u;if(gpu_transfer_phase_native==1u){gpu_transfer_x_native=packet&0xFFFFu;gpu_transfer_y_native=(packet>>16u)&0xFFFFu;gpu_transfer_phase_native=2u;return;}if(gpu_transfer_phase_native==2u){gpu_transfer_width_native=packet&0xFFFFu;gpu_transfer_height_native=(packet>>16u)&0xFFFFu;gpu_transfer_remaining_native=gpu_transfer_width_native*gpu_transfer_height_native;gpu_transfer_offset_native=0u;gpu_transfer_phase_native=gpu_transfer_remaining_native!=0u?3u:0u;return;}if(gpu_transfer_phase_native==3u){uint32_t count=0u;while(count<2u&&gpu_transfer_remaining_native!=0u){uint32_t texel=(packet>>(count*16u))&0xFFFFu;uint32_t offset=(gpu_transfer_width_native*gpu_transfer_height_native)-gpu_transfer_remaining_native;uint32_t row=offset/gpu_transfer_width_native;uint32_t column=offset%gpu_transfer_width_native;uint32_t index=(gpu_transfer_y_native+row)*1024u+gpu_transfer_x_native+column;if(index<524288u)gpu_vram_native[index]=(uint16_t)texel;++gpu_transfer_offset_native;--gpu_transfer_remaining_native;++count;}if(gpu_transfer_remaining_native==0u)gpu_transfer_phase_native=0u;return;}if(command==0xA0u)gpu_transfer_phase_native=1u;else if(command>=0x20u&&command<=0x7Fu)gpu_status_native|=1u<<26u;}\n";
    source << "static void native_dma_write(uint32_t n,uint32_t value){\n";
    source << "uint32_t spu_channel=(n-0x1F801080u)/16u;if(spu_channel==4u&&(n&15u)==8u&&(value&0x01000000u)!=0u){uint32_t base=0x1F801080u+spu_channel*16u;uint32_t address=mmio[(base-0x1F801000u)>>2u]&0x00FFFFFFu;uint32_t block=mmio[((base+4u)-0x1F801000u)>>2u];uint32_t words=block&0xFFFFu;if(words==0u)words=1u;uint32_t spu_offset=(spu_dma_address_native<<3u)>>2u;for(uint32_t i=0u;i<words&&address/4u+i<524288u&&spu_offset+i<131072u;++i)spu_ram_native[spu_offset+i]=ram[address/4u+i];mmio[((base+8u)-0x1F801000u)>>2u]=value&~0x01000000u;interrupt_status|=0x8u;return;}\n";
    source << "uint32_t channel=(n-0x1F801080u)/16u;if(channel>6u)return;uint32_t control=(n&15u)==8u?value:mmio[((n-0x1F801000u)>>2u)];if((n&15u)==8u&&((value&0x01000000u)==0u))return;if((n&15u)==8u&&((value&0x01000000u)!=0u)){uint32_t base=0x1F801080u+channel*16u;uint32_t address=((mmio[(base-0x1F801000u)>>2u]&0x00FFFFFFu)>>2u)&0x003FFFFFu;uint32_t sync=(value>>9u)&3u;if(sync==2u){uint32_t limit=65536u;while(limit--!=0u&&address<524288u){uint32_t header=ram[address];uint32_t next=header&0x00FFFFFFu;uint32_t size=header>>24u;if(address+1u+size>524288u)break;for(uint32_t index=0u;index<size;++index){uint32_t packet=ram[address+1u+index];native_gpu_packet(packet);}if(next==0x00FFFFFFu)break;uint32_t next_address=(next>>2u)&0x003FFFFFu;if(next_address>=524288u)break;address=next_address;}mmio[(base-0x1F801000u)>>2u]=(address<<2u);}else{uint32_t block=mmio[((base+4u)-0x1F801000u)>>2u];uint32_t words=block&0xFFFFu;if(words==0u)words=1u;uint32_t blocks=(block>>16u)&0xFFFFu;if(blocks==0u)blocks=1u;uint64_t count=(uint64_t)words*blocks;if(count<=524288u-address){for(uint32_t index=0u;index<count;++index)ram[address+index]=0u;}}mmio[((base+8u)-0x1F801000u)>>2u]=value&~0x01000000u;interrupt_status|=0x8u;}}\n";
    source << "static void native_mmio_write(uint32_t ea,uint32_t value){\n";
    source << "uint32_t n=ea&0x1FFFFFFFu;if(n==0x1F801070u)interrupt_status &= ~value;if(n==0x1F801074u)interrupt_mask=value;if(n==0x1F801040u){controller_rx_read=0u;if(value==0x81u){controller_rx_count=5u;controller_rx[0]=0xFFu;controller_rx[1]=0xFFu;controller_rx[2]=0x5Au;controller_rx[3]=0x5Du;controller_rx[4]=0u;}else{controller_rx_count=5u;controller_rx[0]=0u;controller_rx[1]=0x41u;controller_rx[2]=0x5Au;controller_rx[3]=(uint8_t)value;controller_rx[4]=(uint8_t)(value>>8u);}}\n";
    source << "if(n>=0x1F801C00u&&n<0x1F801D80u){spu_native[(n-0x1F801C00u)>>2u]=value;uint32_t voice=((n-0x1F801C00u)&0xFFFFu)/16u;if(voice<24u){uint32_t register_offset=(n-0x1F801C00u)&15u;if(register_offset==4u)spu_voice_pitch_native[voice]=value&0xFFFFu;if(register_offset==6u)spu_voice_address_native[voice]=(value&0xFFFFu)<<3u;if(register_offset==14u)spu_voice_repeat_native[voice]=(value&0xFFFFu)<<3u;}}\n";
    source << "if(n==0x1F801DA6u)spu_dma_address_native=value&0xFFFFu;if(n==0x1F801D88u){for(uint32_t voice=0u;voice<24u;++voice)if((value>>voice)&1u){spu_voice_active_native[voice]=1u;spu_voice_phase_native[voice]=0u;}}if(n==0x1F801D8Au){for(uint32_t voice=0u;voice<24u;++voice)if((value>>voice)&1u)spu_voice_active_native[voice]=0u;}\n";
    source << "if(n==0x1F801810u)native_gpu_packet(value);\n";
    source << "if(n==0x1F801814u){if((value>>24u)==0u)gpu_status_native=0x14802000u;if((value>>24u)==0x02u)interrupt_status &= ~0x1u;}if(n>=0x1F801800u&&n<0x1F801804u){if(n==0x1F801800u)cd_status_index=value&3u;else if(n==0x1F801801u){cd_response_read=0u;cd_response_count=1u;if(value==0x01u||value==0x02u||value==0x06u||value==0x08u){cd_responses[0]=0x02u;cd_irq=value==0x06u?1u:3u;}else{cd_responses[0]=0x11u;cd_irq=5u;}interrupt_status|=0x4u;}else if(n==0x1F801802u&&cd_status_index==2u&&cd_parameter_count<16u){cd_parameters[cd_parameter_count++]=value&0xFFu;}else if(n==0x1F801803u){cd_irq=0u;if((value&0x40u)!=0u)cd_parameter_count=0u;}}\n";
    source << "if(n>=0x1F801080u&&n<0x1F801100u)native_dma_write(n,value);if(n>=0x1F801000u&&n<0x1F802000u)mmio[(n-0x1F801000u)>>2u]=value;}\n";
    source << "static void write_windows_trace(const char* prefix,uint32_t value){\n";
    source << "char text[48];uint32_t position=0;while(prefix[position]){text[position]=prefix[position];++position;}text[position++]='0';text[position++]='x';for(int shift=28;shift>=0;shift-=4){uint32_t digit=(value>>shift)&15u;text[position++]=(char)(digit<10u?'0'+digit:'a'+digit-10u);}text[position++]='\\n';void* handle=GetStdHandle(0xfffffff5u);unsigned long written=0;WriteFile(handle,text,position,&written,0);}\n";
    source << "extern \"C\" void native_execute_ir(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);\n";
    source << "static bool native_execute_payload_fallback(uint32_t address){\n";
    source << "uint32_t base=0x" << std::hex << load_address << std::dec << "u;\n";
    source << "uint32_t size=0x" << std::hex << file_size << std::dec << "u;\n";
    source << "if(address<base||address>=base+size||(address&3u)!=0u)return false;\n";
    source << "next_pc=address+4u;\n";
    source << "uint32_t word=payload[(address-base)>>2u];uint32_t opcode=word>>26u;uint32_t rs=(word>>21)&31u;uint32_t rt=(word>>16)&31u;uint32_t rd=(word>>11)&31u;uint32_t shamt=(word>>6)&31u;uint32_t immediate=word&65535u;uint32_t special=word&63u;uint32_t kind=0u;uint32_t target=0u;uint32_t size_value=0u;\n";
    source << "if(word==0u||word==0x004236adu||(word>>26u)>=62u||(word>>26u)==0u&&(word&63u)==63u)kind=1u;\n";
    source << "else if(opcode==0u){if(special<=7u||special==8u||special==9u||special==12u||special==13u||special>=16u&&special<=19u||special>=24u&&special<=27u||special==32u||special==33u||special==34u||special==35u||special==36u||special==37u||special==42u||special==43u){if(special==8u)kind=16u;else if(special==9u)kind=17u;else if(special==12u||special==13u)kind=22u;else if(special==24u||special==25u)kind=6u;else if(special==26u||special==27u)kind=7u;else if(special==16u||special==17u||special==18u||special==19u)kind=8u;else if(special>=32u&&special<=35u)kind=3u;else if(special>=36u&&special<=39u)kind=4u;else if(special==42u||special==43u)kind=5u;else kind=2u;}}\n";
    source << "else if(opcode==1u||opcode>=4u&&opcode<=7u||opcode>=16u&&opcode<=17u&&false)kind=14u;\n";
    source << "else if(opcode==2u||opcode==3u)kind=15u;\n";
    source << "else if(opcode>=8u&&opcode<=15u)kind=13u;\n";
    source << "else if(opcode==16u)kind=20u;\n";
    source << "else if(opcode==17u||opcode==18u)kind=11u;\n";
    source << "else if(opcode>=32u&&opcode<=37u||opcode==38u||opcode==42u||opcode==46u)kind=18u;\n";
    source << "else if(opcode>=40u&&opcode<=43u||opcode==46u)kind=19u;\n";
    source << "else if(opcode>=48u&&opcode<=51u)kind=20u;\n";
    source << "else if(opcode>=56u&&opcode<=59u||opcode==62u)kind=21u;\n";
    source << "if(opcode==1u||opcode>=4u&&opcode<=7u||opcode==14u||opcode==15u||opcode==16u&&0u){int32_t disp=(int32_t)(int16_t)immediate;target=(uint32_t)((int64_t)address+4+(int64_t)disp*4);}\n";
    source << "else if(opcode==2u||opcode==3u)target=((address+4u)&0xF0000000u)|(word&0x03FFFFFFu)<<2u;\n";
    source << "if(kind==18u||kind==19u||kind==20u||kind==21u){if(opcode==32u||opcode==36u)size_value=1u;else if(opcode==33u||opcode==37u)size_value=2u;else size_value=4u;}\n";
    source << "if(kind==0u)return false;\n";
    source << "native_execute_ir(kind,address,word,rs,rt,rd,shamt,immediate,target,size_value,special);regs[0]=0u;return true;\n";
    source << "}\n";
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
    source << "{uint64_t value=special==24?(uint64_t)(int64_t)((int32_t)regs[rs]*(int32_t)regs[rt]):(uint64_t)regs[rs]*(uint64_t)regs[rt];lo_value=(uint32_t)value;hi_value=(uint32_t)(value>>32u);}\n";
    source << "return;\n";
    source << "case 7:\n";
    source << "if(regs[rt]!=0){if(special==26){lo_value=(uint32_t)((int32_t)regs[rs]/(int32_t)regs[rt]);hi_value=(uint32_t)((int32_t)regs[rs]%(int32_t)regs[rt]);}else{lo_value=regs[rs]/regs[rt];hi_value=regs[rs]%regs[rt];}}\n";
    source << "return;\n";
    source << "case 8:\n";
    source << "if(special==16)regs[rd]=hi_value;else if(special==17)hi_value=regs[rs];else if(special==18)regs[rd]=lo_value;else lo_value=regs[rs];\n";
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
    source << "if(rt>=16u&&rt<=23u){uint32_t saved=rt-16u;if(native_saved_active[saved]!=0u)native_saved_value[saved]=regs[rt];}\n";
    source << "return;\n";
    source << "case 14:\n";
    source << "{uint32_t take=0;if((word>>26)==4)take=regs[rs]==regs[rt];else if((word>>26)==5)take=regs[rs]!=regs[rt];else if((word>>26)==6)take=(int32_t)regs[rs]<=0;else if((word>>26)==7)take=(int32_t)regs[rs]>0;    else if((word>>26)==0x12u){uint32_t cop_rs=(word>>21)&31u;uint32_t bc_rt=(word>>16)&31u;if((cop_rs==8u||cop_rs==12u)&&bc_rt<=3u){take=((gte_data[31]&0x80000000u)!=0u)==((bc_rt&1u)!=0u);}}if(take){pending_target=target;delay_remaining=2u;}}\n";
    source << "return;\n";
    source << "case 15:\n";
    source << "if(native_call_depth<256u){native_call_ra[native_call_depth]=address+8u;native_call_sp[native_call_depth]=regs[29];++native_call_depth;}pending_target=target;if((word>>26)==3)regs[31]=address+8u;delay_remaining=2u;\n";
    source << "return;\n";
    source << "case 16:\n";
    source << "{uint32_t target=regs[rs];uint32_t vector=(target&0xFF000000u)>>24u;if(target<0x100u)vector=target;bool bios=(vector==0xA0u||vector==0xB0u||vector==0xC0u);if(rs==31u&&native_call_depth>0u){--native_call_depth;target=native_call_ra[native_call_depth];regs[29]=native_call_sp[native_call_depth];bios=false;}if(bios){write_windows_trace(\"bios_pc=\",address);write_windows_trace(\"bios_vector=\",vector);write_windows_trace(\"bios_function=\",regs[9]);if(vector==0xA0u){if(regs[9]==0x39u)regs[2]=0x80100000u;else if(regs[9]==0x06u)ExitProcess(0u);else if(regs[9]==0x03u)regs[2]=regs[6];else if(regs[9]==0x9Fu)regs[2]=0u;else if(regs[9]==0x70u)regs[2]=0u;else if(regs[9]>=0x32u&&regs[9]<=0x36u)regs[2]=0u;else regs[2]=0xffffffffu;}else if(vector==0xB0u){if(regs[9]==0x17u||regs[9]==0x18u){}else if(regs[9]==0x19u)regs[2]=1u;else if(regs[9]<=0x18u)regs[2]=1u;else if(regs[9]>=0x32u&&regs[9]<=0x35u)regs[2]=1u;else if(regs[9]==0x36u||regs[9]==0x37u)regs[2]=1u;else if(regs[9]==0x3Fu)regs[2]=0u;else if(regs[9]==0x40u||regs[9]==0x42u||regs[9]==0x43u)regs[2]=1u;else if(regs[9]==0x41u)regs[2]=timer_cycles+(regs[4]&3u)*0x400u;else if(regs[9]==0x45u)regs[2]=0xffffffffu;else if(regs[9]==0x50u||regs[9]==0x51u||regs[9]==0x53u)regs[2]=0u;else if(regs[9]==0x54u||regs[9]==0x55u)regs[2]=0xffffffffu;else if(regs[9]==0x56u)regs[2]=0x80000674u;else if(regs[9]==0x57u)regs[2]=0x80000874u;else if(regs[9]==0x70u||regs[9]==0x72u)regs[2]=0u;else if(regs[9]==0x9Fu||regs[9]==0xA1u)regs[2]=0u;else{write_windows_trace(\"unsupported_b0_function=\",regs[9]);ExitProcess(17u);}}else{if(regs[9]==0x10u||regs[9]==0x13u||regs[9]==0x39u)regs[2]=0u;else if(regs[9]==0x03u)regs[2]=0u;else if(regs[9]<=0x13u)regs[2]=1u;else{write_windows_trace(\"unsupported_c0_function=\",regs[9]);ExitProcess(17u);}}pending_target=address+8u;}else{pending_target=target;delay_remaining=2u;}return;}\n";
    source << "{uint32_t target=regs[rs];uint32_t vector=(target&0xFF000000u)>>24u;if(target<0x100u)vector=target;if(vector==0xB0u&&regs[9]==0x5Bu)regs[9]=0x3Fu;}\n";
    source << "{uint32_t target=regs[rs];uint32_t vector=(target&0xFF000000u)>>24u;if(target<0x100u)vector=target;if(vector==0xB0u&&regs[9]==0x20u)regs[9]=0x3Fu;if(vector==0xC0u&&regs[9]==0x5Bu)regs[9]=0x10u;}\n";
    source << "{uint32_t target=regs[rs];uint32_t vector=(target&0xFF000000u)>>24u;if(target<0x100u)vector=target;if(vector==0xB0u){uint32_t function=regs[9];uint32_t event=regs[4]&31u;if(function==0x07u||function==0x32u||function==0x33u||function==0x34u||function==0x35u)native_event_status|=1u<<event;if(function==0x08u||function==0x0Cu)native_event_enabled|=1u<<event;if(function==0x09u||function==0x0Du)native_event_enabled&=~(1u<<event);if(function==0x0Au||function==0x0Bu){regs[2]=(native_event_enabled&(1u<<event))&&(native_event_status&(1u<<event))?1u:0u;if(function==0x0Bu)native_event_status&=~(1u<<event);}}}\n";
    source << "return;\n";
    source << "case 17:\n";
    source << "if(native_call_depth<256u){native_call_ra[native_call_depth]=address+8u;native_call_sp[native_call_depth]=regs[29];++native_call_depth;}regs[rd]=address+8u;pending_target=regs[rs];delay_remaining=2u;\n";
    source << "return;\n";
    source << "case 18:\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;if(ea>=0x00800000u&&ea<0x00900000u){uint32_t mirrored=ea&0x1FFFFFu;if(size_value==1)regs[rt]=(uint32_t)*((uint8_t*)ram+mirrored);else if(size_value==2)regs[rt]=(uint32_t)*((uint16_t*)((uint8_t*)ram+mirrored));else regs[rt]=ram[mirrored>>2u];return;}}\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;uint32_t opcode=(word>>26)&63u;if(opcode==0x22u||opcode==0x26u){uint32_t align=ea&3u;uint32_t aligned=ea&~3u;uint32_t value=0;if(aligned<0x00200000u)value=ram[aligned>>2u];else if(aligned>=0x00200000u&&aligned<0x00800000u)value=ram[(aligned&0x1FFFFFu)>>2u];else if(aligned>=0x1F800000u&&aligned<0x1F800400u)value=scratchpad[(aligned&0x3FFu)>>2u];else{write_windows_trace(\"unaligned_load_address=\",ea);ExitProcess(17u);}if(opcode==0x22u){if(align==0u)regs[rt]=(regs[rt]&0x00FFFFFFu)|(value<<24u);else if(align==1u)regs[rt]=(regs[rt]&0x0000FFFFu)|(value<<16u);else if(align==2u)regs[rt]=(regs[rt]&0x000000FFu)|(value<<8u);else regs[rt]=value;}else{if(align==0u)regs[rt]=value;else if(align==1u)regs[rt]=(regs[rt]&0xFF000000u)|(value>>8u);else if(align==2u)regs[rt]=(regs[rt]&0xFFFF0000u)|(value>>16u);else regs[rt]=(regs[rt]&0xFFFFFF00u)|(value>>24u);}}else if(ea<0x00200000u){if(size_value==1)regs[rt]=(uint32_t)*((uint8_t*)ram+ea);else if(size_value==2)regs[rt]=(uint32_t)*((uint16_t*)((uint8_t*)ram+ea));else regs[rt]=ram[ea>>2u];}else if(ea>=0x00200000u&&ea<0x00800000u){uint32_t mirrored=ea&0x1FFFFFu;if(size_value==1)regs[rt]=(uint32_t)*((uint8_t*)ram+mirrored);else if(size_value==2)regs[rt]=(uint32_t)*((uint16_t*)((uint8_t*)ram+mirrored));else regs[rt]=ram[mirrored>>2u];}else if(ea>=0x1F800000u&&ea<0x1F800400u)regs[rt]=scratchpad[(ea&0x3FFu)>>2u];else if(ea>=0x1F801000u&&ea<0x1F802000u){if(size_value==1)regs[rt]=(uint8_t)native_mmio_read(ea);else if(size_value==2)regs[rt]=(uint16_t)native_mmio_read(ea);else regs[rt]=native_mmio_read(ea);}else{write_windows_trace(\"mmio_load_address=\",ea);ExitProcess(17u);}}\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;if(rt>=16u&&rt<=23u&&size_value==4u){uint32_t saved=rt-16u;if(native_saved_active[saved]!=0u&&native_saved_ea[saved]==ea)regs[rt]=native_saved_value[saved];}}\n";
    source << "return;\n";
    source << "case 19:\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;if(ea>=0x00800000u&&ea<0x00900000u){uint32_t mirrored=ea&0x1FFFFFu;if(size_value==1)*((uint8_t*)ram+mirrored)=(uint8_t)regs[rt];else if(size_value==2)*((uint16_t*)((uint8_t*)ram+mirrored))=(uint16_t)regs[rt];else ram[mirrored>>2u]=regs[rt];return;}}\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;if(rt>=16u&&rt<=23u&&size_value==4u){uint32_t saved=rt-16u;native_saved_active[saved]=1u;native_saved_ea[saved]=ea;native_saved_value[saved]=regs[rt];}}\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;uint32_t opcode=(word>>26)&63u;if(opcode==0x2Au||opcode==0x2Eu){uint32_t align=ea&3u;uint32_t aligned=ea&~3u;uint32_t old=0;if(aligned<0x00200000u)old=ram[aligned>>2u];else if(aligned>=0x00200000u&&aligned<0x00800000u)old=ram[(aligned&0x1FFFFFu)>>2u];else if(aligned>=0x1F800000u&&aligned<0x1F800400u)old=scratchpad[(aligned&0x3FFu)>>2u];else{write_windows_trace(\"unaligned_store_address=\",ea);ExitProcess(17u);}uint32_t value=regs[rt];uint32_t merged=old;if(opcode==0x2Au){if(align==0u)merged=(old&0xFFFFFF00u)|(value>>24u);else if(align==1u)merged=(old&0xFFFF0000u)|(value>>16u);else if(align==2u)merged=(old&0xFF000000u)|(value>>8u);else merged=value;}else{if(align==0u)merged=value;else if(align==1u)merged=(old&0x000000FFu)|(value<<8u);else if(align==2u)merged=(old&0x0000FFFFu)|(value<<16u);else merged=(old&0x00FFFFFFu)|(value<<24u);}if(aligned<0x00200000u)ram[aligned>>2u]=merged;else if(aligned>=0x00200000u&&aligned<0x00800000u)ram[(aligned&0x1FFFFFu)>>2u]=merged;else scratchpad[(aligned&0x3FFu)>>2u]=merged;}else if(ea<0x00200000u){if(size_value==1)*((uint8_t*)ram+ea)=(uint8_t)regs[rt];else if(size_value==2)*((uint16_t*)((uint8_t*)ram+ea))=(uint16_t)regs[rt];else ram[ea>>2u]=regs[rt];}else if(ea>=0x00200000u&&ea<0x00800000u){uint32_t mirrored=ea&0x1FFFFFu;if(size_value==1)*((uint8_t*)ram+mirrored)=(uint8_t)regs[rt];else if(size_value==2)*((uint16_t*)((uint8_t*)ram+mirrored))=(uint16_t)regs[rt];else ram[mirrored>>2u]=regs[rt];}else if(ea>=0x1F800000u&&ea<0x1F800400u)scratchpad[(ea&0x3FFu)>>2u]=regs[rt];else if(ea>=0x1F801000u&&ea<0x1F802000u)native_mmio_write(ea,regs[rt]);else{write_windows_trace(\"mmio_store_address=\",ea);ExitProcess(17u);}}\n";
    source << "return;\n";
    source << "case 20:\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;uint32_t cop_rd=rt;uint32_t opcode=(word>>26)&63u;if(opcode==0x30u){uint32_t value=ea<0x00200000u?ram[ea>>2u]:0u;cop0[cop_rd]=value;}else if(opcode==0x33u)cop3_data[cop_rd]=ea<0x00200000u?ram[ea>>2u]:0u;else if(opcode==0x32u)gte_data[cop_rd]=ea<0x00200000u?ram[ea>>2u]:0u;else if(ea>=0x1F800000u&&ea<0x1F800400u){}else{write_windows_trace(\"cop_load_address=\",ea);ExitProcess(17u);}}\n";
    source << "return;\n";
    source << "case 21:\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;uint32_t cop_rd=rt;uint32_t opcode=(word>>26)&63u;if(opcode==0x38u)ram[ea>>2u]=cop0[cop_rd];else if(opcode==0x39u){}else if(opcode==0x3Au)ram[ea>>2u]=gte_data[cop_rd];else if(opcode==0x3Bu)ram[ea>>2u]=cop3_data[cop_rd];else if(ea<0x00200000u)ram[ea>>2u]=gte_data[cop_rd];else if(ea>=0x1F800000u&&ea<0x1F800400u)scratchpad[(ea&0x3FFu)>>2u]=gte_data[cop_rd];else{write_windows_trace(\"cop_store_address=\",ea);ExitProcess(17u);}}\n";
    source << "return;\n";
    source << "case 22:\n";
    source << "if(special==12u){pending_target=address+4u;}\n";
    source << "if(special==13u){write_windows_trace(\"break_address=\",address);ExitProcess(15u);}\n";
    source << "return;\n";
    source << "default:ExitProcess(16u);\n";
    source << "}\n}\n";
    for (std::size_t chunk_index = 0; chunk_index < plan.leader_chunks.size(); ++chunk_index) {
        source << "extern \"C\" bool native_chunk_" << chunk_index << "(void);\n";
    }
    source << "#ifdef _WIN32\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_Init(unsigned int);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_CreateWindowAndRenderer(const char*,int,int,unsigned int,void**,void**);\n";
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
    source << "static const char* host_title_native;\n";
    source << "static uint64_t host_fps_start_native;\n";
    source << "static uint32_t host_fps_frames_native;\n";
    source << "static void write_windows_sdl_error(const char* prefix){const char* error=SDL_GetError();char text[512];uint32_t position=0;while(prefix[position]){text[position]=prefix[position];++position;}text[position++]=':';text[position++]=' ';uint32_t error_position=0;while(error&&error[error_position]&&position<sizeof(text)-2u)text[position++]=error[error_position++];text[position++]='\\n';void* handle=GetStdHandle(0xfffffff5u);unsigned long written=0;WriteFile(handle,text,position,&written,0);}\n";
    source << "extern \"C\" int anyps1_host_loop_init(const char* title){\n";
    source << "host_title_native=title;\n";
    source << "if(SDL_Init(0x20u|0x10u|0x4000u)==0){write_windows_sdl_error(\"SDL_Init failed\");return 18;}\n";
    source << "if(host_renderer_native==0&&!SDL_CreateWindowAndRenderer(title,640,480,0,&host_window_native,&host_renderer_native)){write_windows_sdl_error(\"SDL_CreateWindowAndRenderer failed\");return 18;}\n";
    source << "host_texture_native=host_renderer_native?SDL_CreateTexture(host_renderer_native,0x16762004u,1,1024,512):0;if(host_texture_native==0){write_windows_sdl_error(\"SDL_CreateTexture failed\");return 18;}\n";
    source << "uint32_t audio_spec[3];audio_spec[0]=0x8010u;audio_spec[1]=2u;audio_spec[2]=44100u;host_audio_native=SDL_OpenAudioDeviceStream(0xFFFFFFFFu,audio_spec,0,0);if(host_audio_native){SDL_ResumeAudioStreamDevice(host_audio_native);}else{write_windows_sdl_error(\"SDL_OpenAudioDeviceStream failed\");}\n";
    source << "return 0;}\n";
    source << "extern \"C\" int anyps1_host_loop_attach_ram(uint32_t*){return 0;}\n";
    source << "static uint32_t host_closed_native;\n";
    source << "extern \"C\" int anyps1_host_loop_poll(void){uint32_t event[32];while(SDL_PollEvent(event)){if(event[0]==0x100u)host_closed_native=1u;}return host_closed_native?1:0;}\n";
    source << "static int16_t mix_voice_native(uint32_t voice){uint32_t address=spu_voice_address_native[voice];uint32_t block=address&~15u;if(block+16u>524288u)return 0;uint32_t pitch=spu_voice_pitch_native[voice];if(pitch==0u)pitch=0x1000u;if(spu_voice_phase_native[voice]>=28u<<12u){spu_voice_phase_native[voice]-=28u<<12u;address+=16u;if(address>=524288u){address=spu_voice_repeat_native[voice]&~15u;if(address>=524288u)address=0u;}spu_voice_address_native[voice]=address;}uint32_t block_offset=(spu_voice_phase_native[voice]>>12u)&27u;spu_voice_phase_native[voice]+=pitch;uint32_t header=spu_ram_native[block>>2u];uint32_t shift=header&15u;if(shift>12u)shift=12u;uint32_t filter=(header>>4u)&7u;if(filter>4u)filter=4u;uint32_t nibble_address=block+4u+(block_offset>>1u);uint32_t nibble_word=spu_ram_native[nibble_address>>2u];uint32_t nibble=(nibble_word>>((nibble_address&3u)*8u+(block_offset&1u)*4u))&15u;int32_t value=(nibble&8u)?(int32_t)nibble-16:(int32_t)nibble;int32_t shifted=value<<shift;int32_t first=(int32_t)(filter==1u?60u:filter==2u?115u:filter==3u?98u:filter==4u?122u:0u);int32_t second=(int32_t)(filter==2u?52u:filter==3u?55u:filter==4u?60u:0u);if(filter==2u||filter==3u||filter==4u)second=-second;int64_t sample=((int64_t)shifted+((int64_t)spu_voice_previous_left_native[voice]*first+(int64_t)spu_voice_previous_right_native[voice]*second)+32u)>>6u;if(sample>32767)sample=32767;if(sample<-32768)sample=-32768;spu_voice_previous_right_native[voice]=spu_voice_previous_left_native[voice];spu_voice_previous_left_native[voice]=(int32_t)sample;return (int16_t)sample;}\n";
    source << "extern \"C\" int anyps1_host_loop_tick(uint32_t){if(host_audio_native){int16_t frame[1470];for(uint32_t i=0;i<735u;++i){int32_t left=0;int32_t right=0;for(uint32_t voice=0;voice<24u;++voice){if(!spu_voice_active_native[voice])continue;int16_t sample=mix_voice_native(voice);uint32_t volume_left=spu_native[voice*4u]&0xFFFFu;uint32_t volume_right=spu_native[voice*4u+1u]&0xFFFFu;left+=(int32_t)sample*(int32_t)volume_left/32768u;right+=(int32_t)sample*(int32_t)volume_right/32768u;}if(left>32767)left=32767;if(left<-32768)left=-32768;if(right>32767)right=32767;if(right<-32768)right=-32768;frame[i*2u]=(int16_t)left;frame[i*2u+1u]=(int16_t)right;}SDL_PutAudioStreamData(host_audio_native,frame,735u*4u);}SDL_Delay(16u);return 0;}\n";
    source << "static int anyps1_host_fps_update(void){uint64_t now=SDL_GetTicks();if(host_fps_start_native==0u)host_fps_start_native=now;++host_fps_frames_native;if(now-host_fps_start_native<1000u)return 0;uint64_t fps=(uint64_t)host_fps_frames_native*1000u/(now-host_fps_start_native);host_fps_start_native=now;host_fps_frames_native=0u;char text[96];uint32_t position=0;while(host_title_native[position]&&position<64u){text[position]=host_title_native[position];++position;}text[position++]=' ';text[position++]='(';char digits[24];uint32_t count=0;do{digits[count++]=(char)('0'+fps%10u);fps/=10u;}while(fps!=0u&&count<sizeof(digits));while(count>0u)text[position++]=digits[--count];text[position++]=' ';text[position++]='F';text[position++]='P';text[position++]='S';text[position++]=')';text[position]=0;if(SDL_SetWindowTitle(host_window_native,text)==0){write_windows_sdl_error(\"SDL_SetWindowTitle failed\");return 18;}return 0;}\n";
    source << "extern \"C\" int anyps1_host_loop_present(const uint32_t* pixels,uint32_t width,uint32_t height){if(host_renderer_native==0||host_texture_native==0){write_windows_sdl_error(\"SDL host presentation state invalid\");return 18;}for(uint32_t i=0;i<width*height;++i){uint32_t texel=pixels[i]&0xFFFFu;uint32_t red=((texel&31u)*255u+15u)/31u;uint32_t green=(((texel>>5u)&31u)*255u+15u)/31u;uint32_t blue=(((texel>>10u)&31u)*255u+15u)/31u;gpu_frame_native[i]=0xFF000000u|(blue<<16u)|(green<<8u)|red;}if(SDL_UpdateTexture(host_texture_native,0,gpu_frame_native,(int)(width*4u))==0){write_windows_sdl_error(\"SDL_UpdateTexture failed\");return 18;}if(SDL_RenderClear(host_renderer_native)==0){write_windows_sdl_error(\"SDL_RenderClear failed\");return 18;}if(SDL_RenderTexture(host_renderer_native,host_texture_native,0,0)==0){write_windows_sdl_error(\"SDL_RenderTexture failed\");return 18;}if(SDL_RenderPresent(host_renderer_native)==0){write_windows_sdl_error(\"SDL_RenderPresent failed\");return 18;} (void)height;return anyps1_host_fps_update();}\n";
    source << "#endif\n";
    source << "int main(void) {\n";
    source << "#ifdef _WIN32\n";
    source << "void* handle = GetStdHandle(0xfffffff5u);\n";
    source << "unsigned long written = 0;\n";
    source << "WriteFile(handle, diagnostics, sizeof(diagnostics) - 1, &written, 0);\n";
    source << "#endif\n";
    source << "regs[29]=0x" << std::hex << initial_sp << std::dec << "u;\n";
    source << "regs[28]=0x" << std::hex << initial_gp << std::dec << "u;\n";
    source << "gpu_status_native=0x14802000u;\n";
    source << "controller_rx_count=0u;controller_rx_read=0u;\n";
    source << "cd_parameter_count=0u;cd_response_count=0u;cd_response_read=0u;cd_status_index=0u;cd_irq=0u;\n";
    source << "for(uint32_t i=0;i<sizeof(payload)/sizeof(payload[0]);++i) "
               "ram[" << (plan.payload_ram_offset / 4u)
            << "+i]=payload[i];\n";
    source << "if(anyps1_host_loop_init(\"AnyPS1\")!=0)ExitProcess(18u);\n";
    source << "if(anyps1_host_loop_attach_ram(ram)!=0)ExitProcess(18u);\n";
    source << "pc=0x" << std::hex << initial_pc << std::dec << "u;\n";
    source << "next_pc=pc+4u;\n";
    source << "pending_target=0u;\n";
    source << "delay_remaining=0u;\n";
    source << "native_call_depth=0u;\n";
    source << "native_event_status=0u;native_event_enabled=0u;\n";
    source << "for(uint64_t steps=0;steps<1000000000u;++steps){\n";
    source << "++native_frame_counter;++timer_cycles;++frame_cycles;if(frame_cycles>=1024u){frame_cycles-=1024u;interrupt_status|=1u;}\n";
    source << "#ifdef _WIN32\n";
    source << "if((native_frame_counter&1023u)==0u){\n";
    source << "if(anyps1_host_loop_poll()!=0)ExitProcess(0u);\n";
    source << "if(anyps1_host_loop_tick(1024u)!=0)ExitProcess(18u);\n";
    source << "if(anyps1_host_loop_present(gpu_vram_native,1024u,512u)!=0)ExitProcess(18u);\n";
    source << "}\n";
    source << "#endif\n";
    source << "if(delay_remaining==1u){pc=pending_target;delay_remaining=0u;}\n";
    source << "else if(delay_remaining==2u){pc=next_pc;delay_remaining=1u;}\n";
    source << "bool dispatched=false;\n";
    for (std::size_t chunk_index = 0; chunk_index < plan.leader_chunks.size(); ++chunk_index) {
        source << "if(!dispatched && native_chunk_" << chunk_index << "())dispatched=true;\n";
    }
    source << "if(!dispatched){if(!native_execute_payload_fallback(pc)){write_windows_trace(\"undispatched_pc=\",pc);ExitProcess(17u);}}\n";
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

    NativeLoweringIr ir;
    ir.target = TargetPlatform::Windows;
    ir.entry_symbol = "main";
    ir.chunks.push_back(source.str());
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
        chunk << "extern \"C\" void native_execute_ir(uint32_t kind,uint32_t address,uint32_t word,uint32_t rs,uint32_t rt,uint32_t rd,uint32_t shamt,uint32_t immediate,uint32_t target,uint32_t size_value,uint32_t special);\n";
        chunk << "extern \"C\" bool native_chunk_" << chunk_index << "(void){\n";
        chunk << "switch(pc){\n";
        for (std::uint32_t address : plan.leader_chunks[chunk_index]) {
            chunk << "case 0x" << std::hex << std::setfill('0')
                  << std::setw(8) << address << std::dec << "u:\n";
            std::uint32_t block_end = plan.load_address + plan.file_size;
            const auto next_leader = plan.leaders.upper_bound(address);
            if (next_leader != plan.leaders.end()) {
                block_end = *next_leader;
            }
            if (address + 12u <= plan.load_address + plan.file_size) {
                const std::uint32_t increment_word =
                    read_psx32(data, PSX_HEADER_SIZE + address - plan.load_address);
                const std::uint32_t compare_word =
                    read_psx32(data, PSX_HEADER_SIZE + address + 4u - plan.load_address);
                const std::uint32_t branch_word =
                    read_psx32(data, PSX_HEADER_SIZE + address + 8u - plan.load_address);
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
                const std::uint32_t offset =
                    block_address - plan.load_address;
                if (offset + 4u > plan.file_size) break;
                const std::uint32_t word =
                    read_psx32(data, PSX_HEADER_SIZE + offset);
                const MipsInstructionIr instruction_ir =
                    build_mips_instruction_ir(block_address, word);
                if (block_address != address) {
                    chunk << "case 0x" << std::hex << std::setfill('0')
                          << std::setw(8) << block_address << std::dec
                          << "u:\n";
                }
                if (block_address >= plan.load_address + 8u &&
                    block_address - 8u >= plan.load_address) {
                    const std::uint32_t compare_word =
                        read_psx32(data,
                            PSX_HEADER_SIZE +
                            block_address - 8u - plan.load_address);
                    const std::uint32_t branch_word =
                        read_psx32(data,
                            PSX_HEADER_SIZE +
                            block_address - 4u - plan.load_address);
                    const std::uint32_t compare_opcode =
                        compare_word >> 26;
                    const std::uint32_t compare_rd =
                        (compare_word >> 11) & 31u;
                    const std::uint32_t branch_opcode =
                        branch_word >> 26;
                    const std::uint32_t branch_rs =
                        (branch_word >> 21) & 31u;
                    const std::uint32_t branch_rt =
                        (branch_word >> 16) & 31u;
                    const std::uint32_t branch_imm =
                        branch_word & 0xFFFFu;
                    if (word == 0u &&
                        compare_opcode == 0u &&
                        compare_word == 0x0043082Bu &&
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
                    chunk << "ExitProcess(16u);return true;\n";
                    break;
                }
                chunk << "next_pc=0x" << std::hex << block_address
                      << std::dec << "u+4u;\n";
                chunk << "native_execute_ir("
                      << static_cast<std::uint32_t>(instruction_ir.kind)
                      << ",0x" << std::hex << block_address << std::dec << "u,"
                      << "0x" << std::hex << word << std::dec << "u,"
                      << instruction_ir.rs << "u,"
                      << instruction_ir.rt << "u,"
                      << instruction_ir.rd << "u,"
                      << instruction_ir.shamt << "u,"
                      << instruction_ir.immediate << "u,"
                      << "0x" << std::hex << instruction_ir.target << std::dec << "u,"
                      << instruction_ir.size << "u,"
                      << instruction_ir.special << "u);\n";
                chunk << "regs[0]=0u;\n";
                const std::uint32_t instruction_kind =
                    static_cast<std::uint32_t>(instruction_ir.kind);
                if (instruction_kind >= 14u &&
                    instruction_kind <= 17u) {
                    chunk << "break;\n";
                } else if (instruction_kind == 22u) {
                    chunk << "break;\n";
                }
            }
            if (block_end < plan.load_address + plan.file_size &&
                plan.leaders.find(block_end) == plan.leaders.end()) {
                const std::uint32_t offset =
                    block_end - plan.load_address;
                if (offset + 4u <= plan.file_size) {
                    const std::uint32_t word =
                        read_psx32(data, PSX_HEADER_SIZE + offset);
                    const MipsInstructionIr instruction_ir =
                        build_mips_instruction_ir(block_end, word);
                    chunk << "case 0x" << std::hex << std::setfill('0')
                          << std::setw(8) << block_end << std::dec << "u:\n";
                    if (!instruction_ir.supported) {
                        chunk << "ExitProcess(16u);return true;\n";
                    } else {
                        chunk << "next_pc=0x" << std::hex << block_end
                              << std::dec << "u+4u;\n";
                        chunk << "native_execute_ir("
                              << static_cast<std::uint32_t>(instruction_ir.kind)
                              << ",0x" << std::hex << block_end << std::dec << "u,"
                              << "0x" << std::hex << word << std::dec << "u,"
                              << instruction_ir.rs << "u,"
                              << instruction_ir.rt << "u,"
                              << instruction_ir.rd << "u,"
                              << instruction_ir.shamt << "u,"
                              << instruction_ir.immediate << "u,"
                              << "0x" << std::hex << instruction_ir.target << std::dec << "u,"
                              << instruction_ir.size << "u,"
                              << instruction_ir.special << "u);\n";
                        chunk << "regs[0]=0u;return true;\n";
                    }
                }
            }
            chunk << "return true;\n";
        }
        chunk << "default:return false;\n";
        chunk << "}\n";
        chunk << "return true;\n}\n";
        ir.chunks.push_back(chunk.str());
    }
    ir.diagnostics = diagnostics.str();
    ir.exit_status = exit_status;
    write_pe_ir(options, ir);
}

}
