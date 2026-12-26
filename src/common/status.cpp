// SPDX-License-Identifier: MIT
#include "common/status.h"

#include <algorithm>
#include <sstream>

namespace kds {
namespace {

std::string format_uptime(std::int64_t seconds) {
    seconds = std::max<std::int64_t>(seconds, 0);  // the wall clock may have been set back
    std::ostringstream out;
    const std::int64_t days = seconds / 86400;
    const std::int64_t hours = (seconds / 3600) % 24;
    const std::int64_t minutes = (seconds / 60) % 60;
    if (days > 0) {
        out << days << "d ";
    }
    if (days > 0 || hours > 0) {
        out << hours << "h ";
    }
    out << minutes << "m";
    return out.str();
}

}  // namespace

std::string describe_status(const AgentStatus& s, std::int64_t now) {
    std::ostringstream out;
    out << "  Agent:              pid " << s.pid << ", up " << format_uptime(now - s.started_at) << '\n'
        << "  Keyboard hook:      " << (s.hook_active ? "active" : "NOT active; see the agent log") << '\n';
    if (s.dry_run) {
        out << "  Dry run:            observing only; nothing is blocked or injected\n";
    }
    out << "  Keys remapped:      " << s.counters.remapped_keys << '\n'
        << "  Desktop switches:   " << s.counters.desktop_switches << '\n'
        << "  Injection failures: " << s.counters.injection_failures << '\n';
    return out.str();
}

}  // namespace kds
