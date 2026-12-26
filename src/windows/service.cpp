// SPDX-License-Identifier: MIT
#include "windows/service.h"

#include <windows.h>

#include <userenv.h>
#include <wtsapi32.h>

#include <algorithm>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <stdexcept>
#include <vector>

#include "common/logging.h"
#include "desktop_switch/keymap.h"
#include "kds/build_info.h"
#include "windows/agent.h"
#include "windows/win_util.h"

namespace kds::windows {
namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kMinRestartDelay = std::chrono::seconds(1);
constexpr auto kMaxRestartDelay = std::chrono::seconds(60);
constexpr auto kStableRun = std::chrono::minutes(5);
constexpr DWORD kAgentStopTimeoutMs = 3000;
constexpr DWORD kAgentKillTimeoutMs = 1000;

struct AgentProcess {
    UniqueHandle process;  // empty while no agent runs
    // Stops the agent when it can be acquired. A mutex owned by the supervisor thread, not an event: if
    // the service dies it becomes abandoned, so no agent outlives the service (and its upgrade).
    UniqueHandle stop_mutex;
    UniqueHandle reload_event;
    Clock::time_point started{};
    Clock::time_point restart_at{};  // when a failed agent may be started again
    std::chrono::seconds backoff = kMinRestartDelay;
    bool logged_off = false;  // the session is ending: forget it when the agent has exited
};

enum class LaunchResult { Started, NoUser, Failed };

class Supervisor {
public:
    Supervisor()
        : stop_(::CreateEventW(nullptr, TRUE, FALSE, nullptr)), wake_(::CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
        if (!stop_ || !wake_) {
            throw std::runtime_error("CreateEvent failed: " + last_error_message());
        }
    }

    // Called on the SCM dispatcher thread.
    void request_stop() { ::SetEvent(stop_.get()); }
    void request_reload() {
        std::lock_guard lock(mutex_);
        reload_requested_ = true;
        ::SetEvent(wake_.get());
    }
    void session_changed(DWORD event, DWORD session) {
        std::lock_guard lock(mutex_);
        session_events_.emplace_back(event, session);
        ::SetEvent(wake_.get());
    }

    void run();

private:
    void ensure_agent(DWORD session);
    LaunchResult launch(DWORD session, AgentProcess& agent);
    void reap(DWORD session);
    void stop_all();
    void process_requests();

    UniqueHandle stop_;
    UniqueHandle wake_;
    std::mutex mutex_;
    std::deque<std::pair<DWORD, DWORD>> session_events_;
    bool reload_requested_ = false;
    std::map<DWORD, AgentProcess> agents_;
};

void back_off(AgentProcess& agent) {
    agent.restart_at = Clock::now() + agent.backoff;
    agent.backoff = std::min(agent.backoff * 2, kMaxRestartDelay);
}

LaunchResult Supervisor::launch(DWORD session, AgentProcess& agent) {
    HANDLE user_token = nullptr;
    if (!::WTSQueryUserToken(session, &user_token)) {
        const DWORD error = ::GetLastError();
        // Nobody is logged on in that session (yet), or the session itself is gone.
        if (error == ERROR_NO_TOKEN || error == ERROR_FILE_NOT_FOUND || error == ERROR_CTX_WINSTATION_NOT_FOUND) {
            return LaunchResult::NoUser;
        }
        log::error("WTSQueryUserToken failed for session ", session, ": ", error_message(error));
        return LaunchResult::Failed;
    }
    UniqueHandle user(user_token);

    if constexpr (kElevatedAgent) {
        // With UAC, an administrator's session runs on a filtered token linked to the full one.
        TOKEN_ELEVATION_TYPE type{};
        TOKEN_LINKED_TOKEN linked{};
        DWORD size = 0;
        if (!::GetTokenInformation(user.get(), TokenElevationType, &type, sizeof type, &size) ||
            (type == TokenElevationTypeLimited &&
             !::GetTokenInformation(user.get(), TokenLinkedToken, &linked, sizeof linked, &size))) {
            log::error("cannot get the elevated token for session ", session, ": ", last_error_message());
            return LaunchResult::Failed;
        }
        if (type == TokenElevationTypeLimited) {
            user.reset(linked.LinkedToken);
        }
    }

    HANDLE primary_token = nullptr;
    if (!::DuplicateTokenEx(user.get(), MAXIMUM_ALLOWED, nullptr, SecurityIdentification, TokenPrimary,
                            &primary_token)) {
        log::error("DuplicateTokenEx failed for session ", session, ": ", last_error_message());
        return LaunchResult::Failed;
    }
    const UniqueHandle primary(primary_token);

    const auto exe = current_executable();
    if (!exe) {
        log::error("cannot determine the service executable path");
        return LaunchResult::Failed;
    }

    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    UniqueHandle stop_mutex(::CreateMutexW(&inheritable, TRUE, nullptr));
    UniqueHandle reload_event(::CreateEventW(&inheritable, FALSE, FALSE, nullptr));
    if (!stop_mutex || !reload_event) {
        log::error("cannot create the agent's stop and reload signals: ", last_error_message());
        return LaunchResult::Failed;
    }

    // Only these two handles are inherited by the agent.
    HANDLE inherited[2] = {stop_mutex.get(), reload_event.get()};
    SIZE_T attribute_size = 0;
    ::InitializeProcThreadAttributeList(nullptr, 1, 0, &attribute_size);
    std::vector<std::byte> attribute_buffer(attribute_size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attribute_buffer.data());
    if (!::InitializeProcThreadAttributeList(attributes, 1, 0, &attribute_size) ||
        !::UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof inherited,
                                     nullptr, nullptr)) {
        log::error("cannot prepare agent process attributes: ", last_error_message());
        return LaunchResult::Failed;
    }

    std::wstring command = L"\"" + exe->wstring() + L"\" windows-agent --stop-event " +
                           std::to_wstring(reinterpret_cast<std::uintptr_t>(stop_mutex.get())) + L" --reload-event " +
                           std::to_wstring(reinterpret_cast<std::uintptr_t>(reload_event.get()));
    wchar_t desktop[] = L"winsta0\\default";
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    startup.StartupInfo.lpDesktop = desktop;
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION info{};
    void* environment = nullptr;
    ::CreateEnvironmentBlock(&environment, primary.get(), FALSE);
    const BOOL created = ::CreateProcessAsUserW(
        primary.get(), exe->c_str(), command.data(), nullptr, nullptr, TRUE,
        CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, environment, nullptr,
        &startup.StartupInfo, &info);
    const DWORD error = ::GetLastError();
    if (environment != nullptr) {
        ::DestroyEnvironmentBlock(environment);
    }
    ::DeleteProcThreadAttributeList(attributes);
    if (!created) {
        log::error("cannot start the agent in session ", session, ": ", error_message(error));
        return LaunchResult::Failed;
    }
    ::CloseHandle(info.hThread);
    agent.process.reset(info.hProcess);
    agent.stop_mutex = std::move(stop_mutex);
    agent.reload_event = std::move(reload_event);
    agent.started = Clock::now();
    log::info("started agent (pid ", info.dwProcessId, ") in session ", session);
    return LaunchResult::Started;
}

void Supervisor::ensure_agent(DWORD session) {
    if (session == 0) {
        return;  // services session: no interactive desktop
    }
    AgentProcess& agent = agents_[session];
    if (agent.process || Clock::now() < agent.restart_at) {
        return;
    }
    // shortcut: 62 sessions at most, because run() waits for all agents in one call. The others get no
    // agent until their next logon or unlock, split the wait if a terminal server ever needs more.
    if (agents_.size() > MAXIMUM_WAIT_OBJECTS - 2) {
        log::warning("too many sessions: no agent for session ", session);
        agents_.erase(session);
        return;
    }
    switch (launch(session, agent)) {
        case LaunchResult::Started: break;
        case LaunchResult::NoUser: agents_.erase(session); break;  // a logon event brings it back
        case LaunchResult::Failed: back_off(agent); break;
    }
}

void Supervisor::reap(DWORD session) {
    AgentProcess& agent = agents_[session];
    DWORD code = 0;
    ::GetExitCodeProcess(agent.process.get(), &code);
    agent.process.reset();
    agent.stop_mutex.reset();
    agent.reload_event.reset();
    if (agent.logged_off) {
        log::info("agent in session ", session, " exited at logoff");
        agents_.erase(session);
        return;
    }
    if (Clock::now() - agent.started > kStableRun) {
        agent.backoff = kMinRestartDelay;
    }
    log::warning("agent in session ", session, " exited with code ", code, "; restarting in ", agent.backoff.count(),
                 " s");
    back_off(agent);
}

void Supervisor::process_requests() {
    std::deque<std::pair<DWORD, DWORD>> events;
    bool reload = false;
    {
        std::lock_guard lock(mutex_);
        events.swap(session_events_);
        reload = std::exchange(reload_requested_, false);
    }
    for (const auto& [event, session] : events) {
        const auto known = agents_.find(session);
        switch (event) {
            case WTS_SESSION_LOGON:
            case WTS_SESSION_UNLOCK:
            case WTS_CONSOLE_CONNECT:
            case WTS_REMOTE_CONNECT:
                if (known != agents_.end()) {
                    known->second.restart_at = {};
                    known->second.logged_off = false;
                }
                ensure_agent(session);
                break;
            case WTS_SESSION_LOGOFF:
            case WTS_SESSION_TERMINATE:
                // The agent ends with the session; do not restart it there.
                if (known != agents_.end()) {
                    if (known->second.process) {
                        known->second.logged_off = true;
                    } else {
                        agents_.erase(known);
                    }
                }
                break;
            default:
                break;
        }
    }
    if (reload) {
        for (auto& [session, agent] : agents_) {
            if (agent.process) {
                ::SetEvent(agent.reload_event.get());
            }
        }
    }
}

void Supervisor::stop_all() {
    std::vector<HANDLE> processes;
    for (auto& [session, agent] : agents_) {
        if (agent.process) {
            ::ReleaseMutex(agent.stop_mutex.get());  // graceful: the agent releases injected keys first
            processes.push_back(agent.process.get());
        }
    }
    if (!processes.empty()) {
        const auto count = static_cast<DWORD>(processes.size());
        if (::WaitForMultipleObjects(count, processes.data(), TRUE, kAgentStopTimeoutMs) == WAIT_TIMEOUT) {
            for (HANDLE process : processes) {
                ::TerminateProcess(process, 1);  // no effect on those that have exited
            }
            // Asynchronous. Whoever stopped the service may want to replace the executable next.
            ::WaitForMultipleObjects(count, processes.data(), TRUE, kAgentKillTimeoutMs);
        }
    }
    agents_.clear();
}

void Supervisor::run() {
    // Sessions that already exist (the service may start after users logged on).
    WTS_SESSION_INFOW* sessions = nullptr;
    DWORD count = 0;
    if (::WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &sessions, &count)) {
        for (DWORD i = 0; i < count; ++i) {
            if (sessions[i].State == WTSActive || sessions[i].State == WTSDisconnected ||
                sessions[i].State == WTSConnected) {
                ensure_agent(sessions[i].SessionId);
            }
        }
        ::WTSFreeMemory(sessions);
    }

    while (true) {
        std::vector<HANDLE> handles{stop_.get(), wake_.get()};
        std::vector<DWORD> owners;
        auto next_restart = Clock::time_point::max();
        for (auto& [session, agent] : agents_) {
            if (agent.process) {
                handles.push_back(agent.process.get());
                owners.push_back(session);
            } else {
                next_restart = std::min(next_restart, agent.restart_at);
            }
        }
        DWORD timeout = INFINITE;
        if (next_restart != Clock::time_point::max()) {
            const auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(next_restart - Clock::now());
            timeout = static_cast<DWORD>(std::clamp<long long>(wait.count(), 0, 60'000));
        }
        const DWORD result = ::WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), FALSE,
                                                      timeout);
        if (result == WAIT_OBJECT_0) {
            break;
        }
        if (result == WAIT_OBJECT_0 + 1) {
            process_requests();
        } else if (result >= WAIT_OBJECT_0 + 2 && result < WAIT_OBJECT_0 + handles.size()) {
            reap(owners[result - WAIT_OBJECT_0 - 2]);
        } else if (result == WAIT_FAILED) {
            log::error("WaitForMultipleObjects failed: ", last_error_message());
            ::Sleep(1000);
        }
        // Restart agents whose back-off elapsed, in sessions that still have a user.
        std::vector<DWORD> due;
        for (const auto& [session, agent] : agents_) {
            if (!agent.process && Clock::now() >= agent.restart_at) {
                due.push_back(session);
            }
        }
        for (const DWORD session : due) {
            ensure_agent(session);
        }
    }
    stop_all();
}

// ---------------------------------------------------------------------------------------------
// Service control manager plumbing
// ---------------------------------------------------------------------------------------------

SERVICE_STATUS_HANDLE g_status_handle = nullptr;
SERVICE_STATUS g_status{};
Supervisor* g_supervisor = nullptr;

void report_status(DWORD state, DWORD exit_code = NO_ERROR, DWORD wait_hint = 0) {
    static DWORD checkpoint = 1;
    g_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_status.dwCurrentState = state;
    g_status.dwWin32ExitCode = exit_code;
    g_status.dwWaitHint = wait_hint;
    g_status.dwControlsAccepted =
        state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN | SERVICE_ACCEPT_SESSIONCHANGE |
                                       SERVICE_ACCEPT_PARAMCHANGE
                                 : 0;
    g_status.dwCheckPoint = (state == SERVICE_RUNNING || state == SERVICE_STOPPED) ? 0 : checkpoint++;
    ::SetServiceStatus(g_status_handle, &g_status);
}

// Controls other than INTERROGATE only arrive once SERVICE_RUNNING is reported, after g_supervisor is set.
DWORD WINAPI control_handler(DWORD control, DWORD event_type, LPVOID event_data, LPVOID) {
    switch (control) {
        case SERVICE_CONTROL_STOP:
        case SERVICE_CONTROL_SHUTDOWN:
            report_status(SERVICE_STOP_PENDING, NO_ERROR, kAgentStopTimeoutMs + kAgentKillTimeoutMs + 2000);
            g_supervisor->request_stop();
            return NO_ERROR;
        case SERVICE_CONTROL_SESSIONCHANGE:
            g_supervisor->session_changed(event_type,
                                          static_cast<const WTSSESSION_NOTIFICATION*>(event_data)->dwSessionId);
            return NO_ERROR;
        case SERVICE_CONTROL_PARAMCHANGE:
            log::info("reload requested");
            g_supervisor->request_reload();
            return NO_ERROR;
        case SERVICE_CONTROL_INTERROGATE:
            return NO_ERROR;
        default:
            return ERROR_CALL_NOT_IMPLEMENTED;
    }
}

void WINAPI service_main(DWORD, LPWSTR*) {
    g_status_handle = ::RegisterServiceCtrlHandlerExW(kServiceName, &control_handler, nullptr);
    if (g_status_handle == nullptr) {
        return;
    }
    report_status(SERVICE_START_PENDING, NO_ERROR, 3000);

    try {
        const Paths p = paths();
        std::string error;
        // Without a trustworthy place for it there is no log, but the service still does its job.
        if (!prepare_service_log_directory(p, error) || !log::logger().use_file(p.service_log)) {
            log::logger().use_stderr();
        }
        log::info(build::kProgramName, ' ', build::kVersion, " service starting");

        static Supervisor supervisor;  // outlives this function: the control handler uses it
        g_supervisor = &supervisor;
        report_status(SERVICE_RUNNING);
        supervisor.run();
    } catch (const std::exception& e) {
        log::error("service failed: ", e.what());
        report_status(SERVICE_STOPPED, ERROR_EXCEPTION_IN_SERVICE);
        return;
    }
    log::info("service stopped");
    report_status(SERVICE_STOPPED);
}

}  // namespace

int run_service() {
    std::wstring name = kServiceName;
    const SERVICE_TABLE_ENTRYW table[] = {{name.data(), &service_main}, {nullptr, nullptr}};
    if (!::StartServiceCtrlDispatcherW(table)) {
        if (::GetLastError() == ERROR_FAILED_SERVICE_CONTROLLER_CONNECT) {
            log::error("'windows-service' is started by the Windows service manager; use "
                       "'keyboard-desktop-switch start' instead");
        } else {
            log::error("StartServiceCtrlDispatcher failed: ", last_error_message());
        }
        return 1;
    }
    return 0;
}

}  // namespace kds::windows
