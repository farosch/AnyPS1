#ifndef ANYPS1_BIOS_EVENT_RUNTIME_H
#define ANYPS1_BIOS_EVENT_RUNTIME_H

#include <stdint.h>

namespace anyps1 {

struct BiosEventRuntime {
    struct Entry {
        uint32_t event_class = 0u;
        uint32_t spec = 0u;
        uint32_t mode = 0u;
        uint32_t callback = 0u;
        bool open = false;
        bool enabled = false;
        bool delivered = false;
    };

    Entry entries[32]{};

    uint32_t open_event(
        uint32_t event_class,
        uint32_t spec,
        uint32_t mode,
        uint32_t callback)
    {
        for (uint32_t handle = 1u; handle <= 32u; ++handle) {
            Entry& entry = entries[handle - 1u];
            if (entry.open) continue;
            entry = {};
            entry.event_class = event_class;
            entry.spec = spec;
            entry.mode = mode;
            entry.callback = callback;
            entry.open = true;
            return handle;
        }
        return 0xffffffffu;
    }

    uint32_t close_event(uint32_t handle)
    {
        if (handle == 0u || handle > 32u) return 0u;
        entries[handle - 1u] = {};
        return 1u;
    }

    uint32_t enable_event(uint32_t handle)
    {
        if (handle == 0u || handle > 32u) return 0u;
        Entry& entry = entries[handle - 1u];
        if (!entry.open) return 0u;
        entry.enabled = true;
        return 1u;
    }

    uint32_t disable_event(uint32_t handle)
    {
        if (handle == 0u || handle > 32u) return 0u;
        Entry& entry = entries[handle - 1u];
        if (!entry.open) return 0u;
        entry.enabled = false;
        entry.delivered = false;
        return 1u;
    }

    uint32_t test_event(uint32_t handle)
    {
        if (handle == 0u || handle > 32u) return 0u;
        Entry& entry = entries[handle - 1u];
        if (!entry.open || !entry.enabled || !entry.delivered) return 0u;
        entry.delivered = false;
        return 1u;
    }

    uint32_t deliver_event(uint32_t event_class, uint32_t spec)
    {
        uint32_t delivered = 0u;
        for (Entry& entry : entries) {
            if (!entry.open || !entry.enabled ||
                entry.event_class != event_class ||
                entry.spec != spec) {
                continue;
            }
            entry.delivered = true;
            ++delivered;
        }
        return delivered ? 1u : 0u;
    }

    uint32_t undeliver_event(uint32_t event_class, uint32_t spec)
    {
        uint32_t changed = 0u;
        for (Entry& entry : entries) {
            if (!entry.open || !entry.delivered ||
                entry.event_class != event_class ||
                entry.spec != spec) {
                continue;
            }
            entry.delivered = false;
            ++changed;
        }
        return changed ? 1u : 0u;
    }
};

}

#endif
