#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace wraith {

// Read-only handle to the game process. No thread, no allocation, no write.
class Process {
public:
    Process() = default;
    ~Process() { close(); }
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;

    bool open(std::wstring_view exe_name, std::string& err);
    void close();
    bool alive() const;

    uintptr_t module_base(std::wstring_view module_name) const;

    // Fails closed: a short read leaves `out` untouched.
    bool read_raw(uintptr_t address, void* out, size_t size) const;

    template <typename T>
    bool read(uintptr_t address, T& out) const {
        return read_raw(address, &out, sizeof(T));
    }

    uint32_t pid() const { return pid_; }

private:
    HANDLE handle_ = nullptr;
    uint32_t pid_ = 0;
};

}  // namespace wraith
