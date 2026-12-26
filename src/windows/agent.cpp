// SPDX-License-Identifier: MIT
//
// The per-session agent: owns the low-level keyboard hook and the remap engine, on one thread that
// pumps messages as WH_KEYBOARD_LL requires. Launched by the service in every interactive session
// (low-level hooks only see input of the desktop they run on, so the Session 0 service cannot hook the
// user's keyboard itself), or directly with `keyboard-desktop-switch run`.
#include "windows/agent.h"

#include <wtsapi32.h>

#include <ctime>
#include <type_traits>

#include "desktop_switch/keymap.h"
#include "desktop_switch/remap_engine.h"
#include "kds/build_info.h"
#include "windows/keyboard_interceptor.h"
#include "windows/keyboard_output.h"
#include "windows/win_util.h"

namespace kds::windows {
namespace {

constexpr const wchar_t* kStatusSectionName = L"Local\\keyboard-desktop-switch-status";
static_assert(std::is_trivially_copyable_v<AgentStatus>);

HANDLE g_console_stop = nullptr;  // for the console control handler (runs on another thread)

BOOL WINAPI console_handler(DWORD type) {
    ::SetEvent(g_console_stop);
    if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT) {
        // The console is closing: Windows ends the process as soon as this returns, so give the main
        // thread time to release injected keys. It ends the process itself when done.
        ::Sleep(5000);
    }
    return TRUE;
}

// false while the lock screen or a UAC prompt has the keyboard; SendInput does not work then.
bool desktop_receives_input() {
    BOOL receives = TRUE;
    DWORD size = 0;
    return !::GetUserObjectInformationW(::GetThreadDesktop(::GetCurrentThreadId()), UOI_IO, &receives,
                                        sizeof receives, &size) ||
           receives;
}

class Agent {
public:
    explicit Agent(const AgentOptions& options) : options_(options), engine_(keymap(), output_) {}

    int run();

private:
    static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
    static void CALLBACK on_desktop_switch(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    int pump(HANDLE stop);
    bool start_hook();
    void stop_hook();
    void create_window();
    void create_status_section();
    void publish_status();

    // Why the hook must be reinstalled, or nullptr. Set by the callbacks and acted on by pump(): they
    // can run nested inside a hook call, where the engine must not be touched.
    static inline const char* restart_reason_ = nullptr;

    AgentOptions options_;
    WinKeyboardOutput output_;
    RemapEngine engine_;
    WinKeyboardInterceptor interceptor_;  // after engine_: unhooks before the engine is destroyed
    HWND window_ = nullptr;
    bool quit_ = false;
    UniqueHandle section_;
    AgentStatus* shared_ = nullptr;
    AgentStatus status_;
};

bool Agent::start_hook() {
    const InterceptorStartResult result = interceptor_.start(engine_);
    if (!result.ok()) {
        log::error("cannot intercept keyboard events: ", result.error);
    }
    return result.ok();
}

// Unhook first: a key arriving between the two steps would leave its injected target down.
void Agent::stop_hook() {
    interceptor_.stop();
    engine_.reset();
}

LRESULT CALLBACK Agent::window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* self = reinterpret_cast<Agent*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    if (self != nullptr) {
        switch (message) {
            case WM_WTSSESSION_CHANGE:
                if (wparam == WTS_SESSION_UNLOCK) {
                    restart_reason_ = "session unlocked";
                }
                return 0;
            case WM_POWERBROADCAST:
                if (wparam == PBT_APMRESUMEAUTOMATIC || wparam == PBT_APMRESUMESUSPEND) {
                    restart_reason_ = "resumed from sleep";
                }
                return TRUE;
            case WM_ENDSESSION:
                self->quit_ = self->quit_ || wparam != 0;
                return 0;
            case WM_CLOSE:
                self->quit_ = true;
                return 0;
            default:
                break;
        }
    }
    return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

// To the secure desktop or back. Pressing Ctrl+Shift+Enter in the Start menu opens a UAC prompt with the
// modifiers still held; their release goes there unseen and would leave the injected one down. Only the
// way there counts, which leaves the restart pending until we are back: a switch of *virtual* desktops
// must never reset the state, or holding Ctrl for a second switch would stop working.
void CALLBACK Agent::on_desktop_switch(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (!desktop_receives_input()) {
        restart_reason_ = "returned from the secure desktop";
    }
}

void Agent::create_window() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = &Agent::window_proc;
    wc.hInstance = ::GetModuleHandleW(nullptr);
    wc.lpszClassName = L"KeyboardDesktopSwitchAgent";
    ::RegisterClassExW(&wc);
    // A hidden top-level window (never shown): message-only windows receive neither power
    // broadcasts nor end-session messages.
    window_ = ::CreateWindowExW(0, wc.lpszClassName, L"keyboard-desktop-switch", WS_OVERLAPPED, 0, 0, 0, 0, nullptr,
                                nullptr, wc.hInstance, this);
    if (window_ == nullptr) {
        log::warning("cannot create the notification window: ", last_error_message());
    } else if (!::WTSRegisterSessionNotification(window_, NOTIFY_FOR_THIS_SESSION)) {
        log::warning("cannot watch for session unlock: ", last_error_message());
    }
}

void Agent::create_status_section() {
    section_.reset(::CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(AgentStatus),
                                        kStatusSectionName));
    if (section_) {
        // Stays mapped until the process exits.
        shared_ = static_cast<AgentStatus*>(::MapViewOfFile(section_.get(), FILE_MAP_WRITE, 0, 0, sizeof(AgentStatus)));
    }
    if (shared_ == nullptr) {
        log::warning("cannot publish counters for 'status': ", last_error_message());
    }
}

void Agent::publish_status() {
    if (shared_ != nullptr) {
        status_.hook_active = interceptor_.is_active();
        status_.counters = engine_.counters();
        *shared_ = status_;
    }
}

int Agent::pump(HANDLE stop) {
    const HANDLE handles[] = {stop, options_.reload_event};
    const DWORD handle_count = options_.reload_event != nullptr ? 2 : 1;
    while (!quit_) {
        publish_status();
        const DWORD result =
            ::MsgWaitForMultipleObjectsEx(handle_count, handles, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        // Abandoned: the service died without stopping us (see AgentProcess in service.cpp).
        if (result == WAIT_OBJECT_0 || result == WAIT_ABANDONED_0) {
            return kAgentExitOk;
        }
        if (result == WAIT_FAILED) {
            log::error("wait failed: ", last_error_message());
            return kAgentExitFailure;
        }
        if (handle_count == 2 && result == WAIT_OBJECT_0 + 1) {
            log::info("reload requested: resetting state");
            restart_reason_ = "reload";
        }
        // Pump messages: this is where the system runs our low-level hook procedure.
        MSG msg;
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quit_ = true;
                break;
            }
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        // Windows silently removes low-level hooks that time out too often, and key events during a
        // lock screen, UAC prompt or sleep never reach us. Reinstalling at these points keeps the
        // remaps alive and their state fresh. While our desktop has no input this stays pending, as the
        // releases could not be injected; the desktop switch back wakes us up again.
        if (restart_reason_ != nullptr && desktop_receives_input()) {
            log::debug("reinstalling keyboard hook (", restart_reason_, ")");
            restart_reason_ = nullptr;
            stop_hook();
            if (!start_hook()) {
                return kAgentExitFailure;
            }
        }
    }
    return kAgentExitOk;
}

int Agent::run() {
    const UniqueHandle instance(::CreateMutexW(nullptr, FALSE, kAgentMutexName));
    const DWORD error = ::GetLastError();
    // Access denied: it belongs to an agent with more rights than this process (kElevatedAgent).
    if (error == ERROR_ALREADY_EXISTS || (!instance && error == ERROR_ACCESS_DENIED)) {
        log::error("not starting: an agent is already running in this session");
        return kAgentExitAlreadyRunning;
    }
    if (!instance) {
        log::error("cannot create the instance mutex: ", error_message(error));
        return kAgentExitFailure;
    }

    HANDLE stop = options_.stop_event;
    if (stop == nullptr) {
        // Never closed: the console handler may use it until the process is gone.
        stop = g_console_stop = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        ::SetConsoleCtrlHandler(&console_handler, TRUE);
    }

    if (options_.log_level) {
        log::logger().set_level(*options_.log_level);
    }
    log::info(build::kProgramName, ' ', build::kVersion, " starting (pid ", ::GetCurrentProcessId(), ") with ",
              keymap().keys.size() + keymap().chords.size(), " remap rules",
              options_.dry_run ? ", dry run" : "");
    output_.set_dry_run(options_.dry_run);
    interceptor_.set_dry_run(options_.dry_run);
    status_.pid = ::GetCurrentProcessId();
    status_.dry_run = options_.dry_run;
    status_.started_at = std::time(nullptr);

    create_status_section();
    create_window();
    const HWINEVENTHOOK desktop_hook =
        ::SetWinEventHook(EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH, nullptr, &Agent::on_desktop_switch, 0,
                          0, WINEVENT_OUTOFCONTEXT);

    if (!options_.dry_run) {
        output_.release_modifiers();
    }
    const int exit_code = start_hook() ? pump(stop) : kAgentExitFailure;

    stop_hook();
    if (desktop_hook != nullptr) {
        ::UnhookWinEvent(desktop_hook);
    }
    if (window_ != nullptr) {
        ::WTSUnRegisterSessionNotification(window_);
        ::DestroyWindow(window_);
    }
    const Counters& counters = engine_.counters();
    log::info("stopped: ", counters.remapped_keys, " keys remapped, ", counters.desktop_switches,
              " desktop switches, ", counters.injection_failures, " injection failures");
    return exit_code;
}

}  // namespace

int run_agent(const AgentOptions& options) {
    Agent agent(options);
    return agent.run();
}

std::optional<AgentStatus> read_agent_status() {
    const UniqueHandle section(::OpenFileMappingW(FILE_MAP_READ, FALSE, kStatusSectionName));
    if (!section) {
        return std::nullopt;
    }
    const void* view = ::MapViewOfFile(section.get(), FILE_MAP_READ, 0, 0, sizeof(AgentStatus));
    if (view == nullptr) {
        return std::nullopt;
    }
    const AgentStatus status = *static_cast<const AgentStatus*>(view);  // may be torn: only counters
    ::UnmapViewOfFile(view);
    return status;
}

}  // namespace kds::windows
