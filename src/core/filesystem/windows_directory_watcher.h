#pragma once

#include "core/filesystem/file_system_adapter.h"
#include <thread>
#include <array>
#include <atomic>

namespace bm {

class WindowsDirectoryWatcher {
public:
    ~WindowsDirectoryWatcher() { stop(); }
    void start(const std::string& directory, std::function<void(DWORD)> callback,
               const std::wstring& filename = {});
    void stop() noexcept;
private:
    void issue();
    bool matches(DWORD bytes) const noexcept;
    std::wstring filter;
    void watchLoop() noexcept;
    FileHandle directory, event, stopping;
    OVERLAPPED operation{};
    alignas(DWORD) std::array<uint8_t, 32768> buffer{};
    std::function<void(DWORD)> notify;
    std::thread thread;
};

} // namespace bm
