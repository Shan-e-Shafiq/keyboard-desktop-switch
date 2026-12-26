// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "common/logging.h"

namespace kds {

enum class Command {
    Run,        // remap in the foreground
    Start,
    Stop,
    Restart,
    Reload,
    Status,
    Install,    // register the background service for the installed binary
    Uninstall,
    Config,     // show the compiled-in remap table
    Version,
    Help,
    // Internals, launched by the service control manager and the service respectively.
    WindowsService,
    WindowsAgent,
};

struct CliOptions {
    Command command = Command::Help;
    std::optional<LogLevel> log_level;          // --log-level (run)
    bool purge = false;                         // --purge (uninstall)
    bool dry_run = false;                       // --dry-run (run): observe only, never block or inject
    std::optional<std::uint64_t> stop_event;    // --stop-event (agent, inherited handle value)
    std::optional<std::uint64_t> reload_event;  // --reload-event (agent, inherited handle value)
};

struct CliParseResult {
    std::optional<CliOptions> options;
    std::string error;
};

[[nodiscard]] CliParseResult parse_command_line(std::span<const std::string_view> args);
[[nodiscard]] std::string usage_text();

}  // namespace kds
