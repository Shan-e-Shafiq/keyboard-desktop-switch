// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>

namespace kds {

// Identity of a *physical* key: hardware scan code with the E0 prefix folded into bit 8, or
// 0x400 | virtual-key for the rare events without a scan code (see windows/key_mapping.h).
using KeyCode = std::uint16_t;
inline constexpr std::size_t kKeyCodeLimit = 0x500;

// Windows virtual-key code. The remap table is written in these.
using VirtualKey = std::uint8_t;

// Mirrors <winuser.h>; windows/keyboard_interceptor.cpp static_asserts that they match.
namespace vk {
inline constexpr VirtualKey kTab = 0x09;
inline constexpr VirtualKey kLeft = 0x25;
inline constexpr VirtualKey kRight = 0x27;
inline constexpr VirtualKey kLWin = 0x5B;
inline constexpr VirtualKey kF2 = 0x71;
inline constexpr VirtualKey kLControl = 0xA2;
inline constexpr VirtualKey kRControl = 0xA3;
inline constexpr VirtualKey kLMenu = 0xA4;  // Left Alt
inline constexpr VirtualKey kRMenu = 0xA5;  // Right Alt
}  // namespace vk

enum class KeyAction : std::uint8_t {
    Down,  // press, or auto-repeat: low-level hooks do not tell them apart, the engine does
    Up,
};

// One event from a physical keyboard, before any remapping.
struct KeyEvent {
    KeyCode code = 0;
    VirtualKey vk = 0;
    KeyAction action = KeyAction::Down;

    friend constexpr bool operator==(const KeyEvent&, const KeyEvent&) noexcept = default;
};

// One event to inject. `code` is only set when reproducing a physical key; 0 lets the adapter
// derive the scan code from `vk`.
struct KeyStroke {
    VirtualKey vk = 0;
    KeyAction action = KeyAction::Down;
    KeyCode code = 0;

    friend constexpr bool operator==(const KeyStroke&, const KeyStroke&) noexcept = default;
};

}  // namespace kds
