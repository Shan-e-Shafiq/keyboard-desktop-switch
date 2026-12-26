// SPDX-License-Identifier: MIT
#include "windows/keyboard_output.h"

#include <windows.h>

#include <vector>

#include "common/logging.h"
#include "windows/key_mapping.h"
#include "windows/win_util.h"

namespace kds::windows {

std::size_t WinKeyboardOutput::emit(std::span<const KeyStroke> strokes) {
    if (dry_run_ || strokes.empty()) {
        return strokes.size();
    }
    std::vector<INPUT> inputs;
    inputs.reserve(strokes.size());
    for (const KeyStroke& stroke : strokes) {
        const InjectionSpec spec = injection_for(stroke);
        INPUT input{};  // time 0: the system stamps it
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = spec.vk;
        input.ki.wScan = spec.scan != 0 ? spec.scan : static_cast<WORD>(::MapVirtualKeyW(spec.vk, MAPVK_VK_TO_VSC));
        input.ki.dwFlags = spec.flags;
        input.ki.dwExtraInfo = kInjectedEventMarker;
        inputs.push_back(input);
    }
    // A short count means another program or the secure desktop blocked the input. UIPI (an elevated
    // window has focus) is not always reported: SendInput may claim success for input that was dropped.
    const UINT sent = ::SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
    if (sent != inputs.size() && failures_++ % 100 == 0) {
        log::warning("SendInput delivered ", sent, " of ", inputs.size(), " event(s): ", last_error_message());
    }
    return sent;
}

void WinKeyboardOutput::release_modifiers() {
    for (const VirtualKey key : {vk::kLControl, vk::kRControl, vk::kLMenu, vk::kRMenu, vk::kLWin}) {
        if ((::GetAsyncKeyState(key) & 0x8000) != 0) {
            const KeyStroke up{key, KeyAction::Up};
            emit({&up, 1});
        }
    }
}

}  // namespace kds::windows
