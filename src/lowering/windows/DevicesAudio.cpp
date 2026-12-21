#include "lowering/windows/WindowsRuntimeSourceInternal.h"

namespace anyps1 {

void emit_windows_device_and_audio_services(std::ostringstream& source)
{
    source << R"(static uint8_t memory_cards_native[2][anyps1::MemoryCardFormat::raw_size];
static char memory_card_paths_native[2][1024];
static anyps1::MemoryCardState memory_card_states_native[2];
static bool save_memory_card_native(uint32_t slot){
    if(slot>=2u)return false;
    if(memory_card_states_native[slot].save_action()==anyps1::MemoryCardSaveAction::None)return true;
    char temporary[1028];
    uint32_t index=0;
    while(memory_card_paths_native[slot][index]&&index<sizeof(memory_card_paths_native[slot])){
        temporary[index]=memory_card_paths_native[slot][index];++index;
    }
    if(index+5u>sizeof(temporary)){
        write_windows_trace("memory_card_path_too_long_slot=",slot);
        return false;
    }
    temporary[index++]='.';temporary[index++]='t';temporary[index++]='m';temporary[index++]='p';temporary[index]=0;
    void* file=CreateFileA(temporary,0x40000000u,0,0,2u,0x80,0);
    if(file==(void*)-1)return false;
    uint32_t count=0;
    bool ok=WriteFile(file,memory_cards_native[slot],anyps1::MemoryCardFormat::raw_size,&count,0)&&count==anyps1::MemoryCardFormat::raw_size;
    CloseHandle(file);
    if(!ok){DeleteFileA(temporary);return false;}
    if(!MoveFileExA(temporary,memory_card_paths_native[slot],1u|8u)){
        DeleteFileA(temporary);return false;
    }
    memory_card_states_native[slot].save_completed();
    return true;
}
static bool load_memory_cards_native(){
    for(uint32_t slot=0;slot<2u;++slot){
        memory_card_states_native[slot].begin_open();
        anyps1::MemoryCardFormat::initialize(memory_cards_native[slot]);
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
            if(!WriteFile(file,memory_cards_native[slot],anyps1::MemoryCardFormat::raw_size,&count,0)||count!=anyps1::MemoryCardFormat::raw_size){CloseHandle(file);return false;}
        }else{
            uint32_t high=0u;
            uint32_t low=GetFileSize(file,&high);
            if(anyps1::MemoryCardFormat::open_action(true,((uint64_t)high<<32u)|low)!=anyps1::MemoryCardOpenAction::Load){CloseHandle(file);write_windows_trace("memory_card_size_invalid_slot=",slot);return false;}
            uint32_t count=0;
            if(!ReadFile(file,memory_cards_native[slot],anyps1::MemoryCardFormat::raw_size,&count,0)||count!=anyps1::MemoryCardFormat::raw_size){CloseHandle(file);return false;}
        }
        CloseHandle(file);
        memory_card_states_native[slot].opened(true);
        memory_card_states_native[slot].set_writable(!readonly);
        joy_port.attach_card(slot,memory_cards_native[slot],true,!readonly);
    }
    return true;
}
static void flush_memory_cards_native(){
    for(uint32_t slot=0;slot<2u;++slot){
        if(joy_port.take_card_dirty(slot))
            (void)memory_card_states_native[slot].mark_dirty();
        if(memory_card_states_native[slot].save_action()==anyps1::MemoryCardSaveAction::AtomicReplace&&!save_memory_card_native(slot)){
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
    source << "if(device==anyps1::NativeMmioDevice::Cd){uint32_t value=cd_port.read(address&3u);if(trace_cd_native){write_windows_trace(\"runtime_cd_read_pc=\",pc);write_windows_trace(\"runtime_cd_read_address=\",address);write_windows_trace(\"runtime_cd_read_index=\",cd_port.index);write_windows_trace(\"runtime_cd_read_value=\",value);write_windows_trace(\"runtime_cd_read_flags=\",cd_port.flags);}return value;}\n";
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
    source << "int host_gpu_gp0_write(uint32_t value){\n";
    source << "if(trace_gpu_native){write_windows_trace(\"runtime_gpu_gp0_pc=\",pc);write_windows_trace(\"runtime_gpu_gp0=\",value);}\n";
    source << "++gpu_counter_native;const uint32_t prior_transfer_count=gpu_renderer.gp0_transfer_count;const uint32_t prior_upload_remaining=gpu_renderer.upload_remaining;int status=gpu_renderer.write_gp0(gpu_vram_native,value);if(status){write_windows_trace(\"runtime_gpu_write_error_word=\",value);write_windows_trace(\"runtime_gpu_write_error_status=\",(uint32_t)status);}if(status==0)native_frame_dirty=1u;gpu_vram_write_count_native=gpu_renderer.write_count;if(prior_upload_remaining&&gpu_renderer.upload_remaining==0u&&!headless_native){gpu_renderer.vram=gpu_vram_native;gpu_renderer.render_scanout(gpu_vram_native,gpu_frame_native,640u,480u);gpu_snapshot_ready_native=1u;}if(gpu_renderer.irq_pending)mmio_state[0x70u>>2u]|=2u;if(gpu_renderer.gp0_transfer_count!=prior_transfer_count&&gpu_renderer.upload_remaining){write_windows_trace(\"runtime_gpu_upload_x=\",gpu_renderer.upload_x);write_windows_trace(\"runtime_gpu_upload_y=\",gpu_renderer.upload_y);write_windows_trace(\"runtime_gpu_upload_width=\",gpu_renderer.upload_width);write_windows_trace(\"runtime_gpu_upload_pixels=\",gpu_renderer.upload_remaining);}return status;}\n";
    source << "static int host_mmio_write_impl(uint32_t address,uint32_t value){\n";
    source << "const auto device=anyps1::classify_native_mmio(address);\n";
    source << "if(address==0x1FFE0130u){cache_control_native=value;return 0;}\n";
    source << "if(address==0x1F801824u){mdec.write_control(value);return 0;}\n";
    source << "if(address==0x1F801820u){int error=mdec.write_word(value);if(error){write_windows_trace(\"unsupported_mdec_word=\",value);write_windows_trace(\"unsupported_mdec_command=\",mdec.command);write_windows_trace(\"unsupported_mdec_remaining=\",mdec.remaining);write_windows_trace(\"unsupported_mdec_decode_input=\",mdec.decode_input);}return error;}\n";
    source << "if(device==anyps1::NativeMmioDevice::Joy){int status=joy_port.write(address,value);if(status==0&&joy_port.irq_pending)mmio_state[0x70u>>2u]|=0x80u;return status;}\n";
    source << "uint32_t offset=address-0x1F801000u;\n";
    source << "if(device==anyps1::NativeMmioDevice::Timer)return timer_runtime.write(address,value);\n";
    source << "if(address==0x1F801814u){if(trace_gpu_native){write_windows_trace(\"runtime_gpu_gp1_pc=\",pc);write_windows_trace(\"runtime_gpu_gp1=\",value);}int status=gpu_renderer.write_gp1(value);if(status==0)native_frame_dirty=1u;if(status==0&&((value>>24u)==0u||(value>>24u)==1u)&&dma_runtime.gpu_dma_transfer.active)dma_runtime.cancel(2u);gpu_display_x_native=gpu_renderer.display_x;gpu_display_y_native=gpu_renderer.display_y;gpu_display_width_native=gpu_renderer.display_width;gpu_display_height_native=gpu_renderer.display_height;if(status==0&&trace_gpu_native)write_windows_trace(\"runtime_gpu_milestone_gp1=\",value);return status;}\n";
    source << "if(address==0x1F801810u)return host_gpu_gp0_write(value);\n";
    source << R"(if(device==anyps1::NativeMmioDevice::Cd){
        ++cd_counter_native;
        cd_last_write_address_native=address;
        cd_last_write_value_native=value;
        cd_last_write_pc_native=pc;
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
        if(status==0&&(cd_port.cd_volume_write_mask&16u)!=0u){spu_runtime.set_cd_matrix(
            (uint8_t)cd_port.cd_volume_left_to_left,
            (uint8_t)cd_port.cd_volume_left_to_right,
            (uint8_t)cd_port.cd_volume_right_to_right,
            (uint8_t)cd_port.cd_volume_right_to_left);
            cd_port.cd_volume_write_mask=0u;}
        if(cd_port.data_requested!=previous_cd_data_requested){
            write_windows_trace("runtime_cd_data_request=",cd_port.data_requested);
            write_windows_trace("runtime_cd_request_staged_size=",cd_port.staged_size);
            write_windows_trace("runtime_cd_request_sector_size=",cd_port.sector_size);
        }
        if(previous_cd_sector_size&&cd_port.sector_size==0u)
            write_windows_trace("runtime_cd_sector_complete=",cd_port.next_lba);
        if(status==0&&trace_cd_native&&
           address==0x1F801801u&&cd_port.index==0u)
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
            const uint32_t cd_dma_address_native=
                dma_runtime.dma_channel_source[3];
            int status=dma_runtime.write_channel(address,value);
            if(status==0)status=dma_runtime.transfer_cd(
                3u,ram,scratchpad,cd_port,mmio_state[0x70u>>2u]);
            if(status==0&&trace_cd_native&&
               (cd_dma_address_native&0x1fffffffu)<sizeof(ram)){
                for(uint32_t cd_dma_word_native=0;
                    cd_dma_word_native<8u&&
                    cd_dma_word_native<
                        dma_runtime.dma_channel_words[3];
                    ++cd_dma_word_native)
                    write_windows_trace(
                        "runtime_cd_dma_word=",
                        ram[((cd_dma_address_native&0x1fffffu)>>2u)+
                            cd_dma_word_native]);
            }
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
        if(!trace_mmio_native)return status;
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
static uint32_t device_vblank_count_native;
static int service_gpu_timing_native(uint32_t cycles,uint32_t video_cycles){
    return anyps1::advance_device_runtime(
        gpu_renderer,timer_runtime,joy_port,bios_events,
        mmio_state[0x70u>>2u],cycles,video_cycles,device_vblank_count_native,
        service_gpu_dma_native,
        [](uint32_t spec){
            bios_events.deliver_event(0xf0000011u,spec);
            bios_events.deliver_event(0xf4000001u,spec);
        });
}
static uint32_t native_device_cycle_debt;
static uint64_t native_device_wall_milliseconds;
static uint64_t native_device_wall_remainder;
static uint64_t native_device_video_wall_remainder;
int service_instruction_cycle_native(){
    native_device_cycle_debt += 1u;
    if(native_device_cycle_debt <
       anyps1::NativeRuntimeCadence::host_slice_cycles)return 0;
    uint32_t cycles=native_device_cycle_debt;
    native_device_cycle_debt=0u;
    if(!headless_native){
        const uint64_t now=SDL_GetTicks();
        if(native_device_wall_milliseconds==0u)
            native_device_wall_milliseconds=now;
        const uint64_t elapsed=now-native_device_wall_milliseconds;
        native_device_wall_milliseconds=now;
        const uint64_t wall_cycles=
            anyps1::HostTiming::cpu_cycles_for_milliseconds(
                elapsed,native_device_wall_remainder);
        cycles=wall_cycles>0xfffffff0ull
            ? 0xfffffff0u : static_cast<uint32_t>(wall_cycles);
    }
    if(!cycles)return 0;
    uint32_t video_cycles=cycles;
    if(!headless_native){
        const uint64_t scaled=
            (uint64_t)cycles*anyps1::HostTiming::ntsc_video_cycles_per_second+
            native_device_video_wall_remainder;
        native_device_video_wall_remainder=
            scaled%anyps1::HostTiming::ntsc_cpu_cycles_per_second;
        const uint64_t converted=
            scaled/anyps1::HostTiming::ntsc_cpu_cycles_per_second;
        video_cycles=converted>0xffffffffull
            ? 0xffffffffu : (uint32_t)converted;
    }
    flush_memory_cards_native();
    const int cd_status=anyps1::advance_cd_runtime(
        cd_port,bios_events,mmio_state[0x70u>>2u],cycles,
        native_locator_audio(cd_port.next_lba),true,read_cd_sector);
    if(cd_status){
        write_windows_trace("runtime_cd_service_error=",(uint32_t)cd_status);
        return cd_status;
    }
    if(scripted_cross_native){
        const uint32_t previous_controller_state=controller_state_native;
        ++scripted_controller_frames_native;
        controller_state_native=anyps1::update_scripted_cross(
            controller_state_native,scripted_controller_frames_native,true);
        if(controller_state_native!=previous_controller_state)
            bios_events.deliver_event(0xf0000009u,0x20u);
    }
    const int device_status=service_gpu_timing_native(cycles,video_cycles);
    if(device_status)
        write_windows_trace(
            "runtime_gpu_service_error=",(uint32_t)device_status);
    return device_status;
}
)";
}

}
