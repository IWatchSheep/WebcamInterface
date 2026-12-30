#include "probe.hpp"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <psapi.h>

ProcessUse process_use() {
    ProcessUse result;
    DWORD handles{};
    if (GetProcessHandleCount(GetCurrentProcess(), &handles)) {
        result.handles = handles;
    }
    PROCESS_MEMORY_COUNTERS_EX memory{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
        result.private_bytes = memory.PrivateUsage;
    }
    return result;
}

#else

#include <filesystem>
#include <fstream>

ProcessUse process_use() {
    ProcessUse result;
    std::error_code error;
    for (std::filesystem::directory_iterator entry("/proc/self/fd", error), end; !error && entry != end;
         entry.increment(error)) {
        ++result.handles;
    }
    std::ifstream file("/proc/self/status");
    for (std::string word; file >> word;) {
        if (word == "RssAnon:") {
            std::uint64_t kilobytes{};
            file >> kilobytes;
            result.private_bytes = kilobytes * 1024U;
        }
    }
    return result;
}

#endif
