// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <span>
#include <string>

#include "desktop_switch/key_event.h"

namespace kds {

// Injects key events (SendInput on Windows).
class IKeyboardOutput {
public:
    virtual ~IKeyboardOutput() = default;

    // Injects `strokes` in order, synchronously. Returns how many were delivered, counted from the
    // front; fewer than strokes.size() means injection was blocked.
    virtual std::size_t emit(std::span<const KeyStroke> strokes) = 0;
};

enum class Decision {
    Pass,      // let the original event continue unchanged
    Suppress,  // swallow it
};

// Receives physical key events from an interceptor and decides their fate.
class IKeyEventHandler {
public:
    virtual Decision on_key_event(const KeyEvent& event) = 0;

protected:
    ~IKeyEventHandler() = default;
};

struct InterceptorStartResult {
    std::string error;  // empty on success

    [[nodiscard]] bool ok() const noexcept { return error.empty(); }
};

// Source of physical key events. Implementations must remove their interception mechanism in stop()
// and in their destructor (RAII), so the keyboard can never stay captured.
class IKeyboardInterceptor {
public:
    virtual ~IKeyboardInterceptor() = default;

    virtual InterceptorStartResult start(IKeyEventHandler& handler) = 0;
    virtual void stop() noexcept = 0;
    [[nodiscard]] virtual bool is_active() const noexcept = 0;
};

}  // namespace kds
