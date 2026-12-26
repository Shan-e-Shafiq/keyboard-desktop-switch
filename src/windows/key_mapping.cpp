// SPDX-License-Identifier: MIT
#include "windows/key_mapping.h"

namespace kds::windows {
namespace {

bool is_shift_vk(std::uint32_t v) noexcept {
    return v == 0x10 || v == 0xA0 || v == 0xA1;  // VK_SHIFT, VK_LSHIFT, VK_RSHIFT
}

// Keys whose scan code carries the E0 prefix on a standard keyboard.
bool is_extended_vk(VirtualKey v) noexcept {
    switch (v) {
        case 0x2C:  // VK_SNAPSHOT
        case 0x2D:  // VK_INSERT
        case 0x2E:  // VK_DELETE
        case vk::kLWin:
        case 0x5C:  // VK_RWIN
        case 0x5D:  // VK_APPS
        case 0x6F:  // VK_DIVIDE
        case 0x90:  // VK_NUMLOCK
        case vk::kRControl:
        case vk::kRMenu:
            return true;
        default:
            return v >= 0x21 && v <= 0x28;  // VK_PRIOR, VK_NEXT, VK_END, VK_HOME and the arrows
    }
}

}  // namespace

std::optional<KeyCode> physical_key_code(const HookEvent& e) noexcept {
    if (e.vk_code == 0xE7 || e.vk_code == 0 || e.vk_code > 0xFF) {
        return std::nullopt;  // VK_PACKET carries Unicode text from SendInput, never a physical key
    }
    if (e.scan_code > 0xFF) {
        // Driver-generated companions such as the left Control that layouts with AltGr synthesise
        // (reported with scan code 0x21D). They follow the real key's events by themselves.
        return std::nullopt;
    }
    const bool extended = (e.flags & llkhf::kExtended) != 0;
    if (extended && is_shift_vk(e.vk_code)) {
        // "Fake shifts" (E0 2A / E0 AA) that keyboards wrap around navigation keys when NumLock is
        // on. They are part of another key's sequence, not a Shift press.
        return std::nullopt;
    }
    if (e.scan_code == 0) {
        return static_cast<KeyCode>(0x400 | e.vk_code);
    }
    return static_cast<KeyCode>(e.scan_code | (extended ? 0x100u : 0u));
}

std::optional<KeyEvent> to_key_event(const HookEvent& e) noexcept {
    if (e.extra_info == kInjectedEventMarker || (e.flags & (llkhf::kInjected | llkhf::kLowerIlInjected)) != 0) {
        return std::nullopt;
    }
    const std::optional<KeyCode> code = physical_key_code(e);
    if (!code) {
        return std::nullopt;
    }
    return KeyEvent{*code, static_cast<VirtualKey>(e.vk_code),
                    (e.flags & llkhf::kUp) != 0 ? KeyAction::Up : KeyAction::Down};
}

InjectionSpec injection_for(const KeyStroke& stroke) noexcept {
    const bool has_scan = stroke.code != 0 && stroke.code < 0x400;  // 0x400 | vk: see KeyCode
    InjectionSpec spec;
    spec.vk = stroke.vk;
    spec.scan = has_scan ? static_cast<std::uint16_t>(stroke.code & 0xFF) : std::uint16_t{0};
    if (has_scan ? (stroke.code & 0x100) != 0 : is_extended_vk(stroke.vk)) {
        spec.flags |= keyeventf::kExtendedKey;
    }
    if (stroke.action == KeyAction::Up) {
        spec.flags |= keyeventf::kKeyUp;
    }
    return spec;
}

}  // namespace kds::windows
