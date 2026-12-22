#ifndef ANYPS1_JOY_PORT_H
#define ANYPS1_JOY_PORT_H

#include <stddef.h>
#include <stdint.h>
#include "host/MemoryCard.h"

namespace anyps1 {

struct JoyPort {
    static constexpr unsigned card_bytes =
        static_cast<unsigned>(MemoryCardFormat::raw_size);

    enum class Device {
        None,
        Controller,
        Mouse,
        Multitap,
        MemoryCard,
    };

    enum class PadDevice {
        Digital,
        Analog,
        Mouse,
        Multitap,
    };

    enum class CardState {
        Idle,
        Command,
        Id1,
        Id2,
        AddressMsb,
        AddressLsb,
        TransferAck1,
        TransferAck2,
        ConfirmMsb,
        ConfirmLsb,
        Data,
        Checksum,
        WriteAck1,
        WriteAck2,
        End,
    };

    unsigned buttons = 0xffffu;
    unsigned controller_buttons_state[2][4] = {
        {0xffffu, 0xffffu, 0xffffu, 0xffffu},
        {0xffffu, 0xffffu, 0xffffu, 0xffffu},
    };
    unsigned char controller_analog_state[2][4][4]{};
    unsigned char controller_motor_small[2][4]{};
    unsigned char controller_motor_large[2][4]{};
    unsigned char mouse_buttons_state[2][4] = {
        {0xffu, 0xffu, 0xffu, 0xffu},
        {0xffu, 0xffu, 0xffu, 0xffu},
    };
    signed char mouse_delta_x_state[2][4]{};
    signed char mouse_delta_y_state[2][4]{};
    PadDevice controller_device_state[2] = {
        PadDevice::Digital, PadDevice::Digital
    };
    PadDevice multitap_device_state[2][4] = {
        {PadDevice::Digital, PadDevice::Digital,
         PadDevice::Digital, PadDevice::Digital},
        {PadDevice::Digital, PadDevice::Digital,
         PadDevice::Digital, PadDevice::Digital},
    };
    unsigned mode = 0u;
    unsigned control = 0u;
    unsigned baud = 0u;
    unsigned received = 0xffu;
    bool receive_pending = false;
    bool acknowledged = false;
    bool irq_pending = false;
    bool transmitting = false;
    unsigned ack_delay_cycles = 0u;
    Device device = Device::None;
    unsigned controller_step = 0u;
    unsigned controller_command = 0u;
    unsigned controller_config = 0u;
    CardState card_state[2] = {
        CardState::Idle,
        CardState::Idle,
    };
    bool card_present[2] = {true, true};
    bool card_writable[2] = {true, true};
    unsigned card_command[2]{};
    unsigned card_sector_msb[2]{};
    unsigned card_sector_lsb[2]{};
    unsigned card_offset[2]{};
    unsigned card_checksum[2]{};
    unsigned char card_flag[2] = {8u, 8u};
    unsigned char card_write_buffer[2][128]{};
    unsigned char* card_data[2]{};
    bool card_dirty[2]{};
    bool card_bios_initialized = false;
    bool card_bios_started = false;
    bool card_allow_new = false;
    unsigned card_bios_status[2] = {1u, 1u};
    unsigned card_operation_delay[2]{};
    unsigned card_operation_spec[2]{};

    static bool handles(unsigned address)
    {
        return address >= 0x1f801040u &&
            address < 0x1f801050u;
    }

    void reset()
    {
        mode = 0u;
        control = 0u;
        baud = 0u;
        received = 0xffu;
        receive_pending = false;
        acknowledged = false;
        irq_pending = false;
        transmitting = false;
        ack_delay_cycles = 0u;
        device = Device::None;
        controller_step = 0u;
        controller_command = 0u;
        card_state[0] = card_state[1] = CardState::Idle;
    }

    void set_controller_buttons(unsigned value)
    {
        buttons = value & 0xffffu;
        controller_buttons_state[0][0] = buttons;
    }

    void set_controller_state(
        unsigned port,
        unsigned subport,
        unsigned value,
        unsigned char rx,
        unsigned char ry,
        unsigned char lx,
        unsigned char ly)
    {
        if (port >= 2u || subport >= 4u) return;
        controller_buttons_state[port][subport] = value & 0xffffu;
        controller_analog_state[port][subport][0] = rx;
        controller_analog_state[port][subport][1] = ry;
        controller_analog_state[port][subport][2] = lx;
        controller_analog_state[port][subport][3] = ly;
        if (port == 0u && subport == 0u) buttons = value & 0xffffu;
    }

    void set_mouse_state(
        unsigned port,
        unsigned subport,
        unsigned buttons_value,
        signed char delta_x,
        signed char delta_y)
    {
        if (port >= 2u || subport >= 4u) return;
        mouse_buttons_state[port][subport] =
            static_cast<unsigned char>(buttons_value);
        mouse_delta_x_state[port][subport] = delta_x;
        mouse_delta_y_state[port][subport] = delta_y;
    }

    void configure_pad(
        unsigned port,
        PadDevice value,
        unsigned subport = 0xffffffffu)
    {
        if (port >= 2u) return;
        if (subport == 0xffffffffu) {
            controller_device_state[port] = value;
            return;
        }
        if (controller_device_state[port] == PadDevice::Multitap) {
            if (subport < 4u)
                multitap_device_state[port][subport] = value;
        }
    }

    void attach_card(
        unsigned slot,
        unsigned char* data,
        bool present,
        bool writable = true)
    {
        if (slot >= 2u) return;
        card_data[slot] = data;
        card_present[slot] = present && data != nullptr;
        card_writable[slot] = card_present[slot] && writable;
        card_state[slot] = CardState::Idle;
        card_flag[slot] = 8u;
    }

    bool take_card_dirty(unsigned slot)
    {
        if (slot >= 2u) return false;
        const bool dirty = card_dirty[slot];
        card_dirty[slot] = false;
        return dirty;
    }

    unsigned take_card_completion(unsigned slot)
    {
        if (slot >= 2u ||
            card_operation_delay[slot] ||
            card_operation_spec[slot] == 0u) {
            return 0u;
        }
        const unsigned spec = card_operation_spec[slot];
        card_operation_spec[slot] = 0u;
        return spec;
    }

    unsigned bios_init(unsigned pad_enable)
    {
        const unsigned previous = card_bios_initialized ? 1u : 0u;
        (void)pad_enable;
        card_bios_initialized = true;
        card_bios_status[0] = card_bios_status[1] = 1u;
        card_allow_new = false;
        control = 0u;
        return previous;
    }

    unsigned bios_start()
    {
        card_bios_started = true;
        control |= 0x0003u;
        return 1u;
    }

    unsigned bios_stop()
    {
        card_bios_started = false;
        control &= ~0x0003u;
        reset();
        return 1u;
    }

    unsigned bios_port(unsigned device) const
    {
        return (device >> 4u) & 1u;
    }

    int bios_info(unsigned device)
    {
        const unsigned slot = bios_port(device);
        if (!card_bios_started || card_bios_status[slot] != 1u) return 0;
        card_bios_status[slot] = 8u;
        card_operation_delay[slot] = 450u;
        card_operation_spec[slot] = !card_present[slot]
            ? 0x0100u
            : (card_flag[slot] & 4u) != 0u
                ? 0x8000u
                : (card_flag[slot] & 8u) != 0u && !card_allow_new
                    ? 0x2000u : 0x0004u;
        return 1;
    }

    int bios_read(
        unsigned device,
        unsigned sector,
        unsigned char* destination,
        size_t size)
    {
        const unsigned slot = bios_port(device);
        if (!card_bios_started ||
            card_bios_status[slot] != 1u ||
            sector >= 1024u ||
            destination == nullptr ||
            size < 128u ||
            !card_present[slot] ||
            !card_data[slot]) {
            return 0;
        }
        for (unsigned i = 0u; i < 128u; ++i) {
            destination[i] = card_data[slot][sector * 128u + i];
        }
        card_bios_status[slot] = 2u;
        card_operation_delay[slot] = 450u;
        card_operation_spec[slot] =
            (card_flag[slot] & 8u) != 0u && !card_allow_new
                ? 0x2000u : 0x0004u;
        return 1;
    }

    int bios_write(
        unsigned device,
        unsigned sector,
        const unsigned char* source,
        size_t size)
    {
        const unsigned slot = bios_port(device);
        if (!card_bios_started ||
            card_bios_status[slot] != 1u ||
            sector >= 1024u ||
            source == nullptr ||
            size < 128u ||
            !card_present[slot] ||
            !card_writable[slot] ||
            !card_data[slot]) {
            return 0;
        }
        bool changed = false;
        for (unsigned i = 0u; i < 128u; ++i) {
            const size_t offset = sector * 128u + i;
            if (card_data[slot][offset] != source[i]) changed = true;
            card_data[slot][offset] = source[i];
        }
        card_dirty[slot] = card_dirty[slot] || changed;
        card_flag[slot] = 0u;
        card_bios_status[slot] = 4u;
        card_operation_delay[slot] = 450u;
        card_operation_spec[slot] = 0x0004u;
        return 1;
    }

    void bios_allow_new()
    {
        card_allow_new = true;
    }

    unsigned bios_status(unsigned slot) const
    {
        return slot < 2u ? card_bios_status[slot] : 0x11u;
    }

    unsigned bios_wait(unsigned slot)
    {
        if (slot >= 2u) return 0x11u;
        if (card_operation_delay[slot]) {
            card_operation_delay[slot] = 0u;
            card_bios_status[slot] = 1u;
            card_allow_new = false;
        }
        return card_bios_status[slot];
    }

    unsigned selected_slot() const
    {
        return (control & 0x2000u) != 0u ? 1u : 0u;
    }

    void set_interrupt()
    {
        ack_delay_cycles =
            device == Device::MemoryCard ? 170u : 450u;
        if (ack_delay_cycles == 0u) {
            acknowledged = true;
            irq_pending = (control & 0x1000u) != 0u;
        }
    }

    unsigned read(unsigned address)
    {
        if (address == 0x1f801040u) {
            const unsigned value = receive_pending ? received : 0xffu;
            receive_pending = false;
            return value;
        }
        if (address == 0x1f801044u) {
            unsigned status = 0x1u;
            if (!transmitting) status |= 0x4u;
            if (receive_pending) status |= 0x2u;
            if (acknowledged) status |= 0x80u;
            if (irq_pending) status |= 0x200u;
            acknowledged = false;
            return status;
        }
        if (address == 0x1f801048u) return mode;
        if (address == 0x1f80104au) return control & 0x3f2fu;
        if (address == 0x1f80104eu) return baud;
        return 0u;
    }

    unsigned tick(unsigned cycles, unsigned& interrupt_status)
    {
        for (unsigned slot = 0u; slot < 2u; ++slot) {
            if (!card_operation_delay[slot]) continue;
            const unsigned elapsed =
                cycles < card_operation_delay[slot]
                    ? cycles : card_operation_delay[slot];
            card_operation_delay[slot] -= elapsed;
            if (card_operation_delay[slot] == 0u) {
                card_bios_status[slot] = 1u;
                card_allow_new = false;
            }
        }
        if (!ack_delay_cycles) return 0u;
        const unsigned elapsed =
            cycles < ack_delay_cycles ? cycles : ack_delay_cycles;
        ack_delay_cycles -= elapsed;
        if (ack_delay_cycles) return 0u;
        transmitting = false;
        acknowledged = true;
        if ((control & 0x1000u) != 0u) {
            irq_pending = true;
            interrupt_status |= 0x80u;
            return 1u;
        }
        return 0u;
    }

    unsigned controller_id(PadDevice type) const
    {
        return type == PadDevice::Analog ? 0x73u :
            type == PadDevice::Mouse ? 0x12u : 0x41u;
    }

    unsigned controller_response(
        unsigned port,
        unsigned subport,
        PadDevice type,
        unsigned step)
    {
        if (step == 0u) return 0xffu;
        if (step == 1u) return controller_id(type);
        if (step == 2u) return 0x5au;
        if (type == PadDevice::Mouse) {
            if (step == 3u) return 0xffu;
            if (step == 4u) return mouse_buttons_state[port][subport];
            if (step == 5u)
                return static_cast<unsigned char>(
                    mouse_delta_x_state[port][subport]);
            if (step == 6u)
                return static_cast<unsigned char>(
                    mouse_delta_y_state[port][subport]);
            return 0xffu;
        }
        const unsigned buttons_value =
            controller_buttons_state[port][subport];
        if (step == 3u) return buttons_value & 0xffu;
        if (step == 4u) return (buttons_value >> 8u) & 0xffu;
        if (type == PadDevice::Analog && step >= 5u && step <= 8u)
            return controller_analog_state[port][subport][step - 5u];
        return 0xffu;
    }

    bool controller_transfer(
        unsigned port,
        unsigned subport,
        PadDevice type,
        unsigned byte)
    {
        bool ack = true;
        if (controller_step == 0u && byte == 1u) {
            controller_command = 0u;
            received = 0xffu;
            controller_step = 1u;
        } else if (controller_step == 1u) {
            controller_command = byte;
            received = controller_id(type);
            controller_step = 2u;
        } else if (controller_step == 2u) {
            received = 0x5au;
            controller_step = 3u;
        } else {
            received = controller_response(
                port, subport, type, controller_step);
            if (controller_command == 0x43u) {
                received = 0u;
                if (controller_step == 3u)
                    controller_config = byte != 0u ? 1u : 0u;
            } else if (controller_command == 0x44u) {
                received = 0u;
                if (controller_step == 3u)
                    controller_motor_small[port][subport] =
                        static_cast<unsigned char>(byte);
                else if (controller_step == 4u)
                    controller_motor_large[port][subport] =
                        static_cast<unsigned char>(byte);
            } else if (controller_command == 0x45u) {
                received = controller_step == 3u
                    ? 1u
                    : controller_step == 4u
                        ? 2u : controller_response(
                            port, subport, type, controller_step);
            }
            ++controller_step;
            const unsigned last_step =
                controller_command == 0x42u
                    ? (type == PadDevice::Analog ? 9u :
                       type == PadDevice::Mouse ? 7u : 5u)
                    : 5u;
            if (controller_step >= last_step) {
                controller_step = 0u;
                device = Device::None;
            }
        }
        return ack;
    }

    bool multitap_transfer(unsigned port, unsigned byte)
    {
        if (controller_step == 0u) {
            if (byte != 1u) return false;
            received = 0xffu;
            controller_step = 1u;
            return true;
        }
        if (controller_step == 1u) {
            received = 0x80u;
            controller_step = 2u;
            return true;
        }
        if (controller_step == 2u) {
            received = 0x5au;
            controller_step = 3u;
            return true;
        }
        const unsigned offset = controller_step - 3u;
        const unsigned subport = offset / 8u;
        const unsigned step = offset % 8u;
        const PadDevice type = multitap_device_state[port][subport];
        received = controller_response(port, subport, type, step + 1u);
        ++controller_step;
        if (controller_step >= 35u) {
            controller_step = 0u;
            device = Device::None;
        }
        return true;
    }

    bool memory_card_transfer(unsigned slot, unsigned byte)
    {
        if (!card_present[slot] || !card_data[slot]) {
            card_state[slot] = CardState::Idle;
            received = 0xffu;
            return false;
        }
        CardState& state = card_state[slot];
        bool ack = true;
        if (state == CardState::Idle) {
            if (byte != 0x81u) {
                received = 0xffu;
                return false;
            }
            received = 0xffu;
            state = CardState::Command;
            return true;
        }
        if (state == CardState::Command) {
            card_command[slot] = byte;
            received = card_flag[slot];
            if (byte != 0x52u && byte != 0x53u && byte != 0x57u) {
                state = CardState::Idle;
                ack = false;
            } else if (byte == 0x53u) {
                received = card_flag[slot];
                card_offset[slot] = 0u;
                state = CardState::AddressMsb;
                card_command[slot] = 0x53u;
            } else {
                state = CardState::Id1;
            }
            return ack;
        }
        if (card_command[slot] == 0x53u) {
            static constexpr unsigned char id[] = {
                0x5au, 0x5du, 0x5cu, 0x5du, 0x04u, 0x00u, 0x00u, 0x80u,
            };
            const unsigned step = card_offset[slot]++;
            received = step < sizeof(id) ? id[step] : 0x80u;
            ack = step < sizeof(id) - 1u;
            if (!ack) state = CardState::Idle;
            return ack;
        }
        if (state == CardState::Id1) {
            received = 0x5au;
            state = CardState::Id2;
            return true;
        }
        if (state == CardState::Id2) {
            received = 0x5du;
            state = CardState::AddressMsb;
            return true;
        }
        if (state == CardState::AddressMsb) {
            card_sector_msb[slot] = byte;
            received = 0u;
            state = CardState::AddressLsb;
            return true;
        }
        if (state == CardState::AddressLsb) {
            card_sector_lsb[slot] = byte;
            received = card_sector_msb[slot];
            state = CardState::TransferAck1;
            return true;
        }
        if (state == CardState::TransferAck1) {
            received = 0x5cu;
            state = CardState::TransferAck2;
            return true;
        }
        if (state == CardState::TransferAck2) {
            received = 0x5du;
            state = CardState::ConfirmMsb;
            return true;
        }
        const unsigned sector =
            (card_sector_msb[slot] << 8u) | card_sector_lsb[slot];
        if (state == CardState::ConfirmMsb) {
            received = card_sector_msb[slot];
            if (sector >= 1024u) received = 0xffu;
            state = CardState::ConfirmLsb;
            return true;
        }
        if (state == CardState::ConfirmLsb) {
            received = sector < 1024u ? card_sector_lsb[slot] : 0xffu;
            if (sector >= 1024u) {
                state = card_command[slot] == 0x57u
                    ? CardState::Data : CardState::End;
                if (card_command[slot] == 0x52u) {
                    state = CardState::Idle;
                    return false;
                }
                return true;
            }
            card_offset[slot] = 0u;
            card_checksum[slot] =
                card_sector_msb[slot] ^ card_sector_lsb[slot];
            if (card_command[slot] == 0x52u) {
                state = CardState::Data;
            } else {
                state = CardState::Data;
            }
            return true;
        }
        if (state == CardState::Data) {
            if (sector >= 1024u) {
                received = 0xffu;
                card_offset[slot] = 128u;
            } else if (card_command[slot] == 0x52u) {
                const unsigned char value =
                    card_data[slot][sector * 128u + card_offset[slot]];
                received = value;
                card_checksum[slot] ^= value;
            } else {
                card_write_buffer[slot][card_offset[slot]] =
                    static_cast<unsigned char>(byte);
                card_checksum[slot] ^= byte;
                received = static_cast<unsigned char>(byte);
            }
            ++card_offset[slot];
            if (card_offset[slot] >= 128u) {
                state = CardState::Checksum;
            }
            return true;
        }
        if (state == CardState::Checksum) {
            if (card_command[slot] == 0x52u) {
                received = card_checksum[slot];
            } else {
                received = static_cast<unsigned char>(byte);
                card_checksum[slot] ^=
                    static_cast<unsigned char>(byte);
            }
            state = card_command[slot] == 0x52u
                ? CardState::End : CardState::WriteAck1;
            return true;
        }
        if (state == CardState::WriteAck1) {
            received = 0x5cu;
            state = CardState::WriteAck2;
            return true;
        }
        if (state == CardState::WriteAck2) {
            received = 0x5du;
            state = CardState::End;
            return true;
        }
        if (state == CardState::End) {
            if (card_command[slot] == 0x52u) {
                received = 0x47u;
            } else if (sector >= 1024u) {
                received = 0xffu;
            } else if (card_checksum[slot] != 0u ||
                       !card_writable[slot]) {
                if (!card_writable[slot]) card_flag[slot] |= 4u;
                received = 0x4eu;
            } else {
                for (unsigned i = 0u; i < 128u; ++i) {
                    const size_t offset = sector * 128u + i;
                    if (card_data[slot][offset] != card_write_buffer[slot][i]) {
                        card_data[slot][offset] = card_write_buffer[slot][i];
                        card_dirty[slot] = true;
                    }
                }
                card_flag[slot] = 0u;
                received = 0x47u;
            }
            state = CardState::Idle;
            return false;
        }
        return false;
    }

    int write(unsigned address, unsigned value)
    {
        if (address == 0x1f801040u) {
            const unsigned byte = value & 0xffu;
            bool ack = false;
            if ((control & 0x0003u) != 0x0003u) {
                received = 0xffu;
                receive_pending = true;
                return 0;
            }
            if (device == Device::None) {
                if (byte == 0x01u) {
                    const PadDevice pad =
                        controller_device_state[selected_slot()];
                    device = pad == PadDevice::Multitap
                        ? Device::Multitap
                        : pad == PadDevice::Mouse
                            ? Device::Mouse
                            : Device::Controller;
                    controller_step = 0u;
                } else if (byte == 0x81u) {
                    device = Device::MemoryCard;
                }
            }
            if (device == Device::Controller ||
                device == Device::Mouse) {
                const unsigned port = selected_slot();
                ack = controller_transfer(
                    port,
                    0u,
                    controller_device_state[port],
                    byte);
            } else if (device == Device::Multitap) {
                ack = multitap_transfer(selected_slot(), byte);
            } else if (device == Device::MemoryCard) {
                ack = memory_card_transfer(selected_slot(), byte);
            } else {
                received = 0xffu;
            }
            receive_pending = true;
            transmitting = true;
            acknowledged = false;
            irq_pending = (control & 0x0c00u) != 0u;
            if (ack) set_interrupt();
            else transmitting = false;
            return 0;
        }
        if (address == 0x1f801048u) {
            mode = value & 0xffffu;
            return 0;
        }
        if (address == 0x1f80104au) {
            control = value & 0xffffu;
            if ((control & 0x0040u) != 0u) {
                reset();
                return 0;
            }
            if ((control & 0x0010u) != 0u) {
                acknowledged = false;
                irq_pending = false;
            }
            if ((control & 0x0002u) == 0u) {
                device = Device::None;
                card_state[0] = card_state[1] = CardState::Idle;
            }
            return 0;
        }
        if (address == 0x1f80104eu) {
            baud = value & 0xffffu;
            return 0;
        }
        return 17;
    }
};

}
#endif
