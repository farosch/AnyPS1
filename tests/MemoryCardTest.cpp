#include "host/MemoryCard.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

}

int main()
{
    static_assert(
        anyps1::MemoryCardFormat::raw_size == 128u * 1024u,
        "PS1 memory cards are exactly 128 KiB");
    std::array<std::uint8_t, anyps1::MemoryCardFormat::raw_size> card{};
    anyps1::MemoryCardFormat::initialize(card.data());

    require(card[0] == 'M' && card[1] == 'C',
            "memory-card header is not initialized");
    require(card[127u] ==
                anyps1::MemoryCardFormat::block_checksum(card.data()),
            "memory-card header checksum is invalid");
    for (std::size_t frame = 1u; frame < 16u; ++frame) {
        const std::size_t offset =
            frame * anyps1::MemoryCardFormat::block_size;
        require(card[offset] == 0xa0u &&
                    card[offset + 8u] == 0xffu &&
                    card[offset + 9u] == 0xffu,
                "directory-frame initialization changed");
        require(card[offset + 127u] ==
                    anyps1::MemoryCardFormat::block_checksum(
                        card.data() + offset),
                "directory-frame checksum is invalid");
    }
    for (std::size_t frame = 16u; frame < 36u; ++frame) {
        const std::size_t offset =
            frame * anyps1::MemoryCardFormat::block_size;
        require(card[offset] == 0xffu &&
                    card[offset + 1u] == 0xffu &&
                    card[offset + 2u] == 0xffu &&
                    card[offset + 3u] == 0xffu &&
                    card[offset + 8u] == 0xffu &&
                    card[offset + 9u] == 0xffu,
                "allocation-frame initialization changed");
    }
    require(card[36u * 128u] == 0u &&
                card[56u * 128u - 1u] == 0u &&
                card[56u * 128u] == 0xffu,
            "unused and data memory-card regions changed");

    require(anyps1::MemoryCardFormat::open_action(false, 0u) ==
                anyps1::MemoryCardOpenAction::Create,
            "missing cards must be initialized");
    require(anyps1::MemoryCardFormat::open_action(
                    true, anyps1::MemoryCardFormat::raw_size) ==
                anyps1::MemoryCardOpenAction::Load,
            "exact-size cards must load");
    require(anyps1::MemoryCardFormat::open_action(
                    true, anyps1::MemoryCardFormat::raw_size - 1u) ==
                anyps1::MemoryCardOpenAction::RejectSize &&
                anyps1::MemoryCardFormat::open_action(
                    true, anyps1::MemoryCardFormat::raw_size + 1u) ==
                    anyps1::MemoryCardOpenAction::RejectSize,
            "non-128-KiB cards must be rejected");

    anyps1::MemoryCardState state;
    state.begin_open();
    state.opened(false);
    require(state.present &&
                state.save_action() ==
                    anyps1::MemoryCardSaveAction::None,
            "anonymous cards must not be persisted");
    state.opened(true);
    state.set_writable(false);
    require(state.present && !state.writable &&
                !state.mark_dirty() && !state.dirty &&
                state.save_action() ==
                    anyps1::MemoryCardSaveAction::None,
            "read-only cards must not become dirty or save");

    state.begin_open();
    state.opened(true);
    require(state.mark_dirty() && state.dirty &&
                state.save_action() ==
                    anyps1::MemoryCardSaveAction::AtomicReplace,
            "writable changes must request atomic persistence");
    require(state.save_action() ==
                anyps1::MemoryCardSaveAction::AtomicReplace,
            "failed atomic persistence discarded dirty state");
    state.save_completed();
    require(!state.dirty &&
                state.save_action() ==
                    anyps1::MemoryCardSaveAction::None,
            "successful atomic persistence must clear dirty state");
    require(state.mark_dirty(), "dirty state was not restored for close");
    state.close();
    require(!state.present && !state.dirty && !state.save_enabled &&
                !state.writable,
            "closed cards retained persistence state");
    return 0;
}
