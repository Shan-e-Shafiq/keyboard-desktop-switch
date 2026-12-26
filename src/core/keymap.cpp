// SPDX-License-Identifier: MIT
//
// The remap table. To change a mapping: edit the rules below, rebuild and reinstall. Key names are
// in desktop_switch/key_event.h; add missing ones there with the value of the VK_* constant. A
// mistake that would make a rule meaningless fails the build (static_asserts at the end).
#include "desktop_switch/keymap.h"

#include <algorithm>

namespace kds {
namespace {

// From "remapKeys" of the PowerToys Keyboard Manager default.json. Ctrl and Alt trade places.
constexpr std::array kKeys{
    KeyRemap{vk::kLControl, {vk::kLMenu}},     // 162 -> 164
    KeyRemap{vk::kLMenu, {vk::kLControl}},     // 164 -> 162
    KeyRemap{vk::kRMenu, {vk::kRControl}},     // 165 -> 163
    KeyRemap{vk::kRControl, {vk::kRMenu}},     // 163 -> 165
    KeyRemap{vk::kF2, {vk::kLWin, vk::kTab}},  // 113 -> 91;9 (Task View)
};

// From "remapShortcuts", "global". PowerToys names the modifier *after* the swap above, so its 164
// (LAlt) is the physical LCtrl. Here the modifier is the physical key.
//
// The first target goes down before the held modifier's own injected key is released, the others
// after it. Hence Ctrl first, although PowerToys writes 91;162;37: Ctrl keeps the release of Alt
// from being a lone Alt tap (which activates menu bars), and Win never meets Alt.
constexpr std::array kChords{
    ChordRemap{vk::kLControl, vk::kLeft, {vk::kLControl, vk::kLWin, vk::kLeft}},    // 164;37 -> 91;162;37
    ChordRemap{vk::kLControl, vk::kRight, {vk::kLControl, vk::kLWin, vk::kRight}},  // 164;39 -> 91;162;39
    ChordRemap{vk::kRControl, vk::kLeft, {vk::kRControl, vk::kLWin, vk::kLeft}},    // 165;37 -> 91;163;37
    ChordRemap{vk::kRControl, vk::kRight, {vk::kRControl, vk::kLWin, vk::kRight}},  // 165;39 -> 91;163;39
};

static_assert(std::ranges::all_of(kKeys, [](const KeyRemap& r) { return r.from != 0 && r.to[0] != 0; }),
              "a key remap needs a source and a first target");
static_assert(std::ranges::all_of(kChords,
                                  [](const ChordRemap& r) {
                                      return r.modifier != 0 && r.action != 0 && r.to[0] != 0 && r.to[1] != 0;
                                  }),
              "a chord needs a modifier, an action and at least two targets");
static_assert(std::ranges::all_of(kChords,
                                  [](const ChordRemap& r) { return (r.to[2] != 0 ? r.to[2] : r.to[1]) == r.action; }),
              "the last target of a chord must be its action key");

constexpr RemapTable kTable{kKeys, kChords};

}  // namespace

const RemapTable& keymap() noexcept { return kTable; }

}  // namespace kds
