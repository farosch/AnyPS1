#include "lowering/windows/WindowsRuntimeSourceInternal.h"

#include "format/PsExe.h"
#include "lowering/MipsLowerer.h"
#include "lowering/MipsLoweringSupport.h"
#include "lowering/NativeLoweringCommon.h"
#include "lowering/NativeLoweringIr.h"

#include <algorithm>
#include <cstdint>
#include <set>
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


void emit_windows_instruction_and_main_source(
    std::ostringstream& source,
    const MipsExecutablePlan& plan,
    const NativeLoweringIr& lowering_ir,
    const std::vector<unsigned char>& data)
{
    const std::uint32_t file_size = plan.file_size;
    const std::uint32_t load_address = plan.load_address;
    const std::uint32_t initial_pc = plan.initial_pc;
    const std::uint32_t initial_gp = plan.initial_gp;
    const std::uint32_t initial_sp = plan.initial_sp;
    const std::vector<WatchedRamRange> trace_ram_ranges =
        watched_ram_ranges();

    source << "extern \"C\" void native_execute_ir(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);\n";
    source << "extern \"C\" void execute_windows_delay_slot(uint32_t);\n";
    source << "static float native_float_sqrt(float value){if(value<0.0f){uint32_t nan=0x7fc00000u;float result;memcpy(&result,&nan,4);return result;}if(value==0.0f)return value;uint32_t bits,seed;memcpy(&bits,&value,4);seed=(bits>>1u)+0x1fc00000u;float estimate;memcpy(&estimate,&seed,4);for(unsigned i=0;i<5u;++i)estimate=(estimate+value/estimate)*0.5f;return estimate;}\n";
    source << "static int32_t native_float_floor(float value){int32_t truncated=(int32_t)value;return value<(float)truncated?truncated-1:truncated;}\n";
    source << "static int32_t native_float_ceil(float value){int32_t truncated=(int32_t)value;return value>(float)truncated?truncated+1:truncated;}\n";
    source << "static int32_t native_float_round(float value){int32_t truncated=(int32_t)value;float fraction=value-(float)truncated;if(fraction==0.5f)return (truncated&1)!=0?truncated+1:truncated;if(fraction==-0.5f)return (truncated&1)!=0?truncated-1:truncated;return fraction>0.5f?truncated+1:fraction<-0.5f?truncated-1:truncated;}\n";
    source << "static bool native_deliver_cpu_exception(uint32_t address,uint32_t code){native_commit_previous_load_before_delay_slot();const bool in_delay_slot=delay_remaining==1u;const uint32_t target=anyps1::enter_ps1_cpu_exception(cop0,ram,address,code,in_delay_slot);write_windows_trace(\"runtime_cpu_exception_pc=\",address);write_windows_trace(\"runtime_cpu_exception_code=\",code);write_windows_trace(\"runtime_cpu_exception_target=\",target);next_pc=target==anyps1::ps1_exception_resume_after_instruction?address+4u:target;pending_target=0u;delay_remaining=0u;return true;}\n";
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
    source << "{uint32_t left=regs[rs],right=regs[rt],result=(special==32u||special==33u)?left+right:left-right;bool overflow=special==32u?((~(left^right)&(left^result)&0x80000000u)!=0u):special==34u?(((left^right)&(left^result)&0x80000000u)!=0u):false;if(overflow&&native_deliver_cpu_exception(address,12u)&&next_pc!=address+4u)return;regs[rd]=result;}\n";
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
    source << "{uint32_t dividend=regs[rs],divisor=regs[rt];if(divisor==0u){lo_value=special==26u?((dividend&0x80000000u)?1u:0xffffffffu):0xffffffffu;hi_value=dividend;}else if(special==26u&&dividend==0x80000000u&&divisor==0xffffffffu){lo_value=0x80000000u;hi_value=0u;}else if(special==26u){lo_value=(uint32_t)((int32_t)dividend/(int32_t)divisor);hi_value=(uint32_t)((int32_t)dividend%(int32_t)divisor);}else{lo_value=dividend/divisor;hi_value=dividend%divisor;}}\n";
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
    source << "case 10:\n";
    source << "{uint32_t cop_rs=(word>>21)&31u,fs=rd,ft=rt,fd=shamt;if(cop_rs==0u)regs[rt]=fregs[rd];else if(cop_rs==2u)regs[rt]=fpcsr;else if(cop_rs==4u)fregs[rd]=regs[rt];else if(cop_rs==6u)fpcsr=regs[rt];else if(cop_rs==16u){float a;uint32_t raw;memcpy(&a,&fregs[fs],4);uint32_t* output=&fregs[fd];if(special==0u){float b,value;memcpy(&b,&fregs[ft],4);value=a+b;memcpy(output,&value,4);}else if(special==1u){float b,value;memcpy(&b,&fregs[ft],4);value=a-b;memcpy(output,&value,4);}else if(special==2u){float b,value;memcpy(&b,&fregs[ft],4);value=a*b;memcpy(output,&value,4);}else if(special==3u){float b,value;memcpy(&b,&fregs[ft],4);value=a/b;memcpy(output,&value,4);}else if(special==4u){float value=native_float_sqrt(a);memcpy(output,&value,4);}else if(special==5u){raw=fregs[fs]&0x7fffffffu;*output=raw;}else if(special==6u){*output=fregs[fs];}else if(special==7u){*output=fregs[fs]^0x80000000u;}else if(special>=12u&&special<=15u){int32_t value=special==12u?native_float_round(a):special==13u?(int32_t)a:special==14u?native_float_ceil(a):native_float_floor(a);*output=(uint32_t)value;}else if(special==0x20u){*output=(uint32_t)(int32_t)a;}else if(special==0x24u){float value=(float)(int32_t)fregs[fs];memcpy(output,&value,4);}else if(special>=0x30u&&special<=0x37u){float b;memcpy(&b,&fregs[ft],4);bool unordered=a!=a||b!=b;bool condition=special==0x30u?false:special==0x31u?unordered:special==0x32u?a==b:special==0x33u?unordered||a==b:special==0x34u?(!unordered&&a<b):special==0x35u?(unordered||a<b):special==0x36u?(!unordered&&a<=b):(unordered||a<=b);fpcsr=(fpcsr&~1u)|(condition?1u:0u);}else{write_windows_trace(\"unsupported_cop1_word=\",word);native_exit(16u);}}else{write_windows_trace(\"unsupported_cop1_word=\",word);native_exit(16u);}}\n";
    source << "return;\n";
    source << "case 11:\n";
    source << "{uint32_t cop_rs=(word>>21)&31u;uint32_t cop_rd=(word>>11)&31u;uint32_t function=word&63u;\n";
    source << "if(cop_rs==0)regs[rt]=anyps1_gte_read_data(gte_data,cop_rd);\n";
    source << "else if(cop_rs==2)regs[rt]=anyps1_gte_read_control(gte_ctrl,cop_rd);\n";
    source << "else if(cop_rs==4)anyps1_gte_write_data(gte_data,cop_rd,regs[rt]);\n";
    source << "else if(cop_rs==6)anyps1_gte_write_control(gte_ctrl,cop_rd,regs[rt]);\n";
    source << "else if(cop_rs>=16u){if(anyps1_gte_execute(word,gte_data,gte_ctrl)==0){write_windows_trace(\"unsupported_cop2_word=\",word);native_exit(16u);}}\n";
    source << "else{write_windows_trace(\"unsupported_cop2_word=\",word);native_exit(16u);}\n";
    source << "return;}\n";
    source << "case 13:\n";
    source << "if((word>>26)==8||(word>>26)==9){uint32_t left=regs[rs],right=(uint32_t)(int32_t)(int16_t)immediate,result=left+right;bool overflow=(word>>26)==8u&&((~(left^right)&(left^result)&0x80000000u)!=0u);if(overflow&&native_deliver_cpu_exception(address,12u)&&next_pc!=address+4u)return;regs[rt]=result;}\n";
    source << "else if((word>>26)==10)regs[rt]=(int32_t)regs[rs]<(int32_t)(int16_t)immediate?1u:0u;\n";
    source << "else if((word>>26)==11)regs[rt]=regs[rs]<((uint32_t)(uint16_t)immediate)?1u:0u;\n";
    source << "else if((word>>26)==12)regs[rt]=regs[rs]&immediate;\n";
    source << "else if((word>>26)==13)regs[rt]=regs[rs]|immediate;\n";
    source << "else if((word>>26)==14)regs[rt]=regs[rs]^immediate;\n";
    source << "else if((word>>26)==15)regs[rt]=immediate<<16;\n";
    source << "return;\n";
    source << "case 14:\n";
    source << "{uint32_t opcode=(word>>26),take=0;bool linked=false,likely=false;if(opcode==4u||opcode==20u)take=regs[rs]==regs[rt];else if(opcode==5u||opcode==21u)take=regs[rs]!=regs[rt];else if(opcode==6u||opcode==22u)take=(int32_t)regs[rs]<=0;else if(opcode==7u||opcode==23u)take=(int32_t)regs[rs]>0;else if(opcode==1u){uint32_t rt_kind=rt&31u;take=(rt_kind==0u||rt_kind==2u||rt_kind==16u||rt_kind==18u)?(int32_t)regs[rs]<0:(int32_t)regs[rs]>=0;if((rt_kind&~1u)==16u||(rt_kind&~1u)==18u){regs[31]=address+8u;linked=true;}likely=(rt_kind==2u||rt_kind==3u||rt_kind==18u||rt_kind==19u);}else if(opcode>=16u&&opcode<=18u){uint32_t cop_rs=(word>>21)&31u,bc_rt=rt&3u;bool condition=opcode==16u?((cop0[12]&1u)!=0u):opcode==17u?((fpcsr&1u)!=0u):((gte_ctrl[31]&0x80000000u)!=0u);take=condition==((bc_rt&1u)!=0u);likely=cop_rs==12u;}if(opcode>=20u&&opcode<=23u)likely=true;if(take){if(linked)anyps1_host_loop_trace_guest_call(address,target,regs[31]);pending_target=target;delay_remaining=2u;}else if(likely){pending_target=address+8u;delay_remaining=1u;}}\n";
    source << "return;\n";
    source << "case 15:\n";
    source << "{uint32_t vector=is_bios_target(target)?bios_vector(target):0u;if(vector){if((word>>26)==3u)regs[31]=address+8u;execute_windows_delay_slot(address+4u);finish_bios_call(vector,bios_function(target),regs[31]);return;}}\n";
    source << "{const auto file_plan=anyps1::build_ps1_bios_execution_plan(0xb0u,target);if(file_plan.dispatch>=anyps1::Ps1BiosDispatch::FileOpen&&file_plan.dispatch<=anyps1::Ps1BiosDispatch::FileClose){if((word>>26)==3)regs[31]=address+8u;uint32_t result=0xffffffffu;execute_guest_file_service(file_plan.dispatch,result);regs[2]=result;pending_target=address+8u;delay_remaining=2u;return;}}\n";
    source << "if((word>>26)==3){regs[31]=address+8u;if(target<0x100u||target>=0x80010000u){anyps1_host_loop_trace_guest_call(address,target,regs[31]);pending_target=target;delay_remaining=2u;}else{write_windows_trace(\"invalid_static_jal_target=\",target);native_exit(17u);}}else if(target<0x100u||target>=0x80010000u){pending_target=target;delay_remaining=2u;}else{write_windows_trace(\"invalid_static_jal_target=\",target);native_exit(17u);}\n";
    source << "return;\n";
    source << "case 16:\n";
    source << "{uint32_t raw_target=regs[rs];uint32_t target=canonical_program_target(raw_target);if(!is_bios_target(raw_target)&&target!=raw_target){if(rs==31u)anyps1_host_loop_trace_guest_return(address,target);trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;execute_windows_delay_slot(address+4u);pending_target=target;next_pc=target;delay_remaining=0u;return;}}\n";
    source << "{uint32_t target=regs[rs];if(rs==31u)anyps1_host_loop_trace_guest_return(address,target);trace_source_pc=address;trace_target_register=rs;trace_target_value=target;trace_stack_depth=native_call_depth;write_windows_trace(\"jr_source_pc=\",address);write_windows_trace(\"jr_target_register=\",rs);write_windows_trace(\"jr_target_value=\",target);write_windows_trace(\"jr_stack_depth=\",native_call_depth);}\n";
    source << "{uint32_t target=regs[rs];if(target==bios_event_callback_return){if(!continue_pending_bios_event_callback())restore_bios_event_callback_context();return;}}\n";
    source << "{uint32_t target=regs[rs];uint32_t vector=is_bios_target(target)?bios_vector(target):0u;if(vector){execute_windows_delay_slot(address+4u);finish_bios_call(vector,bios_function(target),regs[31]);return;} }\n";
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
            if(load)native_schedule_load(rt,host_mmio_read(ea));
            else{
                if(opcode==0x28u)value&=0xffu;
                else if(opcode==0x29u)value&=0xffffu;
                if(host_mmio_write(ea,value))native_exit(17u);
            }
            return;
        }
        if(ea>=0x1fc00000u){if(load)native_schedule_load(rt,0u);return;}
        if(ea>=0x1f801000u && ea<0x1f802000u){
            if(opcode==0x22u || opcode==0x26u || opcode==0x2au || opcode==0x2eu){
                write_windows_trace(load?"unsupported_mmio_load_address=":"unsupported_mmio_store_address=",ea);
                native_exit(17u);return;
            }
            if(load)value=host_mmio_read(ea);
            else{
                if(opcode==0x28u)value&=0xffu;
                else if(opcode==0x29u)value&=0xffffu;
                if(ea==0x1f801810u&&opcode==0x2bu){
                    int status=host_gpu_gp0_write(value);
                    if(status)native_exit(17u);
                    return;
                }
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
            else if(ea<0x00800000u)cell=&ram[(ea&0x1fffffu)>>2];
            else if(ea>=0x1f800000u && ea<0x1f800400u)cell=&scratchpad[(ea&1023u)>>2];
            else{
                write_windows_trace(
                    "runtime_memory_fault_pc=",address);
                write_windows_trace(
                    load?"invalid_load_address=":
                         "invalid_store_address=",ea);
                write_windows_trace(
                    load?"invalid_load_base_register=":
                         "invalid_store_base_register=",rs);
                write_windows_trace(
                    load?"invalid_load_base_value=":
                         "invalid_store_base_value=",regs[rs]);
                native_exit(17u);return;
            }
            const uint32_t shift=(ea&3u)*8u;
            if(opcode==0x22u){const unsigned n=24u-shift;native_schedule_load(rt,(value&~(~0u<<n))|(*cell<<n));return;}
            if(opcode==0x26u){native_schedule_load(rt,(value&~(~0u>>shift))|(*cell>>shift));return;}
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
        native_schedule_load(rt,value);
        return;
    }
)";
    source << "case 20:\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;uint32_t cop_rd=rt;uint32_t opcode=(word>>26)&63u;uint32_t value=0;if(ea&3u){write_windows_trace(\"unaligned_cop_load_address=\",ea);native_exit(17u);return;}if(ea<0x00800000u)value=ram[(ea&0x1fffffu)>>2u];else if(ea>=0x1F800000u&&ea<0x1F800400u)value=scratchpad[(ea&0x3ffu)>>2u];else{write_windows_trace(\"cop_load_address=\",ea);native_exit(17u);return;}if(opcode==0x30u)cop0[cop_rd]=value;else if(opcode==0x31u)fregs[cop_rd]=value;else if(opcode==0x32u)anyps1_gte_write_data(gte_data,cop_rd,value);else if(opcode==0x33u)cop3_data[cop_rd]=value;else{write_windows_trace(\"unsupported_cop_load_opcode=\",opcode);native_exit(16u);}}\n";
    source << "return;\n";
    source << "case 21:\n";
    source << "{uint32_t ea=(regs[rs]+(uint32_t)(int32_t)(int16_t)immediate)&0x1FFFFFFFu;uint32_t cop_rd=rt;uint32_t opcode=(word>>26)&63u;uint32_t cop_value=0;if(ea&3u){write_windows_trace(\"unaligned_cop_store_address=\",ea);native_exit(17u);return;}if(opcode==0x38u)cop_value=cop0[cop_rd];else if(opcode==0x39u)cop_value=fregs[cop_rd];else if(opcode==0x3Au)cop_value=anyps1_gte_read_data(gte_data,cop_rd);else if(opcode==0x3Bu)cop_value=cop3_data[cop_rd];else{write_windows_trace(\"unsupported_cop_store_opcode=\",opcode);native_exit(16u);return;}if(ea<0x00800000u){ram[(ea&0x1fffffu)>>2u]=cop_value;if(native_trace_ram_enabled(ea)){write_windows_trace(\"runtime_ram_cop_milestone_store_pc=\",address);write_windows_trace(\"runtime_ram_cop_milestone_store_address=\",ea);write_windows_trace(\"runtime_ram_cop_milestone_store_value=\",cop_value);write_windows_trace(\"runtime_ram_cop_milestone_store_register=\",cop_rd);} }else if(ea>=0x1F800000u&&ea<0x1F800400u)scratchpad[(ea&0x3ffu)>>2u]=cop_value;else{write_windows_trace(\"cop_store_address=\",ea);native_exit(17u);}}\n";
    source << "return;\n";
    source << "case 22:\n";
    source << "if(special==12u){if(regs[4]==0u){if(native_present_frame()!=0)native_exit(18u);native_exit(0u);}else if(regs[4]==1u){regs[2]=(cop0[12]&0x401u)==0x401u;cop0[12]&=~0x401u;}else if(regs[4]==2u){cop0[12]|=0x401u;}else{write_windows_trace(\"unsupported_syscall=\",regs[4]);native_exit(17u);}pending_target=address+4u;}\n";
    source << "if(special==13u){uint32_t break_code=(word>>6u)&0xfffffu;write_windows_trace(\"break_address=\",address);if(break_code!=0u)native_exit(17u);pending_target=address+4u;delay_remaining=2u;}\n";
    source << "return;\n";
    source << "default:write_windows_trace(\"unsupported_instruction_pc=\",address);write_windows_trace(\"unsupported_instruction_word=\",word);native_exit(16u);\n";
    source << "}\n}\n";
    source << "extern \"C\" void execute_windows_delay_slot(uint32_t address){\n";
    source << "native_commit_previous_load_before_delay_slot();\n";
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
        source << "native_begin_instruction();\n";
        emit_windows_instruction_ir(source, slot);
        source << "native_finish_instruction("
               << (mips_written_register(slot) >= 0
                       ? static_cast<unsigned>(mips_written_register(slot))
                       : 0xffffffffu)
               << "u);\n";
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
                source << "native_begin_instruction();\n";
                emit_windows_instruction_ir(source, variant.second);
                source << "native_finish_instruction("
                       << (mips_written_register(variant.second) >= 0
                               ? static_cast<unsigned>(
                                     mips_written_register(variant.second))
                               : 0xffffffffu)
                       << "u);\n";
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
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_SetRenderVSync(void*,int);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_GetRenderOutputSize(void*,int*,int*);\n";
    source << "extern \"C\" __declspec(dllimport) const char* __stdcall SDL_GetRendererName(void*);\n";
    source << "extern \"C\" __declspec(dllimport) void* __stdcall SDL_CreateTexture(void*,unsigned int,int,int,int);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_UpdateTexture(void*,const void*,const void*,int);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_RenderClear(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_RenderTexture(void*,void*,const void*,const void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_RenderPresent(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_PollEvent(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int* __stdcall SDL_GetGamepads(int*);\n";
    source << "extern \"C\" __declspec(dllimport) const unsigned char* __stdcall SDL_GetKeyboardState(int*);\n";
    source << "extern \"C\" __declspec(dllimport) void* __stdcall SDL_OpenGamepad(int);\n";
    source << "extern \"C\" __declspec(dllimport) void __stdcall SDL_CloseGamepad(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_GetGamepadButton(void*,int);\n";
    source << "extern \"C\" __declspec(dllimport) short __stdcall SDL_GetGamepadAxis(void*,int);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_RumbleGamepad(void*,unsigned short,unsigned short,unsigned int);\n";
    source << "extern \"C\" __declspec(dllimport) void __stdcall SDL_free(void*);\n";
    source << "extern \"C\" __declspec(dllimport) void __stdcall SDL_Quit(void);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_DestroyTexture(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_DestroyRenderer(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_DestroyWindow(void*);\n";
    source << "extern \"C\" __declspec(dllimport) void* __stdcall SDL_OpenAudioDeviceStream(uint32_t,const void*,void*,void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_PutAudioStreamData(void*,const void*,int);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_GetAudioStreamQueued(void*);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_ResumeAudioStreamDevice(void*);\n";
    source << "extern \"C\" __declspec(dllimport) void __stdcall SDL_Delay(uint32_t);\n";
    source << "extern \"C\" __declspec(dllimport) void* __stdcall VirtualAlloc(void*,size_t,uint32_t,uint32_t);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall VirtualFree(void*,size_t,uint32_t);\n";
    source << "extern \"C\" __declspec(dllimport) const char* __stdcall SDL_GetError(void);\n";
    source << "extern \"C\" __declspec(dllimport) uint64_t __stdcall SDL_GetTicks(void);\n";
    source << "extern \"C\" __declspec(dllimport) int __stdcall SDL_SetWindowTitle(void*,const char*);\n";
    source << "static void* host_window_native;\n";
    source << "static void* host_renderer_native;\n";
    source << "static void* host_texture_native;\n";
    source << "static uint32_t host_texture_width_native;\n";
    source << "static uint32_t host_texture_height_native;\n";
    source << "static void* host_audio_native;\n";
    source << "static void* host_gamepad_native;\n";
    source << "static uint32_t host_headless_native;\n";
    source << "static const char* host_title_native;\n";
    source << "static uint64_t host_fps_start_native;\n";
    source << "static uint32_t host_fps_frames_native;\n";
    source << "static void sdl_log_callback_native(void*,int category,int priority,const char* message){Anyps1LogLevel level=ANYPS1_LOG_INFO;if(priority<=1)level=ANYPS1_LOG_TRACE;else if(priority==2)level=ANYPS1_LOG_DEBUG;else if(priority==4)level=ANYPS1_LOG_WARNING;else if(priority>=5)level=ANYPS1_LOG_ERROR;char fields[64];char digits[16];uint32_t count=0,value=(uint32_t)category;do{digits[count++]=(char)('0'+value%10u);value/=10u;}while(value);uint32_t position=0;const char* prefix=\"{\\\"category\\\":\";while(prefix[position]){fields[position]=prefix[position];++position;}while(count&&position+1u<sizeof(fields))fields[position++]=digits[--count];if(position+1u<sizeof(fields)){fields[position++]='}';fields[position]=0;}anyps1_log_record(\"sdl\",level,\"sdl_message\",message,fields);}\n";
    source << "static void write_windows_sdl_error(const char* prefix){const char* error=SDL_GetError();char text[512];uint32_t position=0;while(prefix[position]){text[position]=prefix[position];++position;}text[position++]=':';text[position++]=' ';uint32_t error_position=0;while(error&&error[error_position]&&position<sizeof(text)-1u)text[position++]=error[error_position++];text[position]=0;anyps1_log_record(\"sdl\",ANYPS1_LOG_ERROR,\"sdl_error\",text,0);}\n";
    source << "static int native_ensure_frame_buffers(uint32_t width,uint32_t height){uint64_t pixels=(uint64_t)width*height;if(width==0u||height==0u||pixels>0x2000000ull){write_windows_trace(\"runtime_render_size_width=\",width);write_windows_trace(\"runtime_render_size_height=\",height);return 18;}if(pixels==gpu_frame_pixels_native&&gpu_frame_native&&gpu_previous_frame_native)return 0;void* next_frame=VirtualAlloc(0,(size_t)pixels*4u,0x3000u,0x04u);void* next_previous=next_frame?VirtualAlloc(0,(size_t)pixels*4u,0x3000u,0x04u):0;if(!next_frame||!next_previous){if(next_frame)VirtualFree(next_frame,0u,0x8000u);if(next_previous)VirtualFree(next_previous,0u,0x8000u);write_windows_sdl_error(\"VirtualAlloc framebuffer failed\");return 18;}if(gpu_frame_native)VirtualFree(gpu_frame_native,0u,0x8000u);if(gpu_previous_frame_native)VirtualFree(gpu_previous_frame_native,0u,0x8000u);gpu_frame_native=(uint32_t*)next_frame;gpu_previous_frame_native=(uint32_t*)next_previous;gpu_frame_pixels_native=pixels;gpu_previous_frame_valid_native=0u;gpu_snapshot_ready_native=0u;return 0;}\n";
    source << "extern \"C\" int anyps1_host_loop_init(const char* title){\n";
    source << "SDL_SetLogOutputFunction(sdl_log_callback_native,0);\n";
    source << "host_title_native=title;\n";
#ifdef ANYPS1_DEBUG_BUILD
    source << "char force_audio[2];force_cd_audio_native=GetEnvironmentVariableA(\"ANYPS1_FORCE_CD_AUDIO\",force_audio,sizeof(force_audio))!=0;\n";
#else
    source << "force_cd_audio_native=0;\n";
#endif
    source << "trace_jumps_native=anyps1_log_enabled(\"cfg\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_cd_native=anyps1_log_enabled(\"cd\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_gpu_native=anyps1_log_enabled(\"gpu\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_bios_events_native=anyps1_log_enabled(\"bios\",ANYPS1_LOG_TRACE)!=0;\n";
#ifdef ANYPS1_DEBUG_BUILD
    source << "char test_headless[2];const uint32_t headless=GetEnvironmentVariableA(\"ANYPS1_TEST_HEADLESS\",test_headless,sizeof(test_headless))!=0;\n";
    source << "host_headless_native=headless;\n";
    source << "char fast_headless[2];host_fast_headless_native=headless&&GetEnvironmentVariableA(\"ANYPS1_FAST_HEADLESS\",fast_headless,sizeof(fast_headless))!=0;\n";
    source << "char scripted_cross[2];scripted_cross_native=GetEnvironmentVariableA(\"ANYPS1_TEST_PRESS_CROSS\",scripted_cross,sizeof(scripted_cross))!=0;\n";
#else
    source << "const uint32_t headless=0;\n";
    source << "host_headless_native=0;host_fast_headless_native=0;scripted_cross_native=0;\n";
#endif
    source << "if(SDL_Init(0x2000u|0x20u|0x10u|0x4000u)==0){write_windows_sdl_error(\"SDL_Init failed\");return 18;}\n";
    source << "if(!headless&&!SDL_SetHint(\"SDL_RENDER_DRIVER\",\"vulkan\")){write_windows_trace(\"SDL_SetHint failed=\",1);return 18;}\n";
    source << "host_window_native=SDL_CreateWindow(title,960,720,headless?0ull:0x10000020ull);if(!host_window_native){write_windows_sdl_error(\"SDL_CreateWindow failed\");return 18;}\n";
    source << "host_renderer_native=SDL_CreateRenderer(host_window_native,0);if(!host_renderer_native){write_windows_sdl_error(\"SDL_CreateRenderer failed\");return 18;}\n";
    source << "if(!headless&&!SDL_SetRenderVSync(host_renderer_native,1)){write_windows_sdl_error(\"SDL_SetRenderVSync failed\");return 18;}\n";
    source << "const char* renderer_name=SDL_GetRendererName(host_renderer_native);if(!headless&&(!renderer_name||renderer_name[0]!='v'||renderer_name[1]!='u'||renderer_name[2]!='l'||renderer_name[3]!='k'||renderer_name[4]!='a'||renderer_name[5]!='n'||renderer_name[6]!=0)){write_windows_sdl_error(\"SDL non-Vulkan renderer\");write_windows_trace(\"SDL non-Vulkan renderer=\",1);return 18;}\n";
    source << "host_texture_width_native=headless?1024u:gpu_renderer.display_width;host_texture_height_native=headless?512u:gpu_renderer.scanout_height();if(native_ensure_frame_buffers(host_texture_width_native,host_texture_height_native)!=0)return 18;\n";
    source << "host_texture_native=host_renderer_native?SDL_CreateTexture(host_renderer_native,0x16762004u,1,(int)host_texture_width_native,(int)host_texture_height_native):0;if(host_texture_native==0){write_windows_sdl_error(\"SDL_CreateTexture failed\");return 18;}\n";
    source << "int gamepad_count=0;int* gamepad_ids=SDL_GetGamepads(&gamepad_count);if(gamepad_ids){if(gamepad_count)host_gamepad_native=SDL_OpenGamepad(gamepad_ids[0]);SDL_free(gamepad_ids);}\n";
    source << "uint32_t audio_spec[3];audio_spec[0]=0x8010u;audio_spec[1]=2u;audio_spec[2]=44100u;host_audio_native=SDL_OpenAudioDeviceStream(0xFFFFFFFFu,audio_spec,0,0);if(host_audio_native){SDL_ResumeAudioStreamDevice(host_audio_native);}else{write_windows_sdl_error(\"SDL_OpenAudioDeviceStream failed\");}\n";
    source << "return 0;}\n";
    source << "static uint32_t host_closed_native;\n";
    source << "extern \"C\" uint32_t anyps1_host_loop_controller_state(void){return controller_state_native;}\n";
    source << "static uint32_t delivered_controller_state_native=0xffffffffu;\n";
    source << R"(static uint32_t native_poll_controller_state(){
        uint32_t state=0xffffu;
        int key_count=0;
        const unsigned char* keys=SDL_GetKeyboardState(&key_count);
        static const unsigned short keyboard[][2]={
            {26u,4u},{22u,6u},{4u,7u},{7u,5u},
            {13u,14u},{14u,13u},{24u,15u},{12u,12u},{40u,3u}
        };
        if(keys){
            for(unsigned i=0;i<sizeof(keyboard)/sizeof(keyboard[0]);++i)
                if(keyboard[i][0]<(unsigned)key_count&&keys[keyboard[i][0]])
                    state&=~(1u<<keyboard[i][1]);
        }
        if(host_gamepad_native){
            static const unsigned buttons[][2]={
                {4u,0u},{7u,1u},{8u,2u},{6u,3u},
                {11u,4u},{14u,5u},{12u,6u},{13u,7u},
                {9u,10u},{10u,11u},{2u,12u},{1u,13u},
                {0u,14u},{3u,15u}
            };
            for(unsigned i=0;i<14u;++i)
                if(SDL_GetGamepadButton(host_gamepad_native,(int)buttons[i][0]))
                    state&=~(1u<<buttons[i][1]);
            if(SDL_GetGamepadAxis(host_gamepad_native,4)>8192)state&=~(1u<<8u);
            if(SDL_GetGamepadAxis(host_gamepad_native,5)>8192)state&=~(1u<<9u);
        }
        return state;
    })";
    source << "\n";
    source << "extern \"C\" int anyps1_host_loop_poll(void){uint32_t event[32];while(SDL_PollEvent(event)){if(event[0]==0x100u)host_closed_native=1u;if(event[0]>=0x650u&&event[0]<=0x656u&&!host_gamepad_native){int count=0;int* ids=SDL_GetGamepads(&count);if(ids){if(count)host_gamepad_native=SDL_OpenGamepad(ids[0]);SDL_free(ids);}}}controller_state_native=native_poll_controller_state();if(host_gamepad_native){joy_port.configure_pad(0u,anyps1::JoyPort::PadDevice::Analog);const auto axis8=[](short value){return (unsigned char)(((int)value+32768)>>8);};joy_port.set_controller_state(0u,0u,controller_state_native,axis8(SDL_GetGamepadAxis(host_gamepad_native,2)),axis8(SDL_GetGamepadAxis(host_gamepad_native,3)),axis8(SDL_GetGamepadAxis(host_gamepad_native,0)),axis8(SDL_GetGamepadAxis(host_gamepad_native,1)));SDL_RumbleGamepad(host_gamepad_native,(uint16_t)joy_port.controller_motor_large[0][0]*257u,joy_port.controller_motor_small[0][0]?0xffffu:0u,50u);}else joy_port.set_controller_buttons(controller_state_native);if(controller_state_native!=delivered_controller_state_native){delivered_controller_state_native=controller_state_native;bios_events.deliver_event(0xf0000009u,0x20u);}if(pad_runtime.update((uint8_t*)ram,controller_state_native)!=0)return 18;return host_closed_native?1:0;}\n";
    source << "extern \"C\" int anyps1_host_loop_tick(uint32_t){return 0;}\n";
    source << "static int anyps1_host_fps_update(uint32_t visible_changed){uint64_t now=SDL_GetTicks();if(host_fps_start_native==0u)host_fps_start_native=now;if(visible_changed)++host_fps_frames_native;if(now-host_fps_start_native<1000u)return 0;uint64_t fps=(uint64_t)host_fps_frames_native*1000u/(now-host_fps_start_native);host_fps_start_native=now;host_fps_frames_native=0u;char text[96];uint32_t position=0;while(host_title_native[position]&&position<64u){text[position]=host_title_native[position];++position;}text[position++]=' ';text[position++]='(';char digits[24];uint32_t count=0;do{digits[count++]=(char)('0'+fps%10u);fps/=10u;}while(fps!=0u&&count<sizeof(digits));while(count>0u)text[position++]=digits[--count];text[position++]=' ';text[position++]='F';text[position++]='P';text[position++]='S';text[position++]=')';text[position]=0;if(SDL_SetWindowTitle(host_window_native,text)==0){write_windows_sdl_error(\"SDL_SetWindowTitle failed\");return 18;}return 0;}\n";
    source << "extern \"C\" int anyps1_host_loop_present(const uint32_t* pixels,uint32_t width,uint32_t height){if(!pixels||host_renderer_native==0||width==0u||height==0u){write_windows_sdl_error(\"SDL host presentation state invalid\");return 18;}if(!host_texture_native||host_texture_width_native!=width||host_texture_height_native!=height){void* replacement=SDL_CreateTexture(host_renderer_native,0x16762004u,1,(int)width,(int)height);if(!replacement){write_windows_sdl_error(\"SDL texture resize failed\");return 18;}if(host_texture_native)SDL_DestroyTexture(host_texture_native);host_texture_native=replacement;host_texture_width_native=width;host_texture_height_native=height;}if(SDL_UpdateTexture(host_texture_native,0,pixels,(int)(width*4u))==0){write_windows_sdl_error(\"SDL_UpdateTexture failed\");return 18;}if(SDL_RenderClear(host_renderer_native)==0){write_windows_sdl_error(\"SDL_RenderClear failed\");return 18;}int output_width=0,output_height=0;if(!SDL_GetRenderOutputSize(host_renderer_native,&output_width,&output_height)){write_windows_sdl_error(\"SDL_GetRenderOutputSize failed\");return 18;}float destination[4]={0.0f,0.0f,(float)output_width,(float)output_height};if(SDL_RenderTexture(host_renderer_native,host_texture_native,0,destination)==0){write_windows_sdl_error(\"SDL_RenderTexture failed\");return 18;}if(SDL_RenderPresent(host_renderer_native)==0){write_windows_sdl_error(\"SDL_RenderPresent failed\");return 18;}return 0;}\n";
    source << "#define native_present_frame native_present_frame_inner\n";
    source << "static int native_present_frame(void){if(!headless_native&&device_vblank_count_native==native_presented_vblank)return 0;const uint32_t output_width=headless_native?1024u:gpu_renderer.display_width,output_height=headless_native?512u:gpu_renderer.scanout_height();const uint32_t output_pixels=output_width*output_height;if(native_ensure_frame_buffers(output_width,output_height)!=0)return 18;if(host_texture_width_native!=output_width||host_texture_height_native!=output_height){void* replacement=SDL_CreateTexture(host_renderer_native,0x16762004u,1,(int)output_width,(int)output_height);if(!replacement){write_windows_sdl_error(\"SDL texture resize failed\");return 18;}if(host_texture_native)SDL_DestroyTexture(host_texture_native);host_texture_native=replacement;host_texture_width_native=output_width;host_texture_height_native=output_height;}if(gpu_renderer.upload_remaining||gpu_renderer.packet_words)return 0;gpu_renderer.vram=gpu_vram_native;gpu_renderer.render_scanout(gpu_vram_native,gpu_frame_native,output_width,output_height,!headless_native);gpu_snapshot_ready_native=0u;const bool visible_changed=!gpu_previous_frame_valid_native||memcmp(gpu_frame_native,gpu_previous_frame_native,output_pixels*sizeof(uint32_t))!=0;if(visible_changed)++native_changed_frames;memcpy(gpu_previous_frame_native,gpu_frame_native,output_pixels*sizeof(uint32_t));gpu_previous_frame_valid_native=1u;if(anyps1_host_loop_present(gpu_frame_native,output_width,output_height)!=0)return 18;if(anyps1_host_fps_update(visible_changed)!=0)return 18;if(!headless_native)native_presented_vblank=device_vblank_count_native;write_windows_trace(\"runtime_gpu=\",gpu_counter_native);write_windows_trace(\"runtime_gpu_vram=\",gpu_vram_write_count_native);write_windows_trace(\"runtime_gpu_dma_block_words=\",gpu_dma_block_words_native);write_windows_trace(\"runtime_gpu_dma_linked_nodes=\",gpu_dma_linked_nodes_native);write_windows_trace(\"runtime_gpu_polygons=\",gpu_renderer.gp0_polygon_count);write_windows_trace(\"runtime_gpu_rectangles=\",gpu_renderer.gp0_rectangle_count);write_windows_trace(\"runtime_gpu_transfers=\",gpu_renderer.gp0_transfer_count);write_windows_trace(\"runtime_gp1_commands=\",gpu_renderer.gp1_command_count);write_windows_trace(\"runtime_frame=\",++native_frame_counter);if(trace_gpu_native){uint32_t checksum=(uint32_t)1469598103934665603ull;for(uint32_t index=0;index<output_pixels;++index){uint32_t pixel=gpu_frame_native[index];checksum=(checksum^pixel)*(uint32_t)1099511628211ull;}write_windows_trace(\"runtime_viewport_checksum=\",checksum);native_previous_checksum=checksum;}native_frame_dirty=0u;write_windows_trace(\"runtime_changed_frames=\",native_changed_frames);if((native_frame_counter%60u)==0u){write_windows_trace(\"runtime_blocker_checkpoint_frame=\",native_frame_counter);write_windows_trace(\"runtime_blocker_checkpoint_changed_frames=\",native_changed_frames);write_windows_trace(\"runtime_blocker_checkpoint_cd_writes=\",cd_counter_native);write_windows_trace(\"runtime_blocker_checkpoint_cd_last_address=\",cd_last_write_address_native);write_windows_trace(\"runtime_blocker_checkpoint_cd_last_value=\",cd_last_write_value_native);write_windows_trace(\"runtime_blocker_checkpoint_cd_last_pc=\",cd_last_write_pc_native);write_windows_trace(\"runtime_blocker_checkpoint_cd_flags=\",cd_port.flags);write_windows_trace(\"runtime_blocker_checkpoint_cd_next_lba=\",cd_port.next_lba);write_windows_trace(\"runtime_blocker_checkpoint_cd_sector_count=\",cd_port.disc_sector_count);write_windows_trace(\"runtime_blocker_checkpoint_cd_staged_size=\",cd_port.staged_size);write_windows_trace(\"runtime_blocker_checkpoint_cd_sector_size=\",cd_port.sector_size);write_windows_trace(\"runtime_blocker_checkpoint_cd_reading=\",cd_port.reading?1u:0u);write_windows_trace(\"runtime_blocker_checkpoint_cd_data_requested=\",cd_port.data_requested?1u:0u);write_windows_trace(\"runtime_blocker_checkpoint_cd_delivered_sectors=\",cd_port.delivered_sector_count);write_windows_trace(\"runtime_blocker_checkpoint_gpu_commands=\",gpu_counter_native);write_windows_trace(\"runtime_blocker_checkpoint_spu_writes=\",spu_counter_native);}return 0;}\n";
    source << "#undef native_present_frame\n";
    source << "static int native_present_frame(void){if(!headless_native&&(mmio_state[0x70u>>2u]&mmio_state[0x74u>>2u]&1u)!=0u)return 0;return native_present_frame_inner();}\n";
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
    source << "static int native_service_audio(uint32_t cycles){(void)queue_native_cd_audio();uint32_t frames=mix_native_spu_audio(cycles);if(frames&&host_audio_native&&SDL_GetAudioStreamQueued(host_audio_native)<176400u&&SDL_PutAudioStreamData(host_audio_native,runtime_audio_interleaved_native,(int)(frames*4u))==0)return 18;return 0;}\n";
    source << "int main(void) {\n";
    source << "#ifdef _WIN32\n";
    source << "uint32_t argc_native=0u;const char* command_source=GetCommandLineA();uint32_t command_index=0u,output_index=0u;while(command_source&&command_source[command_index]&&output_index+1u<sizeof(command_line_native)){while(command_source[command_index]==' '||command_source[command_index]=='\\t')++command_index;if(!command_source[command_index])break;bool quoted=command_source[command_index]=='\"';if(quoted)++command_index;if(argc_native<sizeof(argv_native)/sizeof(argv_native[0]))argv_native[argc_native++]=command_line_native+output_index;while(command_source[command_index]&&(quoted?command_source[command_index]!='\"':command_source[command_index]!=' '&&command_source[command_index]!='\\t')&&output_index+1u<sizeof(command_line_native))command_line_native[output_index++]=command_source[command_index++];command_line_native[output_index++]=0;if(quoted&&command_source[command_index]=='\"')++command_index;}\n";
    source << "if(!anyps1_log_configure((int)argc_native,argv_native)){anyps1_log_configuration_failed();return 2;}\n";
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
    source << "int host_init_status_native=anyps1_host_loop_init(\"AnyPS1\");if(host_init_status_native){write_windows_trace(\"runtime_host_init_error=\",(uint32_t)host_init_status_native);native_exit(18u);}\n";
    source << "load_embedded_cd_manifest_toc();\n";
    source << "write_windows_trace(\"runtime_cd_locator_count=\",cd_locator_count_native);\n";
    source << "if(!read_cd_sector(0u,disc_validation_sector,sizeof(disc_validation_sector))){write_windows_trace(\"runtime_disc_validation_error=\",1u);native_exit(18u);}\n";
    source << "write_windows_trace(\"runtime_cd_toc_sectors=\",cd_port.disc_sector_count);\n";
#ifdef ANYPS1_DEBUG_BUILD
    source << "char force_audio_env[2];force_cd_audio_native=GetEnvironmentVariableA(\"ANYPS1_FORCE_CD_AUDIO\",force_audio_env,sizeof(force_audio_env))!=0;\n";
#else
    source << "force_cd_audio_native=0;\n";
#endif
    source << "trace_jumps_native=anyps1_log_enabled(\"cfg\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_mmio_native=anyps1_log_enabled(\"state\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_cd_native=anyps1_log_enabled(\"cd\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_gpu_native=anyps1_log_enabled(\"gpu\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_irq_native=anyps1_log_enabled(\"irq\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_spu_native=anyps1_log_enabled(\"spu\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_input_native=anyps1_log_enabled(\"pad\",ANYPS1_LOG_TRACE)!=0;\n";
    source << "trace_timer_native=anyps1_log_enabled(\"timer\",ANYPS1_LOG_TRACE)!=0;\n";
#ifdef ANYPS1_DEBUG_BUILD
    source << "char headless_env[2];char fast_headless_env[2];headless_native=GetEnvironmentVariableA(\"ANYPS1_TEST_HEADLESS\",headless_env,sizeof(headless_env))!=0;host_fast_headless_native=headless_native&&GetEnvironmentVariableA(\"ANYPS1_FAST_HEADLESS\",fast_headless_env,sizeof(fast_headless_env))!=0;\n";
#else
    source << "headless_native=0;host_fast_headless_native=0;\n";
#endif
    source << "cd_port.enable=anyps1::CdStatusPort::executable_entry_enable;\n";
    source << "if(!load_memory_cards_native()){write_windows_trace(\"runtime_memory_card_init_error=\",1u);native_exit(18u);}\n";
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
    source << "for(uint64_t steps=0;!headless_native||steps<1000000000u;++steps){\n";
    source << "#ifdef _WIN32\n";
    source << "if(!headless_native&&((steps+1u)&0x3ffu)==0u&&((steps+1u)&0x7ffffu)!=0u){if(anyps1_host_loop_poll()!=0)native_exit(0u);if(native_present_frame()!=0)native_exit(18u);}\n";
    source << "if(((steps+1u)&((host_fast_headless_native||!headless_native)?0x7ffffu:1023u))==0u){\n";
    source << "if(" << trace_ram_ranges.size()
           << "u)write_windows_trace(\"runtime_ram_sample_value=\",ram[(trace_ram_start_native[0]&0x1ffffcu)>>2]);\n";
    source << "if(trace_gpu_native){runtime_vram_nonzero_native=0u;runtime_vram_checksum_native=2166136261u;for(uint32_t vram_index=0u;vram_index<524288u;++vram_index){uint16_t texel=gpu_vram_native[vram_index];if(texel!=0u){++runtime_vram_nonzero_native;runtime_vram_checksum_native^=(uint32_t)texel;runtime_vram_checksum_native*=16777619u;}}}\n";
    source << "if(trace_gpu_native){uint32_t bounds_min_x=1024u,bounds_min_y=512u,bounds_max_x=0u,bounds_max_y=0u,display_nonzero=0u,quadrants[8]={};for(uint32_t bounds_y=0;bounds_y<512u;++bounds_y)for(uint32_t bounds_x=0;bounds_x<1024u;++bounds_x)if(gpu_vram_native[bounds_y*1024u+bounds_x]){if(bounds_x<bounds_min_x)bounds_min_x=bounds_x;if(bounds_x>bounds_max_x)bounds_max_x=bounds_x;if(bounds_y<bounds_min_y)bounds_min_y=bounds_y;if(bounds_y>bounds_max_y)bounds_max_y=bounds_y;++quadrants[(bounds_y>>8)*4u+(bounds_x>>8)];if(bounds_x>=gpu_display_x_native&&bounds_x<(gpu_display_x_native+gpu_display_width_native)&&bounds_y>=gpu_display_y_native&&bounds_y<(gpu_display_y_native+gpu_display_height_native))++display_nonzero;}write_windows_trace(\"runtime_vram_bounds=\",(bounds_min_y<<20u)|(bounds_max_y<<10u)|bounds_min_x);write_windows_trace(\"runtime_vram_bounds_xmax=\",bounds_max_x);write_windows_trace(\"runtime_display_nonzero=\",display_nonzero);for(uint32_t quadrant=0;quadrant<8u;++quadrant)write_windows_trace(\"runtime_vram_quadrant=\",(quadrant<<24u)|quadrants[quadrant]);}\n";
    source << "write_windows_trace(\"runtime_pc=\",pc);write_windows_trace(\"runtime_next_pc=\",next_pc);write_windows_trace(\"runtime_stack_depth=\",native_call_depth);write_windows_trace(\"runtime_steps=\",(uint32_t)(steps+1));write_windows_trace(\"runtime_dma=\",dma_runtime.dma_write_count);write_windows_trace(\"runtime_dma_source=\",dma_source_native);write_windows_trace(\"runtime_dma_bcr=\",dma_bcr_native);write_windows_trace(\"runtime_dma_chcr=\",dma_chcr_native);write_windows_trace(\"runtime_dma_count=\",dma_count_native);write_windows_trace(\"runtime_gpu=\",gpu_counter_native);write_windows_trace(\"runtime_gpu_vram=\",gpu_vram_write_count_native);write_windows_trace(\"runtime_vram_nonzero=\",runtime_vram_nonzero_native);write_windows_trace(\"runtime_vram_checksum=\",runtime_vram_checksum_native);write_windows_trace(\"runtime_display=\",(gpu_display_y_native<<16u)|gpu_display_x_native);write_windows_trace(\"runtime_display_size=\",(gpu_display_height_native<<16u)|gpu_display_width_native);write_windows_trace(\"runtime_cd=\",cd_counter_native);write_windows_trace(\"runtime_spu=\",spu_counter_native);\n";
    source << "if(scripted_cross_native){write_windows_trace(\"runtime_pad_scripted_cross_frames=\",scripted_controller_frames_native);write_windows_trace(\"runtime_pad_controller_state=\",controller_state_native);}\n";
    source << "int pad_update_status=pad_runtime.update((uint8_t*)ram,controller_state_native);if(pad_update_status){write_windows_trace(\"runtime_pad_update_error=\",(uint32_t)pad_update_status);native_exit(17u);}\n";
    source << "if(headless_native){const uint32_t device_cycles=anyps1::NativeRuntimeCadence::device_cycles(true,host_fast_headless_native);flush_memory_cards_native();int cd_read_status=anyps1::advance_cd_runtime(cd_port,bios_events,mmio_state[0x70u>>2u],device_cycles,native_locator_audio(cd_port.next_lba),true,read_cd_sector);if(cd_read_status){write_windows_trace(\"runtime_cd_read_error=\",(uint32_t)cd_read_status);native_exit(17u);}if(service_gpu_timing_native(device_cycles,device_cycles)){write_windows_trace(\"runtime_gpu_dma_error=\",(uint32_t)dma_runtime.dma_channel_chcr[2]);native_exit(17u);}}\n";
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
        source << (chunk_index == 0u ? "if" : "else if")
               << "(pc<=0x" << std::hex
               << plan.leader_chunks[chunk_index].back()
               << std::dec << "u)dispatched=native_chunk_"
               << chunk_index << "();\n";
    }
    source << "if(!dispatched){if(native_present_frame()!=0)native_exit(18u);write_windows_trace(\"undispatched_pc=\",pc);write_windows_trace(\"undispatched_next_pc=\",next_pc);write_windows_trace(\"undispatched_pending_target=\",pending_target);write_windows_trace(\"undispatched_delay_remaining=\",delay_remaining);write_windows_trace(\"undispatched_ra=\",regs[31]);uint32_t undispatched_physical=pc&0x1fffffffu;for(uint32_t word=0;word<16u&&undispatched_physical+word*4u+4u<=sizeof(ram);++word)write_windows_trace(\"undispatched_ram_word=\",ram[(undispatched_physical>>2u)+word]);native_exit(17u);}\n";
    source << "pc=next_pc;\n";
    source << "}\n";
    source << "write_windows_trace(\"step_limit_pc=\",pc);\n";
    source << "native_exit(" << lowering_ir.exit_status << "u);\n";
    source << "return " << lowering_ir.exit_status << ";\n";
    source << "}\n";
}

}
