// SPDX-License-Identifier: MIT
//
// Translation rules of the Windows adapter, tested on every platform.

#include <initializer_list>

#include "fake_keyboard.h"
#include "test_framework.h"
#include "windows/key_mapping.h"

using namespace kds;
namespace win = kds::windows;

TEST(Hook, ScanCodeIdentifiesPhysicalKey) {
    EXPECT_TRUE(win::physical_key_code({0x41, 0x1E, 0}) == KeyCode{0x1E});
    // Left and right Control share scan code 0x1D; the extended flag tells them apart. Same for Alt.
    EXPECT_TRUE(win::physical_key_code({vk::kLControl, 0x1D, 0}) == KeyCode{0x1D});
    EXPECT_TRUE(win::physical_key_code({vk::kRControl, 0x1D, win::llkhf::kExtended}) == KeyCode{0x11D});
    EXPECT_TRUE(win::physical_key_code({vk::kLMenu, 0x38, 0}) == KeyCode{0x38});
    EXPECT_TRUE(win::physical_key_code({vk::kRMenu, 0x38, win::llkhf::kExtended}) == KeyCode{0x138});
}

TEST(Hook, MissingScanCodeFallsBackToVirtualKey) {
    const auto code = win::physical_key_code({0xB3, 0, 0});  // media key without a scan code
    ASSERT_TRUE(code.has_value());
    EXPECT_EQ(*code, 0x4B3);
    EXPECT_LT(*code, kKeyCodeLimit);
}

TEST(Hook, DriverArtefactsPassThrough) {
    for (const win::HookEvent& event : {
             win::HookEvent{vk::kLControl, 0x21D, 0},              // AltGr's Control
             win::HookEvent{0xA0, 0x2A, win::llkhf::kExtended},    // fake shift
             win::HookEvent{0xE7, 0, 0},                           // Unicode injection (VK_PACKET)
             win::HookEvent{0, 0, 0},
             win::HookEvent{0x100, 0x1E, 0},
         }) {
        EXPECT_FALSE(win::physical_key_code(event).has_value());
        EXPECT_FALSE(win::to_key_event(event).has_value());
    }
}

TEST(Hook, KeyEventCarriesCodeKeyAndAction) {
    const auto down = win::to_key_event({vk::kRControl, 0x1D, win::llkhf::kExtended});
    ASSERT_TRUE(down.has_value());
    EXPECT_TRUE((*down == KeyEvent{0x11D, vk::kRControl, KeyAction::Down}));
    const auto up = win::to_key_event({vk::kLMenu, 0x38, win::llkhf::kUp});
    ASSERT_TRUE(up.has_value());
    EXPECT_TRUE((*up == KeyEvent{0x38, vk::kLMenu, KeyAction::Up}));
}

TEST(Hook, InjectedEventsAreIgnored) {
    using namespace win::llkhf;
    EXPECT_FALSE(win::to_key_event({vk::kLControl, 0x1D, kInjected}).has_value());
    EXPECT_FALSE(win::to_key_event({vk::kLControl, 0x1D, kInjected | kLowerIlInjected}).has_value());
    EXPECT_FALSE(win::to_key_event({vk::kLControl, 0x1D, kLowerIlInjected}).has_value());
    EXPECT_FALSE(win::to_key_event({vk::kLControl, 0x1D, 0, win::kInjectedEventMarker}).has_value());
    EXPECT_TRUE(win::to_key_event({vk::kLControl, 0x1D, 0, 0x1234}).has_value());  // someone else's tag
}

// Whatever the engine injects must come back as "not a physical key", or Ctrl and Alt would swap
// forever.
TEST(Hook, OurOwnStrokesDoNotComeBack) {
    kds::testing::FakeKeyboard kb;
    kb.press(kds::testing::key::kLCtrl);
    ASSERT_EQ(kb.take(), "[LAlt+]");
    const win::InjectionSpec spec = win::injection_for({vk::kLMenu, KeyAction::Down});
    const win::HookEvent seen{spec.vk, 0x38, win::llkhf::kInjected, win::kInjectedEventMarker};
    EXPECT_FALSE(win::to_key_event(seen).has_value());
}

TEST(Injection, ReinjectedKeyKeepsItsScanCode) {
    const auto down = win::injection_for({0x41, KeyAction::Down, 0x1E});
    EXPECT_EQ(down.vk, 0x41);
    EXPECT_EQ(down.scan, 0x1E);
    EXPECT_EQ(down.flags, 0u);
    const auto up = win::injection_for({vk::kRControl, KeyAction::Up, 0x11D});
    EXPECT_EQ(up.vk, vk::kRControl);
    EXPECT_EQ(up.scan, 0x1D);
    EXPECT_EQ(up.flags, win::keyeventf::kExtendedKey | win::keyeventf::kKeyUp);
    // Numpad 4 without NumLock has the virtual key of the extended Left but is not extended.
    EXPECT_EQ(win::injection_for({vk::kLeft, KeyAction::Down, 0x4B}).flags, 0u);
}

TEST(Injection, WithoutScanCodeTheVirtualKeyDecides) {
    for (const int extended : {0xA3, 0xA5, 0x5B, 0x5C, 0x5D, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x2C, 0x2D,
                               0x2E, 0x6F, 0x90}) {
        const auto spec = win::injection_for({static_cast<VirtualKey>(extended), KeyAction::Down});
        EXPECT_EQ(spec.scan, 0);
        EXPECT_EQ(spec.flags, win::keyeventf::kExtendedKey);
    }
    for (const int plain : {0xA2, 0xA4, 0xA0, 0x09, 0x41, 0x71}) {
        EXPECT_EQ(win::injection_for({static_cast<VirtualKey>(plain), KeyAction::Down}).flags, 0u);
    }
    // 0x400 | virtual-key is an identity, not a scan code.
    const auto fallback = win::injection_for({vk::kLeft, KeyAction::Up, 0x425});
    EXPECT_EQ(fallback.scan, 0);
    EXPECT_EQ(fallback.flags, win::keyeventf::kExtendedKey | win::keyeventf::kKeyUp);
}

KDS_TEST_MAIN()
