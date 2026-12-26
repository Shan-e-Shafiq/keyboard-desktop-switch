// SPDX-License-Identifier: MIT
#pragma once

#include <windows.h>

#include "desktop_switch/keyboard_io.h"

namespace kds::windows {

// System-wide keyboard interception with a low-level keyboard hook (WH_KEYBOARD_LL). Runs on the
// thread that installs it, which must pump messages. Only events from physical keyboards reach the
// handler (anything with LLKHF_INJECTED passes untouched).
class WinKeyboardInterceptor final : public IKeyboardInterceptor {
public:
    WinKeyboardInterceptor() = default;
    ~WinKeyboardInterceptor() override;
    WinKeyboardInterceptor(const WinKeyboardInterceptor&) = delete;
    WinKeyboardInterceptor& operator=(const WinKeyboardInterceptor&) = delete;

    InterceptorStartResult start(IKeyEventHandler& handler) override;
    void stop() noexcept override;
    [[nodiscard]] bool is_active() const noexcept override { return hook_ != nullptr; }

    // Dry run: events reach the handler but are never blocked.
    void set_dry_run(bool dry_run) noexcept { dry_run_ = dry_run; }

private:
    static LRESULT CALLBACK hook_proc(int code, WPARAM wparam, LPARAM lparam);
    bool handle(const KBDLLHOOKSTRUCT& event);  // true = block the event

    IKeyEventHandler* handler_ = nullptr;
    HHOOK hook_ = nullptr;
    bool dry_run_ = false;
    bool busy_ = false;
};

}  // namespace kds::windows
