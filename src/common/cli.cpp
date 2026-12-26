// SPDX-License-Identifier: MIT
#include "common/cli.h"

#include <charconv>
#include <system_error>

#include "kds/build_info.h"

namespace kds {
namespace {

struct CommandName {
    std::string_view name;
    Command command;
};

constexpr CommandName kCommands[] = {
    {"run", Command::Run},
    {"start", Command::Start},
    {"stop", Command::Stop},
    {"restart", Command::Restart},
    {"reload", Command::Reload},
    {"status", Command::Status},
    {"install", Command::Install},
    {"uninstall", Command::Uninstall},
    {"config", Command::Config},
    {"version", Command::Version},
    {"--version", Command::Version},
    {"-V", Command::Version},
    {"help", Command::Help},
    {"--help", Command::Help},
    {"-h", Command::Help},
    {"windows-service", Command::WindowsService},
    {"windows-agent", Command::WindowsAgent},
};

}  // namespace

CliParseResult parse_command_line(std::span<const std::string_view> args) {
    CliParseResult result;
    CliOptions options;
    if (args.empty()) {
        options.command = Command::Help;
        result.options = options;
        return result;
    }

    bool found = false;
    for (const CommandName& c : kCommands) {
        if (args[0] == c.name) {
            options.command = c.command;
            found = true;
            break;
        }
    }
    if (!found) {
        result.error = "unknown command '" + std::string(args[0]) + "'";
        return result;
    }

    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        auto value_of = [&](std::string_view flag) -> std::optional<std::string_view> {
            if (arg.size() > flag.size() && arg.substr(0, flag.size()) == flag && arg[flag.size()] == '=') {
                return arg.substr(flag.size() + 1);
            }
            if (arg == flag && i + 1 < args.size()) {
                return args[++i];
            }
            return std::nullopt;
        };

        if (arg == "--log-level" || arg.starts_with("--log-level=")) {
            const auto value = value_of("--log-level");
            if (options.command != Command::Run && options.command != Command::WindowsAgent) {
                result.error = "--log-level is only accepted by 'run'";
                return result;
            }
            const auto level = value ? parse_log_level(*value) : std::nullopt;
            if (!level) {
                result.error = "--log-level requires one of: error, warning, info, debug";
                return result;
            }
            options.log_level = level;
        } else if (arg == "--dry-run") {
            if (options.command != Command::Run) {
                result.error = "--dry-run is only accepted by 'run'";
                return result;
            }
            options.dry_run = true;
        } else if (arg == "--purge") {
            if (options.command != Command::Uninstall) {
                result.error = "--purge is only accepted by 'uninstall'";
                return result;
            }
            options.purge = true;
        } else if (arg == "--stop-event" || arg.starts_with("--stop-event=") || arg == "--reload-event" ||
                   arg.starts_with("--reload-event=")) {
            const bool stop = arg.starts_with("--stop-event");
            const std::string_view value = value_of(stop ? "--stop-event" : "--reload-event").value_or("");
            std::uint64_t handle = 0;
            const char* const end = value.data() + value.size();
            const auto [parsed_to, ec] = std::from_chars(value.data(), end, handle);
            if (options.command != Command::WindowsAgent || ec != std::errc() || parsed_to != end) {
                result.error = stop ? "invalid --stop-event" : "invalid --reload-event";
                return result;
            }
            (stop ? options.stop_event : options.reload_event) = handle;
        } else {
            result.error = "unexpected argument '" + std::string(arg) + "'";
            return result;
        }
    }
    result.options = options;
    return result;
}

std::string usage_text() {
    std::string text = build::kProgramName;
    text += ' ';
    text += build::kVersion;
    text += R"( - Ctrl/Alt swap, and Ctrl+Left/Right to switch virtual desktops

Usage: keyboard-desktop-switch <command> [options]

Service commands (all but status need an elevated terminal):
  status              Show whether the remapper is running and what it has done
  start               Start the background service (it also starts automatically at boot)
  stop                Stop the background service until the next boot or `start`
  restart             Restart the background service
  reload              Reset the remapper's key state without restarting it
  install             Register the background service for this binary (install.ps1 does this)
  uninstall [--purge] Stop and remove the service and this binary; --purge also removes the logs

Other commands:
  config              Show the compiled-in mappings
  run [--log-level LEVEL] [--dry-run]
                      Run the remapper in the foreground. --dry-run only observes and counts;
                      nothing is blocked or injected. LEVEL: error, warning, info or debug
  version             Print the version
  help                Show this help

The mappings are compiled in. To change one, edit src/core/keymap.cpp, rebuild and reinstall.
Keystrokes are processed in memory only. Nothing you type is logged, stored or sent anywhere.
)";
    return text;
}

}  // namespace kds
