// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <vector>

#include "desktop_switch/keyboard_io.h"
#include "desktop_switch/keymap.h"

namespace kds {

struct Counters {
    std::uint64_t remapped_keys = 0;       // single-key remaps applied
    std::uint64_t desktop_switches = 0;    // chords applied
    std::uint64_t injection_failures = 0;  // batches the OS did not accept in full
};

// Applies a RemapTable to physical key events. All decisions come from the physical key state seen
// here, never from the logical (post-remap) state.
class RemapEngine final : public IKeyEventHandler {
public:
    RemapEngine(const RemapTable& table, IKeyboardOutput& output);

    Decision on_key_event(const KeyEvent& event) override;

    // Releases every injected key that is still down and forgets all state. For hook stop, reload,
    // session unlock and resume from sleep, where events may have been missed.
    void reset();

    [[nodiscard]] const Counters& counters() const noexcept { return counters_; }

private:
    // What the key-down of a physical key did, so that its repeats and its key-up can follow it.
    enum class Mode : std::uint8_t {
        Up,
        Native,    // passed, or re-injected unchanged
        Remap,     // holds its targets
        Parked,    // a remapped chord modifier whose targets are released because of a chord
        Chord,     // holds the targets of a chord
        Consumed,  // its chord ended before the key was released
    };
    struct Key {
        Mode mode = Mode::Up;
        VirtualKey vk = 0;
        VirtualKey modifier = 0;       // Chord only
        const KeyCombo* to = nullptr;  // Remap, Parked and Chord only
    };

    Decision on_down(const KeyEvent& event, Key& key);
    Decision on_up(const KeyEvent& event, Key& key);
    [[nodiscard]] const ChordRemap* find_chord(VirtualKey action) const noexcept;
    void start_chord(const ChordRemap& chord, Key& key);
    void end_chords(VirtualKey modifier);
    void unpark();
    void hold(VirtualKey target);
    void release(const Key& key);
    void release_owed();
    bool flush();

    const RemapTable& table_;
    IKeyboardOutput& output_;
    Counters counters_;
    std::array<Key, kKeyCodeLimit> keys_{};    // by KeyCode
    std::array<std::uint16_t, 256> wanted_{};  // by VirtualKey: how many held keys need it down
    std::bitset<256> down_;                    // by VirtualKey: delivered down and not yet up
    std::bitset<kKeyCodeLimit> passed_;        // by KeyCode: applications saw the key-down; survives reset()
    std::vector<KeyStroke> batch_;             // of the current event
};

}  // namespace kds
