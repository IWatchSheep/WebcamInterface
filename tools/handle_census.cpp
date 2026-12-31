#include "handle_census.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <psapi.h>
#include <tlhelp32.h>
#include <winternl.h>

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <set>
#include <vector>

namespace {

// Documented in the Windows Driver Kit (PROCESSINFOCLASS) since Windows 8; not in winternl.h.
constexpr auto kProcessHandleInformation = static_cast<PROCESSINFOCLASS>(51);
constexpr NTSTATUS kInfoLengthMismatch = static_cast<NTSTATUS>(0xC0000004L);

struct HandleEntry {
    HANDLE handle;
    ULONG_PTR handle_count;
    ULONG_PTR pointer_count;
    ULONG granted_access;
    ULONG type_index;
    ULONG attributes;
    ULONG reserved;
};

struct HandleSnapshot {
    ULONG_PTR count;
    ULONG_PTR reserved;
    HandleEntry entries[1];
};

std::uint32_t count_threads() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return 0;
    }
    const DWORD self = GetCurrentProcessId();
    std::uint32_t count{};
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID == self) {
            ++count;
        }
    }
    CloseHandle(snapshot);
    return count;
}

// Asks one handle for its type name. Only the type is asked for: asking for an object's name can hang.
bool type_name(HANDLE handle, std::string& name) {
    alignas(8) unsigned char buffer[1024]{};
    ULONG needed{};
    if (NtQueryObject(handle, ObjectTypeInformation, buffer, sizeof(buffer), &needed) < 0) {
        return false;
    }
    const auto* info = reinterpret_cast<const PUBLIC_OBJECT_TYPE_INFORMATION*>(buffer);
    const int length = static_cast<int>(info->TypeName.Length / sizeof(wchar_t));
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, info->TypeName.Buffer, length, nullptr, 0, nullptr, nullptr);
    name.assign(static_cast<std::size_t>(std::max(bytes, 0)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, info->TypeName.Buffer, length, name.data(), bytes, nullptr, nullptr);
    return !name.empty();
}

// Type names never change while the process runs, so each index is asked only once.
std::map<ULONG, std::string>& known_types() {
    static std::map<ULONG, std::string> names;
    return names;
}

bool read_types(std::map<std::string, std::uint32_t>& types) {
    std::vector<unsigned char> buffer(64 * 1024);
    for (int attempt = 0; attempt < 8; ++attempt) {
        ULONG needed{};
        const NTSTATUS status = NtQueryInformationProcess(
            GetCurrentProcess(), kProcessHandleInformation, buffer.data(), static_cast<ULONG>(buffer.size()), &needed);
        if (status == kInfoLengthMismatch) {
            buffer.resize(std::max<std::size_t>(needed + 4096, buffer.size() * 2));
            continue;
        }
        if (status < 0) {
            return false;
        }
        const auto* snapshot = reinterpret_cast<const HandleSnapshot*>(buffer.data());
        auto& names = known_types();
        bool complete = true;
        for (ULONG_PTR index = 0; index < snapshot->count; ++index) {
            const auto& entry = snapshot->entries[index];
            auto found = names.find(entry.type_index);
            if (found == names.end()) {
                std::string name;
                // The handle may have been closed by another thread since the snapshot; then try a later one.
                if (!type_name(entry.handle, name)) {
                    ++types["(closed while counting)"];
                    complete = false;
                    continue;
                }
                found = names.emplace(entry.type_index, std::move(name)).first;
            }
            ++types[found->second];
        }
        return complete;
    }
    return false;
}

} // namespace

HandleCensus take_handle_census() {
    HandleCensus result;
    // The handle total comes first, so that the thread snapshot's own handle is never counted.
    DWORD handles{};
    if (GetProcessHandleCount(GetCurrentProcess(), &handles)) {
        result.handles = handles;
    }
    result.types_complete = read_types(result.types);
    PROCESS_MEMORY_COUNTERS_EX memory{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
        result.private_bytes = memory.PrivateUsage;
    }
    result.threads = count_threads();
    return result;
}

void print_handle_types(
    const char* const* titles, const HandleCensus* censuses, std::size_t count, std::size_t change_from) {
    std::set<std::string> names;
    for (std::size_t column = 0; column < count; ++column) {
        for (const auto& [name, number] : censuses[column].types) {
            names.insert(name);
        }
    }
    std::cout << std::left << std::setw(26) << "Handle type" << std::right;
    for (std::size_t column = 0; column < count; ++column) {
        std::cout << std::setw(14) << titles[column];
    }
    std::cout << std::setw(10) << "Change" << '\n';
    for (const auto& name : names) {
        std::cout << "  " << std::left << std::setw(24) << name << std::right;
        std::uint32_t first{};
        std::uint32_t last{};
        for (std::size_t column = 0; column < count; ++column) {
            const auto found = censuses[column].types.find(name);
            const std::uint32_t number = found == censuses[column].types.end() ? 0 : found->second;
            if (column == change_from) {
                first = number;
            }
            last = number;
            std::cout << std::setw(14) << number;
        }
        const auto change = static_cast<long long>(last) - static_cast<long long>(first);
        std::cout << std::setw(10) << (change > 0 ? "+" : "") + std::to_string(change) << '\n';
    }
    std::cout << "  " << std::left << std::setw(24) << "Threads" << std::right;
    for (std::size_t column = 0; column < count; ++column) {
        std::cout << std::setw(14) << censuses[column].threads;
    }
    std::cout << '\n';
}

std::string describe_type_changes(const HandleCensus& before, const HandleCensus& after) {
    std::set<std::string> names;
    for (const auto& [name, number] : before.types) {
        names.insert(name);
    }
    for (const auto& [name, number] : after.types) {
        names.insert(name);
    }
    std::string text;
    for (const auto& name : names) {
        const auto old_count = before.types.contains(name) ? before.types.at(name) : 0U;
        const auto new_count = after.types.contains(name) ? after.types.at(name) : 0U;
        if (old_count == new_count) {
            continue;
        }
        const auto change = static_cast<long long>(new_count) - static_cast<long long>(old_count);
        text += (text.empty() ? "" : ", ") + name + ' ' + (change > 0 ? "+" : "") + std::to_string(change);
    }
    return text.empty() ? "none" : text;
}
