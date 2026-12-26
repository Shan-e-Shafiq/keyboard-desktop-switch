// SPDX-License-Identifier: MIT
//
// Pure translation rules between Windows keyboard structures and the core types. Free of
// <windows.h> so they are unit-tested on every platform. Constants mirror <winuser.h>.
#pragma once

#include <cstdint>
#include <optional>

#include "desktop_switch/key_event.h"

namespace kds::windows {

namespace llkhf {
inline constexpr std::uint32_t kExtended = 0x01;
inline constexpr std::uint32_t kLowerIlInjected = 0x02;
inline constexpr std::uint32_t kInjected = 0x10;
inline constexpr std::uint32_t kUp = 0x80;
}  // namespace llkhf

namespace keyeventf {
inline constexpr std::uint32_t kExtendedKey = 0x0001;
inline constexpr std::uint32_t kKeyUp = 0x0002;
}  // namespace keyeventf

// Stamped into dwExtraInfo of everything we inject, so the hook recognises its own events.
inline constexpr std::uintptr_t kInjectedEventMarker = 0x4B43484B;

// The fields of KBDLLHOOKSTRUCT that matter here.
struct HookEvent {
    std::uint32_t vk_code = 0;
    std::uint32_t scan_code = 0;
    std::uint32_t flags = 0;
    std::uintptr_t extra_info = 0;
};

// Identity of the physical key (see KeyCode), or std::nullopt for events that are artefacts of the
// keyboard driver rather than a physical key.
[[nodiscard]] std::optional<KeyCode> physical_key_code(const HookEvent& event) noexcept;

// KeyEvent for a hardware event, or std::nullopt if it must pass through untouched: our own
// injections, any other software input, or not attributable to a physical key.
[[nodiscard]] std::optional<KeyEvent> to_key_event(const HookEvent& event) noexcept;

// Values for a KEYBDINPUT that performs `stroke`. scan is 0 when stroke.code carries no scan code;
// the caller then looks it up with MapVirtualKeyW.
struct InjectionSpec {
    std::uint16_t vk = 0;
    std::uint16_t scan = 0;
    std::uint32_t flags = 0;
};
[[nodiscard]] InjectionSpec injection_for(const KeyStroke& stroke) noexcept;

}  // namespace kds::windows
