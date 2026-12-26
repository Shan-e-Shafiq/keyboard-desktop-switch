// SPDX-License-Identifier: MIT
//
// Fake keyboard for exercising the remap engine end-to-end without hardware: tests press physical
// keys, a recording output stands in for SendInput (and can be told to fail), and `os_down` is the
// key state applications would see.
#pragma once

#include <algorithm>
#include <bitset>
#include <cstddef>
#include <ostream>
#include <span>
#include <string>
#include <utility>

#include "desktop_switch/remap_engine.h"

namespace kds {
inline std::ostream& operator<<(std::ostream& os, Decision d) {
    return os << (d == Decision::Pass ? "Pass" : "Suppress");
}
inline std::ostream& operator<<(std::ostream& os, KeyAction a) { return os << (a == KeyAction::Down ? "Down" : "Up"); }
}  // namespace kds

namespace kds::testing {

struct PhysicalKey {
    KeyCode code = 0;
    VirtualKey vk = 0;
};

namespace key {
inline constexpr PhysicalKey kLCtrl{0x1D, vk::kLControl};
inline constexpr PhysicalKey kRCtrl{0x11D, vk::kRControl};
inline constexpr PhysicalKey kLAlt{0x38, vk::kLMenu};
inline constexpr PhysicalKey kRAlt{0x138, vk::kRMenu};
inline constexpr PhysicalKey kLeft{0x14B, vk::kLeft};
inline constexpr PhysicalKey kRight{0x14D, vk::kRight};
inline constexpr PhysicalKey kNumpadLeft{0x4B, vk::kLeft};  // NumLock off
inline constexpr PhysicalKey kF2{0x3C, vk::kF2};
inline constexpr PhysicalKey kTab{0x0F, vk::kTab};
inline constexpr PhysicalKey kLWin{0x15B, vk::kLWin};
inline constexpr PhysicalKey kShift{0x2A, 0xA0};
inline constexpr PhysicalKey kA{0x1E, 'A'};
}  // namespace key

class FakeKeyboard final : public IKeyboardOutput {
public:
    static constexpr std::size_t kUnlimited = static_cast<std::size_t>(-1);

    explicit FakeKeyboard(const RemapTable& table = keymap()) : engine(table, *this) {}

    std::size_t emit(std::span<const KeyStroke> strokes) override {
        const std::size_t delivered = std::min(deliver_only, strokes.size());
        separate();
        transcript_ += '[';
        for (std::size_t i = 0; i < strokes.size(); ++i) {
            if (i != 0) {
                transcript_ += ' ';
            }
            if (i == delivered) {
                transcript_ += "| ";
            }
            append(strokes[i]);
            if (i < delivered) {
                deliver(strokes[i]);
            }
        }
        transcript_ += ']';
        return delivered;
    }

    Decision press(PhysicalKey k) { return send({k.code, k.vk, KeyAction::Down}); }  // also auto-repeat
    Decision release(PhysicalKey k) { return send({k.code, k.vk, KeyAction::Up}); }

    Decision send(const KeyEvent& event) {
        const Decision decision = engine.on_key_event(event);
        if (decision == Decision::Pass) {
            separate();
            append({event.vk, event.action});
            os_down[event.vk] = event.action == KeyAction::Down;
        }
        return decision;
    }

    // What happened since the last call. "[LAlt+ Tab+]" is one injected batch, "Tab+" outside
    // brackets an original event that passed. "#" marks a re-injected physical key, "|" the point
    // where a failing injection stopped.
    std::string take() { return std::exchange(transcript_, {}); }

    RemapEngine engine;
    std::size_t deliver_only = kUnlimited;  // strokes accepted per batch
    std::bitset<256> os_down;               // passed and injected events together
    std::bitset<256> ours_down;             // injected by the engine, without re-injected physical keys
    KeyCode reinjected = 0;                 // code of the last re-injected physical key
    int unbalanced = 0;                     // injected key-ups without a key-down
    int alt_during_switch = 0;              // chord arrows that applications saw together with Alt

private:
    void deliver(const KeyStroke& stroke) {
        const bool down = stroke.action == KeyAction::Down;
        if (stroke.code == 0) {
            if (!down && !ours_down[stroke.vk]) {
                ++unbalanced;
            }
            if (down && (stroke.vk == vk::kLeft || stroke.vk == vk::kRight) &&
                (os_down[vk::kLMenu] || os_down[vk::kRMenu])) {
                ++alt_during_switch;
            }
            ours_down[stroke.vk] = down;
        } else {
            reinjected = stroke.code;
        }
        os_down[stroke.vk] = down;
    }

    void separate() {
        if (!transcript_.empty()) {
            transcript_ += ' ';
        }
    }

    void append(const KeyStroke& stroke) {
        if (stroke.code != 0) {
            transcript_ += '#';
        }
        switch (stroke.vk) {
            case vk::kLControl: transcript_ += "LCtrl"; break;
            case vk::kRControl: transcript_ += "RCtrl"; break;
            case vk::kLMenu: transcript_ += "LAlt"; break;
            case vk::kRMenu: transcript_ += "RAlt"; break;
            case vk::kLWin: transcript_ += "LWin"; break;
            case vk::kLeft: transcript_ += "Left"; break;
            case vk::kRight: transcript_ += "Right"; break;
            case vk::kTab: transcript_ += "Tab"; break;
            case vk::kF2: transcript_ += "F2"; break;
            case 0xA0: transcript_ += "Shift"; break;
            default: transcript_ += static_cast<char>(stroke.vk); break;
        }
        transcript_ += stroke.action == KeyAction::Down ? '+' : '-';
    }

    std::string transcript_;
};

}  // namespace kds::testing
