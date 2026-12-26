// SPDX-License-Identifier: MIT
//
// The compiled-in table and the remap engine, driven through the fake keyboard. See
// FakeKeyboard::take() for the transcript notation.

#include <iterator>
#include <random>

#include "fake_keyboard.h"
#include "test_framework.h"

using namespace kds;
using namespace kds::testing;

namespace {

constexpr Decision kPass = Decision::Pass;
constexpr Decision kSuppress = Decision::Suppress;

// Runs one action and checks the decision and what came out.
#define EXPECT_STEP(action, decision, transcript) \
    do {                                          \
        EXPECT_EQ(action, decision);              \
        EXPECT_EQ(kb.take(), transcript);         \
    } while (false)

#define EXPECT_CLEAN(kb)                  \
    do {                                  \
        EXPECT_TRUE(kb.os_down.none());   \
        EXPECT_TRUE(kb.ours_down.none()); \
        EXPECT_EQ(kb.unbalanced, 0);      \
    } while (false)

}  // namespace

// ---------------------------------------------------------------------------------------------
// The nine rules
// ---------------------------------------------------------------------------------------------

TEST(Rules, TableHasNineRules) {
    EXPECT_EQ(keymap().keys.size(), 5u);
    EXPECT_EQ(keymap().chords.size(), 4u);
}

TEST(Rules, CtrlAndAltAreSwapped) {
    FakeKeyboard kb;
    EXPECT_STEP(kb.press(key::kLCtrl), kSuppress, "[LAlt+]");
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "[LAlt-]");
    EXPECT_STEP(kb.press(key::kLAlt), kSuppress, "[LCtrl+]");
    EXPECT_STEP(kb.release(key::kLAlt), kSuppress, "[LCtrl-]");
    EXPECT_STEP(kb.press(key::kRAlt), kSuppress, "[RCtrl+]");
    EXPECT_STEP(kb.release(key::kRAlt), kSuppress, "[RCtrl-]");
    EXPECT_STEP(kb.press(key::kRCtrl), kSuppress, "[RAlt+]");
    EXPECT_STEP(kb.release(key::kRCtrl), kSuppress, "[RAlt-]");
    EXPECT_EQ(kb.engine.counters().remapped_keys, 4u);
    EXPECT_CLEAN(kb);
}

TEST(Rules, F2OpensTaskView) {
    FakeKeyboard kb;
    EXPECT_STEP(kb.press(key::kF2), kSuppress, "[LWin+ Tab+]");
    EXPECT_STEP(kb.release(key::kF2), kSuppress, "[Tab- LWin-]");
    EXPECT_EQ(kb.engine.counters().remapped_keys, 1u);
    EXPECT_CLEAN(kb);
}

TEST(Rules, LeftCtrlArrowsSwitchDesktops) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.take();
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "[LCtrl+ LAlt- LWin+ Left+]");
    EXPECT_STEP(kb.release(key::kLeft), kSuppress, "[Left- LWin- LCtrl-]");
    EXPECT_STEP(kb.press(key::kRight), kSuppress, "[LCtrl+ LWin+ Right+]");
    EXPECT_STEP(kb.release(key::kRight), kSuppress, "[Right- LWin- LCtrl-]");
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "");  // parked: no Alt tap after a switch
    EXPECT_EQ(kb.engine.counters().desktop_switches, 2u);
    EXPECT_EQ(kb.engine.counters().remapped_keys, 1u);
    EXPECT_EQ(kb.alt_during_switch, 0);
    EXPECT_CLEAN(kb);
}

TEST(Rules, RightCtrlArrowsSwitchDesktops) {
    FakeKeyboard kb;
    kb.press(key::kRCtrl);
    kb.take();
    EXPECT_STEP(kb.press(key::kRight), kSuppress, "[RCtrl+ RAlt- LWin+ Right+]");
    EXPECT_STEP(kb.release(key::kRight), kSuppress, "[Right- LWin- RCtrl-]");
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "[RCtrl+ LWin+ Left+]");
    EXPECT_STEP(kb.release(key::kLeft), kSuppress, "[Left- LWin- RCtrl-]");
    EXPECT_STEP(kb.release(key::kRCtrl), kSuppress, "");
    EXPECT_EQ(kb.engine.counters().desktop_switches, 2u);
    EXPECT_CLEAN(kb);
}

TEST(Rules, OtherKeysPass) {
    FakeKeyboard kb;
    EXPECT_STEP(kb.press(key::kA), kPass, "A+");
    EXPECT_STEP(kb.release(key::kA), kPass, "A-");
    EXPECT_STEP(kb.press(key::kLeft), kPass, "Left+");
    EXPECT_STEP(kb.release(key::kLeft), kPass, "Left-");
    // Physical Alt is Ctrl now, and Ctrl + arrow must stay an ordinary word jump.
    EXPECT_STEP(kb.press(key::kLAlt), kSuppress, "[LCtrl+]");
    EXPECT_STEP(kb.press(key::kLeft), kPass, "Left+");
    EXPECT_EQ(kb.engine.counters().desktop_switches, 0u);
}

TEST(Rules, UnknownKeyCodesPass) {
    FakeKeyboard kb;
    const KeyEvent event{static_cast<KeyCode>(kKeyCodeLimit), vk::kF2, KeyAction::Down};
    EXPECT_STEP(kb.send(event), kPass, "F2+");
}

// ---------------------------------------------------------------------------------------------
// Auto-repeat
// ---------------------------------------------------------------------------------------------

TEST(Repeat, OneKeyTargetRepeats) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.take();
    EXPECT_STEP(kb.press(key::kLCtrl), kSuppress, "[LAlt+]");
    EXPECT_EQ(kb.engine.counters().remapped_keys, 1u);
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "[LAlt-]");
    EXPECT_CLEAN(kb);
}

TEST(Repeat, OnePressIsOneTaskViewAndOneSwitch) {
    FakeKeyboard kb;
    kb.press(key::kF2);
    kb.take();
    EXPECT_STEP(kb.press(key::kF2), kSuppress, "");
    kb.release(key::kF2);
    kb.press(key::kLCtrl);
    kb.press(key::kLeft);
    kb.take();
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "");
    EXPECT_EQ(kb.engine.counters().desktop_switches, 1u);
    kb.release(key::kLeft);
    kb.take();
    EXPECT_STEP(kb.press(key::kLCtrl), kSuppress, "");  // parked: Alt must not come back by itself
}

TEST(Repeat, NativeKeysRepeat) {
    FakeKeyboard kb;
    kb.press(key::kA);
    kb.take();
    EXPECT_STEP(kb.press(key::kA), kPass, "A+");
}

// ---------------------------------------------------------------------------------------------
// Chords
// ---------------------------------------------------------------------------------------------

TEST(Chord, CtrlReleasedBeforeTheArrow) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.press(key::kLeft);
    kb.take();
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "[Left- LWin- LCtrl-]");
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "");  // consumed
    EXPECT_STEP(kb.release(key::kLeft), kSuppress, "");
    EXPECT_STEP(kb.press(key::kLeft), kPass, "Left+");
    EXPECT_STEP(kb.release(key::kLeft), kPass, "Left-");
    EXPECT_CLEAN(kb);
}

TEST(Chord, NativeKeyBringsTheModifierBack) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.press(key::kLeft);
    kb.release(key::kLeft);
    kb.take();
    EXPECT_STEP(kb.press(key::kTab), kSuppress, "[LAlt+ #Tab+]");
    EXPECT_EQ(kb.reinjected, key::kTab.code);
    EXPECT_STEP(kb.press(key::kTab), kPass, "Tab+");
    EXPECT_STEP(kb.release(key::kTab), kPass, "Tab-");
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "[LCtrl+ LAlt- LWin+ Left+]");
    EXPECT_STEP(kb.release(key::kLeft), kSuppress, "[Left- LWin- LCtrl-]");
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "");
    EXPECT_CLEAN(kb);
}

TEST(Chord, NativeKeyEndsAnActiveChord) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.press(key::kLeft);
    kb.take();
    EXPECT_STEP(kb.press(key::kA), kSuppress, "[Left- LWin- LCtrl- LAlt+ #A+]");
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "");  // consumed
    EXPECT_STEP(kb.release(key::kLeft), kSuppress, "");
    EXPECT_STEP(kb.release(key::kA), kPass, "A-");
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "[LAlt-]");
    EXPECT_CLEAN(kb);
}

TEST(Chord, RemappedKeyBringsTheModifierBack) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.press(key::kLeft);
    kb.release(key::kLeft);
    kb.take();
    EXPECT_STEP(kb.press(key::kF2), kSuppress, "[LAlt+ LWin+ Tab+]");
    EXPECT_STEP(kb.release(key::kF2), kSuppress, "[Tab- LWin-]");
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "[LAlt-]");
    EXPECT_CLEAN(kb);
}

TEST(Chord, BothCtrlsHeld) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.press(key::kRCtrl);
    kb.take();
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "[LCtrl+ LAlt- RAlt- LWin+ Left+]");
    EXPECT_STEP(kb.release(key::kRCtrl), kSuppress, "");  // not the modifier of this chord
    EXPECT_STEP(kb.release(key::kLeft), kSuppress, "[Left- LWin- LCtrl-]");
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "");
    EXPECT_EQ(kb.alt_during_switch, 0);
    EXPECT_CLEAN(kb);
}

TEST(Chord, SharedCtrlIsReferenceCounted) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    EXPECT_EQ(kb.press(key::kLAlt), kSuppress);  // injects LCtrl, which the chord also needs
    EXPECT_EQ(kb.take(), "[LAlt+] [LCtrl+]");
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "[LAlt- LWin+ Left+]");
    EXPECT_STEP(kb.release(key::kLeft), kSuppress, "[Left- LWin-]");
    EXPECT_STEP(kb.press(key::kRight), kSuppress, "[LWin+ Right+]");
    EXPECT_STEP(kb.release(key::kLAlt), kSuppress, "");  // the chord still holds LCtrl
    EXPECT_STEP(kb.release(key::kRight), kSuppress, "[Right- LWin- LCtrl-]");
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "");
    EXPECT_EQ(kb.alt_during_switch, 0);
    EXPECT_CLEAN(kb);
}

TEST(Chord, TwoArrowsBalance) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.press(key::kLeft);
    kb.take();
    EXPECT_STEP(kb.press(key::kRight), kSuppress, "[Right+]");
    EXPECT_STEP(kb.release(key::kLeft), kSuppress, "[Left-]");
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "[Right- LWin- LCtrl-]");
    EXPECT_STEP(kb.release(key::kRight), kSuppress, "");
    EXPECT_CLEAN(kb);
}

TEST(Chord, NumpadArrowSharesTheTarget) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.press(key::kLeft);
    kb.take();
    EXPECT_STEP(kb.press(key::kNumpadLeft), kSuppress, "");  // Left is already down
    EXPECT_STEP(kb.release(key::kLeft), kSuppress, "");
    EXPECT_STEP(kb.release(key::kNumpadLeft), kSuppress, "[Left- LWin- LCtrl-]");
    kb.release(key::kLCtrl);
    EXPECT_CLEAN(kb);
}

TEST(Chord, ExtraModifiersDoNotPreventIt) {
    FakeKeyboard kb;
    kb.press(key::kShift);
    kb.press(key::kA);
    kb.press(key::kLCtrl);
    kb.take();
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "[LCtrl+ LAlt- LWin+ Left+]");
    EXPECT_STEP(kb.release(key::kLeft), kSuppress, "[Left- LWin- LCtrl-]");
}

TEST(Chord, ArrowPressedBeforeCtrlStaysNative) {
    FakeKeyboard kb;
    kb.press(key::kLeft);
    kb.press(key::kLCtrl);
    kb.take();
    EXPECT_STEP(kb.press(key::kLeft), kPass, "Left+");
    EXPECT_STEP(kb.release(key::kLeft), kPass, "Left-");
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "[LCtrl+ LAlt- LWin+ Left+]");
}

TEST(Chord, UnseenKeyDownLetsTheKeyUpPass) {
    FakeKeyboard kb;
    EXPECT_STEP(kb.release(key::kLCtrl), kPass, "LCtrl-");
    EXPECT_STEP(kb.release(key::kF2), kPass, "F2-");
}

// ---------------------------------------------------------------------------------------------
// Failing injection
// ---------------------------------------------------------------------------------------------

TEST(FailOpen, BlockedRemapPassesTheKey) {
    FakeKeyboard kb;
    kb.deliver_only = 0;
    EXPECT_STEP(kb.press(key::kLCtrl), kPass, "[| LAlt+] LCtrl+");
    EXPECT_STEP(kb.release(key::kLCtrl), kPass, "LCtrl-");
    EXPECT_EQ(kb.engine.counters().injection_failures, 1u);
    EXPECT_EQ(kb.engine.counters().remapped_keys, 0u);
    kb.deliver_only = FakeKeyboard::kUnlimited;
    EXPECT_STEP(kb.press(key::kLCtrl), kSuppress, "[LAlt+]");
    kb.release(key::kLCtrl);
    EXPECT_CLEAN(kb);
}

TEST(FailOpen, NativeModifierStillStartsAChord) {
    FakeKeyboard kb;
    kb.deliver_only = 0;
    kb.press(key::kLCtrl);
    kb.deliver_only = FakeKeyboard::kUnlimited;
    kb.take();
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "[LCtrl+ LWin+ Left+]");
    EXPECT_STEP(kb.release(key::kLCtrl), kPass, "[Left- LWin- LCtrl-] LCtrl-");
    EXPECT_STEP(kb.release(key::kLeft), kSuppress, "");
    EXPECT_CLEAN(kb);
}

TEST(FailOpen, HalfDeliveredTaskViewIsReleased) {
    FakeKeyboard kb;
    kb.deliver_only = 1;
    EXPECT_STEP(kb.press(key::kF2), kPass, "[LWin+ | Tab+] F2+");
    kb.deliver_only = FakeKeyboard::kUnlimited;
    EXPECT_STEP(kb.release(key::kF2), kPass, "[LWin-] F2-");
    EXPECT_CLEAN(kb);
}

TEST(FailOpen, HalfDeliveredChordIsReleased) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.take();
    kb.deliver_only = 3;
    EXPECT_STEP(kb.press(key::kLeft), kPass, "[LCtrl+ LAlt- LWin+ | Left+] Left+");
    EXPECT_EQ(kb.engine.counters().desktop_switches, 0u);
    kb.deliver_only = FakeKeyboard::kUnlimited;
    EXPECT_STEP(kb.release(key::kLeft), kPass, "[LWin- LCtrl-] Left-");
    EXPECT_STEP(kb.press(key::kLeft), kSuppress, "[LCtrl+ LWin+ Left+]");  // LCtrl stayed parked
    kb.release(key::kLeft);
    kb.release(key::kLCtrl);
    EXPECT_CLEAN(kb);
}

TEST(FailOpen, BlockedChordReleasesAltLater) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.take();
    kb.deliver_only = 0;
    EXPECT_STEP(kb.press(key::kLeft), kPass, "[| LCtrl+ LAlt- LWin+ Left+] Left+");
    EXPECT_STEP(kb.release(key::kLeft), kPass, "[| LAlt-] Left-");
    kb.deliver_only = FakeKeyboard::kUnlimited;
    EXPECT_STEP(kb.press(key::kA), kSuppress, "[LAlt- LAlt+ #A+]");  // owed release, then un-parked
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "[LAlt-]");
    EXPECT_STEP(kb.release(key::kA), kPass, "A-");
    EXPECT_EQ(kb.engine.counters().injection_failures, 2u);
    EXPECT_CLEAN(kb);
}

TEST(FailOpen, FailedReleaseIsRetriedOnAnyEvent) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.take();
    kb.deliver_only = 0;
    EXPECT_STEP(kb.release(key::kLCtrl), kPass, "[| LAlt-] LCtrl-");
    EXPECT_STEP(kb.press(key::kA), kPass, "[| LAlt- #A+] A+");
    kb.deliver_only = FakeKeyboard::kUnlimited;
    EXPECT_STEP(kb.press(key::kA), kSuppress, "[LAlt- #A+]");  // a repeat will do
    EXPECT_STEP(kb.release(key::kA), kPass, "A-");
    EXPECT_CLEAN(kb);
}

TEST(FailOpen, FailedReleaseIsRetriedOnNativeKeyUp) {
    FakeKeyboard kb;
    kb.press(key::kA);
    kb.press(key::kLCtrl);
    kb.deliver_only = 0;
    kb.release(key::kLCtrl);
    kb.deliver_only = FakeKeyboard::kUnlimited;
    kb.take();
    EXPECT_STEP(kb.release(key::kA), kPass, "[LAlt-] A-");
    EXPECT_CLEAN(kb);
}

TEST(FailOpen, BlockedUnparkIsRetried) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.press(key::kLeft);
    kb.release(key::kLeft);
    kb.take();
    kb.deliver_only = 0;
    EXPECT_STEP(kb.press(key::kTab), kPass, "[| LAlt+ #Tab+] Tab+");
    EXPECT_STEP(kb.release(key::kTab), kPass, "Tab-");
    kb.deliver_only = FakeKeyboard::kUnlimited;
    EXPECT_STEP(kb.press(key::kTab), kSuppress, "[LAlt+ #Tab+]");
    kb.release(key::kTab);
    kb.release(key::kLCtrl);
    EXPECT_CLEAN(kb);
}

TEST(FailOpen, FailedRepeatHandsTheKeyBack) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.take();
    kb.deliver_only = 0;
    EXPECT_STEP(kb.press(key::kLCtrl), kPass, "[| LAlt+] LCtrl+");
    kb.deliver_only = FakeKeyboard::kUnlimited;
    EXPECT_STEP(kb.release(key::kLCtrl), kPass, "[LAlt-] LCtrl-");
    EXPECT_CLEAN(kb);
}

// ---------------------------------------------------------------------------------------------
// Reset
// ---------------------------------------------------------------------------------------------

TEST(Reset, NothingHeldEmitsNothing) {
    FakeKeyboard kb;
    kb.engine.reset();
    EXPECT_EQ(kb.take(), "");
}

TEST(Reset, MiddleOfAChord) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.press(key::kLeft);
    kb.take();
    kb.engine.reset();
    EXPECT_EQ(kb.take(), "[Left- LWin- LCtrl-]");
    EXPECT_CLEAN(kb);
    EXPECT_STEP(kb.release(key::kLeft), kPass, "Left-");
    EXPECT_STEP(kb.press(key::kLCtrl), kSuppress, "[LAlt+]");  // still held: its next repeat
    EXPECT_STEP(kb.release(key::kLCtrl), kSuppress, "[LAlt-]");
    EXPECT_CLEAN(kb);
}

TEST(Reset, KeysHeld) {
    FakeKeyboard kb;
    kb.press(key::kLCtrl);
    kb.press(key::kRAlt);
    kb.press(key::kF2);
    kb.take();
    kb.engine.reset();
    EXPECT_EQ(kb.take(), "[Tab- LWin- RCtrl- LAlt-]");
    EXPECT_STEP(kb.release(key::kF2), kPass, "F2-");
    EXPECT_STEP(kb.release(key::kLCtrl), kPass, "LCtrl-");
    EXPECT_STEP(kb.release(key::kRAlt), kPass, "RAlt-");
    EXPECT_CLEAN(kb);
}

TEST(Reset, FailedResetIsRetried) {
    FakeKeyboard kb;
    kb.press(key::kF2);
    kb.take();
    kb.deliver_only = 1;
    kb.engine.reset();
    EXPECT_EQ(kb.take(), "[Tab- | LWin-]");
    kb.deliver_only = FakeKeyboard::kUnlimited;
    EXPECT_STEP(kb.release(key::kF2), kPass, "[LWin-] F2-");
    EXPECT_CLEAN(kb);
}

TEST(Reset, PassedKeyDownStillGetsItsKeyUp) {
    FakeKeyboard kb;
    kb.deliver_only = 0;
    kb.press(key::kLCtrl);  // applications see the real LCtrl go down
    kb.deliver_only = FakeKeyboard::kUnlimited;
    kb.engine.reset();
    kb.take();
    EXPECT_STEP(kb.press(key::kLCtrl), kSuppress, "[LAlt+]");  // its next repeat is remapped
    EXPECT_STEP(kb.release(key::kLCtrl), kPass, "[LAlt-] LCtrl-");
    EXPECT_CLEAN(kb);
}

// ---------------------------------------------------------------------------------------------
// Everything at once
// ---------------------------------------------------------------------------------------------

TEST(Random, NoKeyIsEverLeftDown) {
    constexpr PhysicalKey kKeys[] = {key::kLCtrl, key::kRCtrl, key::kLAlt, key::kRAlt, key::kLeft, key::kRight,
                                     key::kNumpadLeft, key::kF2, key::kTab, key::kLWin, key::kShift, key::kA};
    std::mt19937 rng(20261227);
    std::uint64_t switches = 0;
    std::uint64_t failures = 0;
    for (int round = 0; round < 1000; ++round) {
        const bool failing = round % 2 == 1;
        FakeKeyboard kb;
        std::bitset<std::size(kKeys)> held;
        for (int step = 0; step < 100; ++step) {
            if (failing) {
                kb.deliver_only = rng() % 3 == 0 ? rng() % 5 : FakeKeyboard::kUnlimited;
            }
            const std::size_t i = rng() % std::size(kKeys);
            if (rng() % 50 == 0) {
                kb.engine.reset();
            } else if (!held[i]) {
                kb.press(kKeys[i]);
                held.set(i);
            } else if (rng() % 3 == 0) {
                kb.press(kKeys[i]);  // auto-repeat
            } else {
                kb.release(kKeys[i]);
                held.reset(i);
            }
            if (!failing && held.none()) {
                ASSERT_TRUE(kb.os_down.none());
            }
        }
        kb.deliver_only = FakeKeyboard::kUnlimited;
        for (std::size_t i = 0; i < std::size(kKeys); ++i) {
            if (held[i]) {
                kb.release(kKeys[i]);
            }
        }
        kb.release(key::kA);
        ASSERT_TRUE(kb.ours_down.none());
        ASSERT_TRUE(kb.os_down.none());
        ASSERT_EQ(kb.unbalanced, 0);
        if (!failing) {
            ASSERT_EQ(kb.alt_during_switch, 0);
            ASSERT_EQ(kb.engine.counters().injection_failures, 0u);
        }
        switches += kb.engine.counters().desktop_switches;
        failures += kb.engine.counters().injection_failures;
    }
    EXPECT_LT(1000u, switches);  // the walk really got there
    EXPECT_LT(1000u, failures);
}

KDS_TEST_MAIN()
