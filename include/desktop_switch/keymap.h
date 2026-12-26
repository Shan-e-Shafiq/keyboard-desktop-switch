// SPDX-License-Identifier: MIT
//
// Types of the compiled-in remap table. The rules themselves are in src/core/keymap.cpp: edit that
// file, rebuild and reinstall to change a mapping. There is no runtime configuration.
#pragma once

#include <array>
#include <span>

#include "desktop_switch/key_event.h"

namespace kds {

// Keys pressed in order and released in reverse order. Unused slots are 0.
using KeyCombo = std::array<VirtualKey, 3>;

// `from` pressed on its own becomes `to`.
struct KeyRemap {
    VirtualKey from = 0;
    KeyCombo to{};
};

// `action` pressed while `modifier` is *physically* held becomes `to`, whose last key is the action
// key. Other held modifiers do not prevent the match (PowerToys exactMatch = false).
struct ChordRemap {
    VirtualKey modifier = 0;
    VirtualKey action = 0;
    KeyCombo to{};
};

struct RemapTable {
    std::span<const KeyRemap> keys;
    std::span<const ChordRemap> chords;
};

[[nodiscard]] const RemapTable& keymap() noexcept;

// true = run the agent with the user's elevated token (administrator accounts only), so remaps also
// work while an elevated window has focus. See docs/platform-windows.md before enabling.
inline constexpr bool kElevatedAgent = false;

}  // namespace kds
