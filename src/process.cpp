#include "process.hpp"

#include <tlhelp32.h>

#include <algorithm>
#include <cwctype>
#include <vector>

namespace wraith {
namespace {

bool iequals(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    }
    return true;
}

uint32_t find_pid(std::wstring_view exe_name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    uint32_t found = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (iequals(pe.szExeFile, exe_name)) {
                found = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

void enable_debug_privilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return;
    }
    LUID luid{};
    if (LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    }
    CloseHandle(token);
}

}  // namespace

bool Process::open(std::wstring_view exe_name, std::string& err) {
    close();
    enable_debug_privilege();

    const uint32_t pid = find_pid(exe_name);
    if (pid == 0) {
        err = "process not running";
        return false;
    }
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, pid);
    if (!h) {
        err = "OpenProcess failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    handle_ = h;
    pid_ = pid;
    return true;
}

void Process::close() {
    if (handle_) {
        CloseHandle(handle_);
        handle_ = nullptr;
    }
    pid_ = 0;
}

bool Process::alive() const {
    if (!handle_) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(handle_, &code)) return false;
    return code == STILL_ACTIVE;
}

uintptr_t Process::module_base(std::wstring_view module_name) const {
    if (!handle_) return 0;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid_);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    uintptr_t base = 0;
    if (Module32FirstW(snap, &me)) {
        do {
            if (iequals(me.szModule, module_name)) {
                base = reinterpret_cast<uintptr_t>(me.modBaseAddr);
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return base;
}

bool Process::read_raw(uintptr_t address, void* out, size_t size) const {
    if (!handle_ || address == 0 || out == nullptr || size == 0 || size > (1u << 20)) {
        return false;
    }
    SIZE_T got = 0;
    if (!ReadProcessMemory(handle_, reinterpret_cast<const void*>(address), out, size, &got)) {
        return false;
    }
    return got == size;
}

}  // namespace wraith
