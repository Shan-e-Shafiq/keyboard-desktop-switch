// SPDX-License-Identifier: MIT
#pragma once

#include <windows.h>

#include <optional>

#include "common/logging.h"
#include "common/status.h"

namespace kds::windows {

struct AgentOptions {
    std::optional<LogLevel> log_level;
    HANDLE stop_event = nullptr;    // any waitable the service signals to stop us (inherited); console Ctrl+C otherwise
    HANDLE reload_event = nullptr;  // signalled by the service to reset all state (inherited)
    bool dry_run = false;           // observe and count only; never block or inject anything
};

// Exit codes. The supervisor restarts the agent after a back-off whatever the code, and logs it.
inline constexpr int kAgentExitOk = 0;
inline constexpr int kAgentExitFailure = 1;
inline constexpr int kAgentExitAlreadyRunning = 3;

// Runs the keyboard hook in the current (interactive) session until stopped.
int run_agent(const AgentOptions& options);

// What the agent of this session last published, if there is one and it lets us read it.
[[nodiscard]] std::optional<AgentStatus> read_agent_status();

}  // namespace kds::windows
