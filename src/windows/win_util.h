// SPDX-License-Identifier: MIT
#pragma once

#include <windows.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace kds::windows {

// Owning kernel HANDLE (CloseHandle). Treats both nullptr and INVALID_HANDLE_VALUE as empty.
class UniqueHandle {
public:
    UniqueHandle() noexcept = default;
    explicit UniqueHandle(HANDLE h) noexcept : handle_(h) {}
    ~UniqueHandle() { reset(); }
    UniqueHandle(UniqueHandle&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            reset(std::exchange(other.handle_, nullptr));
        }
        return *this;
    }
    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    [[nodiscard]] HANDLE get() const noexcept { return handle_; }
    [[nodiscard]] bool valid() const noexcept { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }
    explicit operator bool() const noexcept { return valid(); }
    void reset(HANDLE h = nullptr) noexcept {
        if (valid()) {
            ::CloseHandle(handle_);
        }
        handle_ = h;
    }

private:
    HANDLE handle_ = nullptr;
};

// Owning service-control-manager handle (CloseServiceHandle).
class ServiceHandle {
public:
    ServiceHandle() noexcept = default;
    explicit ServiceHandle(SC_HANDLE h) noexcept : handle_(h) {}
    ~ServiceHandle() {
        if (handle_ != nullptr) {
            ::CloseServiceHandle(handle_);
        }
    }
    ServiceHandle(ServiceHandle&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
    ServiceHandle& operator=(ServiceHandle&& other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                ::CloseServiceHandle(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }
    ServiceHandle(const ServiceHandle&) = delete;
    ServiceHandle& operator=(const ServiceHandle&) = delete;

    [[nodiscard]] SC_HANDLE get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    SC_HANDLE handle_ = nullptr;
};

[[nodiscard]] std::wstring widen(std::string_view utf8);
[[nodiscard]] std::string narrow(std::wstring_view wide);

// "message (code N)" for a Win32 error code.
[[nodiscard]] std::string error_message(DWORD error);
[[nodiscard]] std::string last_error_message();

struct Paths {
    std::filesystem::path program_data_dir;  // %ProgramData%\keyboard-desktop-switch
    std::filesystem::path service_log;       // logs\service.log below it
    std::filesystem::path user_log;          // %LOCALAPPDATA%\keyboard-desktop-switch\agent.log
    std::filesystem::path program_files_dir; // %ProgramFiles%\keyboard-desktop-switch
};

[[nodiscard]] Paths paths();

[[nodiscard]] std::optional<std::filesystem::path> current_executable();

// Creates the program data and service log directories, or takes over existing ones, with an explicit
// ACL: SYSTEM and Administrators full control, Users read-only. Fails if one of them, or anything in
// them, belongs to somebody else: every user may create folders in %ProgramData%, and LocalSystem must
// not write through whatever they planted there. Needs administrator rights.
[[nodiscard]] bool prepare_service_log_directory(const Paths& p, std::string& error);

[[nodiscard]] bool is_elevated();

inline constexpr const wchar_t* kServiceName = L"keyboard-desktop-switch";
inline constexpr const wchar_t* kServiceDisplayName = L"Keyboard Desktop Switch";
inline constexpr const wchar_t* kAgentMutexName = L"Local\\keyboard-desktop-switch-agent";

}  // namespace kds::windows
