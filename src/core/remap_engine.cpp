// SPDX-License-Identifier: MIT
//
// Every event builds one batch of strokes. The batch is planned from `wanted_` alone (a target goes
// down when its first holder appears and up when its last one leaves), and `down_` records what the
// OS really accepted. The two differ only after a failed injection: whatever is down but not wanted
// is released at the front of the next batch.
#include "desktop_switch/remap_engine.h"

#include <algorithm>

namespace kds {

RemapEngine::RemapEngine(const RemapTable& table, IKeyboardOutput& output) : table_(table), output_(output) {
    batch_.reserve(64);  // far above the longest batch, so the hook never allocates
}

Decision RemapEngine::on_key_event(const KeyEvent& event) {
    if (event.code >= kKeyCodeLimit) {
        return Decision::Pass;
    }
    batch_.clear();
    release_owed();
    Key& key = keys_[event.code];
    return event.action == KeyAction::Down ? on_down(event, key) : on_up(event, key);
}

Decision RemapEngine::on_down(const KeyEvent& event, Key& key) {
    std::uint64_t* counter = nullptr;
    if (key.mode == Mode::Up) {
        if (const ChordRemap* chord = find_chord(event.vk)) {
            start_chord(*chord, key);
            counter = &counters_.desktop_switches;
        } else {
            end_chords(0);
            unpark();
            const auto remap = std::ranges::find(table_.keys, event.vk, &KeyRemap::from);
            if (remap != table_.keys.end()) {
                key = {Mode::Remap, event.vk, 0, &remap->to};
                for (const VirtualKey target : remap->to) {
                    hold(target);
                }
                counter = &counters_.remapped_keys;
            } else {
                key = {Mode::Native, event.vk};
            }
        }
    } else if (key.mode == Mode::Remap && (*key.to)[1] == 0) {
        batch_.push_back({key.to->front(), KeyAction::Down});  // auto-repeat of a one-key target
    }

    if (key.mode == Mode::Native) {
        passed_.set(event.code);
        if (batch_.empty()) {
            return Decision::Pass;
        }
        // Re-injected behind our own strokes: passing it would let it overtake them.
        batch_.push_back({event.vk, KeyAction::Down, event.code});
    }
    if (flush()) {
        if (counter != nullptr) {
            ++*counter;
        }
        return Decision::Suppress;
    }

    // Fail open. The strokes that release() plans here are never sent; release_owed() works out what
    // is really left to release when the next event arrives.
    release(key);
    key.mode = Mode::Native;
    passed_.set(event.code);
    for (Key& other : keys_) {
        if (other.mode == Mode::Remap &&
            std::ranges::any_of(*other.to, [this](VirtualKey target) { return target != 0 && !down_[target]; })) {
            release(other);  // unpark() did not get through: try again with the next key
            other.mode = Mode::Parked;
        }
    }
    return Decision::Pass;
}

Decision RemapEngine::on_up(const KeyEvent& event, Key& key) {
    const Key was = key;
    key = {};
    if (was.mode != Mode::Up) {
        end_chords(was.vk);
        release(was);
    }
    const bool delivered = flush();
    // Not the mode: after a reset() the repeats of a key that had passed may have been remapped.
    const bool native = was.mode == Mode::Up || passed_[event.code];
    passed_.reset(event.code);
    return delivered && !native ? Decision::Suppress : Decision::Pass;
}

void RemapEngine::reset() {
    keys_.fill({});
    wanted_.fill(0);
    batch_.clear();
    release_owed();
    flush();
}

const ChordRemap* RemapEngine::find_chord(VirtualKey action) const noexcept {
    for (const ChordRemap& chord : table_.chords) {
        if (chord.action == action && std::ranges::any_of(keys_, [&chord](const Key& key) {
                return key.mode != Mode::Up && key.vk == chord.modifier;
            })) {
            return &chord;
        }
    }
    return nullptr;
}

void RemapEngine::start_chord(const ChordRemap& chord, Key& key) {
    // Holding the modifier has already injected its own target (Alt), which would turn the chord
    // into a different shortcut. The first chord target covers its release, see keymap.cpp.
    hold(chord.to[0]);
    for (Key& other : keys_) {
        if (other.mode == Mode::Remap &&
            std::ranges::find(table_.chords, other.vk, &ChordRemap::modifier) != table_.chords.end()) {
            release(other);
            other.mode = Mode::Parked;
        }
    }
    hold(chord.to[1]);
    hold(chord.to[2]);
    key = {Mode::Chord, chord.action, chord.modifier, &chord.to};
}

// Ends the chords started with `modifier`, or all of them if it is 0.
void RemapEngine::end_chords(VirtualKey modifier) {
    for (Key& key : keys_) {
        if (key.mode == Mode::Chord && (modifier == 0 || key.modifier == modifier)) {
            release(key);
            key.mode = Mode::Consumed;
        }
    }
}

// shortcut: a mouse click does not un-park, so Ctrl+click right after a switch with Ctrl still held is
// a plain click, add a WH_MOUSE_LL hook if that matters.
void RemapEngine::unpark() {
    for (Key& key : keys_) {
        if (key.mode == Mode::Parked) {
            key.mode = Mode::Remap;
            for (const VirtualKey target : *key.to) {
                hold(target);
            }
        }
    }
}

void RemapEngine::hold(VirtualKey target) {
    if (target != 0 && wanted_[target]++ == 0) {
        batch_.push_back({target, KeyAction::Down});
    }
}

void RemapEngine::release(const Key& key) {
    if (key.mode != Mode::Remap && key.mode != Mode::Chord) {
        return;
    }
    for (auto target = key.to->rbegin(); target != key.to->rend(); ++target) {
        if (*target != 0 && --wanted_[*target] == 0) {
            batch_.push_back({*target, KeyAction::Up});
        }
    }
}

// Ascending key codes happen to be the right order: Tab and arrows, then Win, Ctrl and Alt.
void RemapEngine::release_owed() {
    for (std::size_t target = 0; target < down_.size(); ++target) {
        if (down_[target] && wanted_[target] == 0) {
            batch_.push_back({static_cast<VirtualKey>(target), KeyAction::Up});
        }
    }
}

// Injects the batch. false if it was not delivered in full.
bool RemapEngine::flush() {
    if (batch_.empty()) {
        return true;
    }
    const std::size_t delivered = std::min(output_.emit(batch_), batch_.size());
    for (std::size_t i = 0; i < delivered; ++i) {
        if (batch_[i].code == 0) {  // a re-injected physical key is not ours to release
            down_[batch_[i].vk] = batch_[i].action == KeyAction::Down;
        }
    }
    if (delivered < batch_.size()) {
        ++counters_.injection_failures;
        return false;
    }
    return true;
}

}  // namespace kds
