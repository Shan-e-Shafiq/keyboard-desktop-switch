// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

#include "desktop_switch/keyboard_io.h"

namespace kds::windows {

// Injects key events with SendInput, stamped with kInjectedEventMarker so the hook ignores them.
//
// Called from inside the hook procedure: SendInput re-enters it with the injected events before
// returning, and the caller decides the fate of the original event from the result.
class WinKeyboardOutput final : public IKeyboardOutput {
public:
    std::size_t emit(std::span<const KeyStroke> strokes) override;

    // Releases Ctrl, Alt and Win keys that are logically down, for example because an agent was killed
    // while it held them. For agent start, before the hook is installed.
    void release_modifiers();

    // Dry run: nothing is sent and everything is reported as delivered.
    void set_dry_run(bool dry_run) noexcept { dry_run_ = dry_run; }

private:
    bool dry_run_ = false;
    std::uint64_t failures_ = 0;
};

}  // namespace kds::windows
