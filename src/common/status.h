// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>

#include "desktop_switch/remap_engine.h"

namespace kds {

// What the agent publishes for `status` (through a shared memory section, hence plain data only).
// Limited to operational facts: nothing about which keys were pressed.
struct AgentStatus {
    std::uint32_t pid = 0;
    bool hook_active = false;
    bool dry_run = false;
    std::int64_t started_at = 0;  // Unix time, seconds
    Counters counters;
};

// Multi-line, human-readable rendering for `keyboard-desktop-switch status`.
[[nodiscard]] std::string describe_status(const AgentStatus& status, std::int64_t now);

}  // namespace kds
