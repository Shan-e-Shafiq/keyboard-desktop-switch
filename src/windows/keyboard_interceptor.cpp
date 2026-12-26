// SPDX-License-Identifier: MIT
#include "windows/keyboard_interceptor.h"

#include "common/logging.h"
#include "windows/key_mapping.h"
#include "windows/win_util.h"

namespace kds::windows {

static_assert(llkhf::kExtended == LLKHF_EXTENDED && llkhf::kInjected == LLKHF_INJECTED);
static_assert(llkhf::kLowerIlInjected == LLKHF_LOWER_IL_INJECTED && llkhf::kUp == LLKHF_UP);
static_assert(keyeventf::kExtendedKey == KEYEVENTF_EXTENDEDKEY && keyeventf::kKeyUp == KEYEVENTF_KEYUP);
static_assert(vk::kTab == VK_TAB && vk::kLeft == VK_LEFT && vk::kRight == VK_RIGHT);
static_assert(vk::kLWin == VK_LWIN && vk::kF2 == VK_F2);
static_assert(vk::kLControl == VK_LCONTROL && vk::kRControl == VK_RCONTROL);
static_assert(vk::kLMenu == VK_LMENU && vk::kRMenu == VK_RMENU);

namespace {
// The hook procedure has no context parameter; the single active interceptor is reachable here.
// Only touched on the hook thread.
WinKeyboardInterceptor* g_active = nullptr;
}  // namespace

WinKeyboardInterceptor::~WinKeyboardInterceptor() {
    stop();
}

InterceptorStartResult WinKeyboardInterceptor::start(IKeyEventHandler& handler) {
    if (hook_ != nullptr) {
        return {};
    }
    if (g_active != nullptr) {
        return {"another keyboard hook is already active in this process"};
    }
    hook_ = ::SetWindowsHookExW(WH_KEYBOARD_LL, &WinKeyboardInterceptor::hook_proc, ::GetModuleHandleW(nullptr), 0);
    if (hook_ == nullptr) {
        return {"SetWindowsHookEx(WH_KEYBOARD_LL) failed: " + last_error_message()};
    }
    // Not too late: the hook only ever runs while this thread pumps messages.
    handler_ = &handler;
    g_active = this;
    return {};
}

void WinKeyboardInterceptor::stop() noexcept {
    if (hook_ != nullptr) {
        ::UnhookWindowsHookEx(hook_);
        hook_ = nullptr;
    }
    if (g_active == this) {
        g_active = nullptr;
    }
    handler_ = nullptr;
}

// Re-entered while the handler injects: SendInput runs the hooks for each injected event before it
// returns. Those nested calls end at to_key_event().
LRESULT CALLBACK WinKeyboardInterceptor::hook_proc(int code, WPARAM wparam, LPARAM lparam) {
    if (code == HC_ACTION && g_active != nullptr && lparam != 0) {
        try {
            if (g_active->handle(*reinterpret_cast<const KBDLLHOOKSTRUCT*>(lparam))) {
                return 1;  // swallow
            }
        } catch (...) {
            g_active->busy_ = false;
            try {
                log::error("unexpected error while handling a keyboard event");
            } catch (...) {  // logging allocates; nothing may unwind into user32
            }
        }
    }
    return ::CallNextHookEx(nullptr, code, wparam, lparam);
}

bool WinKeyboardInterceptor::handle(const KBDLLHOOKSTRUCT& event) {
    const std::optional<KeyEvent> key =
        to_key_event({event.vkCode, event.scanCode, event.flags, event.dwExtraInfo});
    // The handler is not reentrant. Another physical event can only arrive while it injects if Windows
    // has already given up waiting for us (LowLevelHooksTimeout).
    if (!key || busy_) {
        return false;
    }
    busy_ = true;
    const Decision decision = handler_->on_key_event(*key);
    busy_ = false;
    return decision == Decision::Suppress && !dry_run_;
}

}  // namespace kds::windows
