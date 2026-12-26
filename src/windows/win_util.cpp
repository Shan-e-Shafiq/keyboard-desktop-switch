// SPDX-License-Identifier: MIT
#include "windows/win_util.h"

#include <aclapi.h>
#include <knownfolders.h>
#include <sddl.h>
#include <shlobj.h>

#include <vector>

#include "kds/build_info.h"

namespace kds::windows {

std::wstring widen(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int size = ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(size > 0 ? size : 0), L'\0');
    if (size > 0) {
        ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), size);
    }
    return out;
}

std::string narrow(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int size =
        ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(size > 0 ? size : 0), '\0');
    if (size > 0) {
        ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), size, nullptr,
                              nullptr);
    }
    return out;
}

std::string error_message(DWORD error) {
    wchar_t* buffer = nullptr;
    const DWORD length = ::FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0,
        reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    std::string text = length > 0 ? narrow(std::wstring_view(buffer, length)) : std::string("unknown error");
    if (buffer != nullptr) {
        ::LocalFree(buffer);
    }
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ' || text.back() == '.')) {
        text.pop_back();
    }
    return text + " (code " + std::to_string(error) + ")";
}

std::string last_error_message() {
    return error_message(::GetLastError());
}

namespace {

std::filesystem::path known_folder(REFKNOWNFOLDERID id, const wchar_t* fallback_env) {
    PWSTR path = nullptr;
    std::filesystem::path result;
    if (SUCCEEDED(::SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &path)) && path != nullptr) {
        result = path;
    } else {
        wchar_t buffer[MAX_PATH] = {};
        if (::GetEnvironmentVariableW(fallback_env, buffer, MAX_PATH) > 0) {
            result = buffer;
        }
    }
    ::CoTaskMemFree(path);
    return result;
}

// The object itself, not what a junction or symbolic link points to.
UniqueHandle open_object(const std::filesystem::path& path, DWORD access) {
    return UniqueHandle(::CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                                      nullptr));
}

// Owned by SYSTEM or Administrators (an owner can always rewrite the ACL) and not a link.
bool is_trusted(const UniqueHandle& object) {
    FILE_ATTRIBUTE_TAG_INFO info{};
    if (!object || !::GetFileInformationByHandleEx(object.get(), FileAttributeTagInfo, &info, sizeof info) ||
        (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return false;
    }
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (::GetSecurityInfo(object.get(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr,
                          &descriptor) != ERROR_SUCCESS) {
        return false;
    }
    const bool trusted =
        ::IsWellKnownSid(owner, WinLocalSystemSid) || ::IsWellKnownSid(owner, WinBuiltinAdministratorsSid);
    ::LocalFree(descriptor);
    return trusted;
}

bool protect_directory(const std::filesystem::path& dir, PSECURITY_DESCRIPTOR descriptor, std::string& error) {
    const std::string name = narrow(dir.wstring());
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    if (!::CreateDirectoryW(dir.c_str(), &attributes) && ::GetLastError() != ERROR_ALREADY_EXISTS) {
        error = "cannot create " + name + ": " + last_error_message();
        return false;
    }
    const UniqueHandle handle = open_object(dir, READ_CONTROL | WRITE_DAC | FILE_READ_ATTRIBUTES);
    if (!handle) {
        error = "cannot open " + name + ": " + last_error_message();
        return false;
    }
    bool trusted = is_trusted(handle);
    if (trusted) {
        if (!::SetKernelObjectSecurity(handle.get(), DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                       descriptor)) {
            error = "cannot secure " + name + ": " + last_error_message();
            return false;
        }
        // Only now can users no longer add entries. Look for those they added under an earlier, looser ACL.
        for (const auto& entry : std::filesystem::directory_iterator(dir)) {
            trusted = trusted && is_trusted(open_object(entry.path(), READ_CONTROL | FILE_READ_ATTRIBUTES));
        }
    }
    if (!trusted) {
        error = name + " or something in it was not created by an administrator. Check its contents, delete it and "
                       "try again";
    }
    return trusted;
}

}  // namespace

Paths paths() {
    const std::wstring name = widen(build::kProgramName);
    Paths p;
    p.program_data_dir = known_folder(FOLDERID_ProgramData, L"ProgramData") / name;
    p.service_log = p.program_data_dir / L"logs" / L"service.log";
    p.user_log = known_folder(FOLDERID_LocalAppData, L"LOCALAPPDATA") / name / L"agent.log";
    p.program_files_dir = known_folder(FOLDERID_ProgramFiles, L"ProgramFiles") / name;
    return p;
}

std::optional<std::filesystem::path> current_executable() {
    std::vector<wchar_t> buffer(MAX_PATH);
    while (true) {
        const DWORD n = ::GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (n == 0) {
            return std::nullopt;
        }
        if (n < buffer.size()) {
            return std::filesystem::path(std::wstring(buffer.data(), n));
        }
        buffer.resize(buffer.size() * 2);
    }
}

bool prepare_service_log_directory(const Paths& p, std::string& error) {
    // Owner Administrators, whoever creates it. P: protected (no inheritance from %ProgramData%, which
    // lets every user create files). SYSTEM and Administrators: full control. Users: read and execute.
    const wchar_t* sddl = L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;BU)";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &descriptor, nullptr)) {
        error = "cannot build security descriptor: " + last_error_message();
        return false;
    }
    const bool ok = protect_directory(p.program_data_dir, descriptor, error) &&
                    protect_directory(p.service_log.parent_path(), descriptor, error);
    ::LocalFree(descriptor);
    return ok;
}

bool is_elevated() {
    HANDLE token = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    const bool elevated =
        ::GetTokenInformation(token, TokenElevation, &elevation, sizeof elevation, &size) && elevation.TokenIsElevated;
    ::CloseHandle(token);
    return elevated;
}

}  // namespace kds::windows
