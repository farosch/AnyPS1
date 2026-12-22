#include "lowering/windows/WindowsRuntimeSourceInternal.h"

namespace anyps1 {

void emit_windows_file_and_bios_services(std::ostringstream& source)
{
    source << "static int host_bios_supported(uint32_t vector,uint32_t function){\n";
    source << "return anyps1::is_supported_ps1_bios_call("
           << "vector,function)?1:0;}\n";
    source << R"(
static uint32_t irq_buffer, irq_context[12], irq_active, irq_count;
static uint32_t irq_saved_pc[8];
static uint32_t irq_saved_regs[8][32], irq_saved_hi[8], irq_saved_lo[8], irq_saved_status[8];
static uint32_t irq_saved_pending_load_valid[8],irq_saved_pending_load_register[8],irq_saved_pending_load_value[8];
static const unsigned jump_regs[]={31,29,30,16,17,18,19,20,21,22,23,28};
static const uint32_t bios_event_callback_return=0xfffffffc;
static uint32_t bios_event_callback_resume_pc[8];
static uint32_t bios_event_callback_saved_regs[8][32];
static uint32_t bios_event_callback_saved_pending_load_valid[8],bios_event_callback_saved_pending_load_register[8],bios_event_callback_saved_pending_load_value[8];
static uint32_t bios_event_callback_depth;
static bool begin_bios_event_callback(uint32_t callback,uint32_t resume){
    if(!callback)return false;
    if(bios_event_callback_depth>=8u){
        write_windows_trace(
            "invalid_bios_callback_depth=",
            bios_event_callback_depth);
        native_exit(17u);
    }
    bios_event_callback_resume_pc[bios_event_callback_depth]=resume;
    memcpy(
        bios_event_callback_saved_regs[bios_event_callback_depth],
        regs,sizeof(regs));
    bios_event_callback_saved_pending_load_valid[bios_event_callback_depth]=native_pending_load_valid;
    bios_event_callback_saved_pending_load_register[bios_event_callback_depth]=native_pending_load_register;
    bios_event_callback_saved_pending_load_value[bios_event_callback_depth]=native_pending_load_value;
    ++bios_event_callback_depth;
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
    if(!bios_event_callback_depth){
        write_windows_trace("invalid_bios_callback_restore=",0u);
        native_exit(17u);
    }
    const uint32_t depth=--bios_event_callback_depth;
    const uint32_t resume=bios_event_callback_resume_pc[depth];
    memcpy(regs,bios_event_callback_saved_regs[depth],sizeof(regs));
    native_pending_load_valid=bios_event_callback_saved_pending_load_valid[depth];
    native_pending_load_register=bios_event_callback_saved_pending_load_register[depth];
    native_pending_load_value=bios_event_callback_saved_pending_load_value[depth];
    native_previous_load_valid=0u;
    pc=resume;next_pc=resume+4u;pending_target=0u;delay_remaining=0u;
}
static bool is_bios_target(uint32_t target){
    return anyps1::identify_ps1_bios_target(target,regs[9]).recognized;
}
static uint32_t bios_vector(uint32_t target){
    return anyps1::identify_ps1_bios_target(target,regs[9]).vector;
}
static uint32_t bios_function(uint32_t target){
    return anyps1::identify_ps1_bios_target(target,regs[9]).function;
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
    irq_saved_pending_load_valid[depth]=native_pending_load_valid;
    irq_saved_pending_load_register[depth]=native_pending_load_register;
    irq_saved_pending_load_value[depth]=native_pending_load_value;
    irq_saved_hi[depth]=hi_value;irq_saved_lo[depth]=lo_value;irq_saved_status[depth]=cop0[12];
    native_pending_load_valid=0u;
    native_previous_load_valid=0u;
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
    if(!guest_file_path(address,path,sizeof(path))){
        result=anyps1::GuestFileRuntime::normalize_result(-1);
        return true;
    }
    anyps1::GuestFileRuntime::ResolutionCandidate candidates[3]{};
    const size_t candidate_count=
        anyps1::GuestFileRuntime::resolution_candidates(
            path,candidates,sizeof(candidates)/sizeof(candidates[0]));
    void* handle=(void*)-1;
    for(size_t candidate_index=0;candidate_index<candidate_count;
        ++candidate_index){
        const char* candidate=candidates[candidate_index].path;
        char executable_path[1024];
        if(module_disc_path(executable_path,sizeof(executable_path),
                            "game.anyps1\\",candidate)){
            handle=CreateFileA(executable_path,0x80000000u,1,0,3,0x80,0);
            if(handle!=(void*)-1)break;
        }
        if(module_disc_path(executable_path,sizeof(executable_path),
                            "",candidate)){
            handle=CreateFileA(executable_path,0x80000000u,1,0,3,0x80,0);
            if(handle!=(void*)-1)break;
        }
    }
    if(handle==(void*)-1){
        result=anyps1::GuestFileRuntime::normalize_result(-1);
        return true;
    }
    for(unsigned slot=3u;slot<256u;++slot){
        if(!native_file_handles[slot]){
            native_file_handles[slot]=handle;
            result=slot;
            return true;
        }
    }
    CloseHandle(handle);
    result=anyps1::GuestFileRuntime::normalize_result(-1);
    return true;
}
static bool read_guest_file(uint32_t handle,uint32_t address,uint32_t size,uint32_t& result){
    if(handle>=256u||!native_file_handles[handle]){
        result=anyps1::GuestFileRuntime::normalize_result(-1);
        return true;
    }
    if(!anyps1::GuestFileRuntime::normalize_buffer(
           address,size,sizeof(ram),address)){
        result=anyps1::GuestFileRuntime::normalize_result(-1);
        return true;
    }
    uint32_t bytes=0;
    result=ReadFile(native_file_handles[handle],(uint8_t*)ram+address,size,&bytes,0)
        ? bytes : anyps1::GuestFileRuntime::normalize_result(-1);
    return true;
}
static bool write_guest_file(uint32_t handle,uint32_t address,uint32_t size,uint32_t& result){
    uint32_t physical=0u;
    if(!anyps1::GuestFileRuntime::normalize_buffer(address,size,sizeof(ram),physical)){
        result=anyps1::GuestFileRuntime::normalize_result(-1);
        return true;
    }
    if(anyps1::GuestFileRuntime::is_standard_output(handle)){
        uint32_t bytes=0;
        void* output=GetStdHandle(handle==1u?0xfffffff5u:0xfffffff4u);
        result=WriteFile(output,(const uint8_t*)ram+physical,size,&bytes,0)
            ? bytes : anyps1::GuestFileRuntime::normalize_result(-1);
        return true;
    }
    if(handle>=256u||!native_file_handles[handle]){
        result=anyps1::GuestFileRuntime::normalize_result(-1);
        return true;
    }
    uint32_t bytes=0;
    result=WriteFile(native_file_handles[handle],(const uint8_t*)ram+physical,size,&bytes,0)
        ? bytes : anyps1::GuestFileRuntime::normalize_result(-1);
    return true;
}
static bool seek_guest_file(uint32_t handle,uint32_t offset,uint32_t method,uint32_t& result){
    if(handle>=256u||!native_file_handles[handle]){
        result=anyps1::GuestFileRuntime::normalize_result(-1);
        return true;
    }
    const uint32_t value=
        SetFilePointer(native_file_handles[handle],(int32_t)offset,0,method&3u);
    result=value;
    return true;
}
static bool close_guest_file(uint32_t handle,uint32_t& result){
    if(handle>=256u||!native_file_handles[handle]){
        result=anyps1::GuestFileRuntime::normalize_result(-1);
        return true;
    }
    result=CloseHandle(native_file_handles[handle])
        ? 0u : anyps1::GuestFileRuntime::normalize_result(-1);
    native_file_handles[handle]=0;
    return true;
}
static bool execute_guest_file_service(
    anyps1::Ps1BiosDispatch dispatch,uint32_t& result){
    if(dispatch==anyps1::Ps1BiosDispatch::FileOpen)
        return open_guest_file(regs[4],result);
    if(dispatch==anyps1::Ps1BiosDispatch::FileSeek)
        return seek_guest_file(regs[4],regs[5],regs[6],result);
    if(dispatch==anyps1::Ps1BiosDispatch::FileRead)
        return read_guest_file(regs[4],regs[5],regs[6],result);
    if(dispatch==anyps1::Ps1BiosDispatch::FileWrite)
        return write_guest_file(regs[4],regs[5],regs[6],result);
    if(dispatch==anyps1::Ps1BiosDispatch::FileClose)
        return close_guest_file(regs[4],result);
    return false;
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
       bytes!=sizeof(header))
        {CloseHandle(native_file_handles[handle]);native_file_handles[handle]=0;return false;}
    anyps1::GuestFileRuntime::ExecutableHeader parsed{};
    if(!anyps1::GuestFileRuntime::parse_executable_header(
           header,sizeof(header),sizeof(ram),parsed)){
        CloseHandle(native_file_handles[handle]);native_file_handles[handle]=0;return false;
    }
    entry=parsed.entry;gp=parsed.gp;
    sp=stack_base?(stack_base+stack_offset):parsed.stack_pointer;
    const bool read=ReadFile(
        native_file_handles[handle],(uint8_t*)ram+parsed.load_address,
        parsed.file_size,&bytes,0)&&bytes==parsed.file_size;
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
    const anyps1::Ps1BiosExecutionPlan execution_plan=
        anyps1::build_ps1_bios_execution_plan(vector,function);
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
    if(execution_plan.dispatch>=anyps1::Ps1BiosDispatch::FileOpen&&
       execution_plan.dispatch<=anyps1::Ps1BiosDispatch::FileClose){
        if(!execute_guest_file_service(execution_plan.dispatch,regs[2]))
            regs[2]=vector==0xa0u?0xffffffffu:0u;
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
    }else if(vector==0xb0u&&(function==0x56u||function==0x57u)){
        regs[2]=bios_tables.initialize(
            function==0x56u?0xc0u:0xb0u,ram,sizeof(ram)/sizeof(ram[0]));
    }else if(vector==0xb0u&&
             (function==0x12u||function==0x15u)){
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
        native_pending_load_valid=irq_saved_pending_load_valid[depth];
        native_pending_load_register=irq_saved_pending_load_register[depth];
        native_pending_load_value=irq_saved_pending_load_value[depth];
        native_previous_load_valid=0u;
        hi_value=irq_saved_hi[depth];lo_value=irq_saved_lo[depth];cop0[12]=irq_saved_status[depth];
        if(!irq_active)irq_last_status=0;
        next_pc=irq_saved_pc[depth];delay_remaining=0;return;
    }else if(vector==0xa0u&&function==0xabu){
        regs[2]=(uint32_t)joy_port.bios_info(regs[4]);
    }else if(vector==0xa0u&&function==0xacu){
        bios_events.deliver_event(0xf4000001u,0x0002u);
        regs[2]=1u;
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
    }else if(execution_plan.dispatch==anyps1::Ps1BiosDispatch::Noop){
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
}

}
