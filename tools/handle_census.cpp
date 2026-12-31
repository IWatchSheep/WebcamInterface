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
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <set>
#include <vector>

namespace {

// Documented in the Windows Driver Kit (PROCESSINFOCLASS) since Windows 8; not in winternl.h.
constexpr auto kProcessHandleInformation = static_cast<PROCESSINFOCLASS>(51);
constexpr NTSTATUS kInfoLengthMismatch = static_cast<NTSTATUS>(0xC0000004L);
constexpr std::size_t kMostHandles = 1U << 20;  // Far above anything this process should hold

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

std::optional<std::uint32_t> count_threads() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return std::nullopt;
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
    // This thread exists, so zero means the list could not be read.
    return count == 0 ? std::nullopt : std::optional<std::uint32_t>(count);
}

// Asks one handle for its type name. Only the type is asked for: asking for an object's name can hang.
bool type_name(HANDLE handle, std::string& name) {
    alignas(8) unsigned char buffer[1024]{};
    ULONG needed{};
    if (NtQueryObject(handle, ObjectTypeInformation, buffer, sizeof(buffer), &needed) < 0) {
        return false;
    }
    const auto* info = reinterpret_cast<const PUBLIC_OBJECT_TYPE_INFORMATION*>(buffer);
    const auto* begin = reinterpret_cast<const unsigned char*>(info->TypeName.Buffer);
    // The name must lie inside the buffer that was filled.
    if (info->TypeName.Buffer == nullptr || info->TypeName.Length == 0 || begin < buffer ||
        begin + info->TypeName.Length > buffer + sizeof(buffer)) {
        return false;
    }
    const int length = static_cast<int>(info->TypeName.Length / sizeof(wchar_t));
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, info->TypeName.Buffer, length, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) {
        return false;
    }
    name.assign(static_cast<std::size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, info->TypeName.Buffer, length, name.data(), bytes, nullptr, nullptr);
    return true;
}

// Type names never change while the process runs, so each index is asked only once.
std::map<ULONG, std::string>& known_types() {
    static std::map<ULONG, std::string> names;
    return names;
}

// Returns the number of handles in the table, or nothing if it could not be read or made no sense.
std::optional<std::size_t> read_types(std::map<std::string, std::uint32_t>& types, std::string& problem) {
    std::vector<unsigned char> buffer(64 * 1024);
    for (int attempt = 0; attempt < 8; ++attempt) {
        ULONG needed{};
        const NTSTATUS status = NtQueryInformationProcess(
            GetCurrentProcess(), kProcessHandleInformation, buffer.data(), static_cast<ULONG>(buffer.size()), &needed);
        if (status == kInfoLengthMismatch) {
            buffer.resize(std::max<std::size_t>(std::size_t{needed} + 4096, buffer.size() * 2));
            continue;
        }
        if (status < 0) {
            problem = "the handle table could not be read";
            return std::nullopt;
        }
        const std::size_t header = offsetof(HandleSnapshot, entries);
        if (needed > buffer.size() || needed < header) {
            problem = "the handle table has an impossible length";
            return std::nullopt;
        }
        const auto* snapshot = reinterpret_cast<const HandleSnapshot*>(buffer.data());
        const std::size_t count = snapshot->count;
        if (count > kMostHandles || header + count * sizeof(HandleEntry) > needed) {
            problem = "the handle table does not fit its length";
            return std::nullopt;
        }
        auto& names = known_types();
        for (std::size_t index = 0; index < count; ++index) {
            const auto& entry = snapshot->entries[index];
            auto found = names.find(entry.type_index);
            if (found == names.end()) {
                std::string name;
                // The handle may have been closed by another thread since the snapshot.
                if (!type_name(entry.handle, name)) {
                    problem = "a handle closed before its type was known";
                    return std::nullopt;
                }
                found = names.emplace(entry.type_index, std::move(name)).first;
            }
            ++types[found->second];
        }
        return count;
    }
    problem = "the handle table kept growing while it was read";
    return std::nullopt;
}

HandleCensus take_once() {
    HandleCensus result;
    // The handle total comes first, so that the thread snapshot's own handle is never counted.
    DWORD handles{};
    if (GetProcessHandleCount(GetCurrentProcess(), &handles)) {
        result.handles = handles;
    }
    const auto listed = read_types(result.types, result.problem);
    if (!listed) {
        result.types.clear();
    } else if (!result.handles) {
        result.problem = "Windows did not report the handle count";
    } else if (*listed != *result.handles) {
        result.problem = "the types add up to " + std::to_string(*listed) + ", not " + std::to_string(*result.handles);
    } else {
        result.types_certain = true;
    }
    PROCESS_MEMORY_COUNTERS_EX memory{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
        result.private_bytes = memory.PrivateUsage;
    }
    result.threads = count_threads();
    return result;
}

} // namespace

HandleCensus take_handle_census() {
    HandleCensus result = take_once();
    for (int attempt = 1; attempt < 5 && !result.types_certain; ++attempt) {
        Sleep(20);
        result = take_once();
    }
    return result;
}

std::string count_text(const std::optional<std::uint32_t>& value) {
    return value ? std::to_string(*value) : std::string("?");
}

void print_handle_types(
    const char* const* titles, const HandleCensus* censuses, std::size_t count, std::size_t change_from) {
    std::set<std::string> names;
    for (std::size_t column = 0; column < count; ++column) {
        for (const auto& [name, number] : censuses[column].types) {
            names.insert(name);
        }
    }
    const auto cell = [](const HandleCensus& census, const std::string& name) -> std::optional<std::uint32_t> {
        if (!census.types_certain) {
            return std::nullopt;
        }
        const auto found = census.types.find(name);
        return found == census.types.end() ? 0U : found->second;
    };
    const auto change_text = [](std::optional<std::uint32_t> first, std::optional<std::uint32_t> last) {
        if (!first || !last) {
            return std::string("?");
        }
        const auto change = static_cast<long long>(*last) - static_cast<long long>(*first);
        return (change > 0 ? "+" : "") + std::to_string(change);
    };
    std::cout << std::left << std::setw(26) << "Handle type" << std::right;
    for (std::size_t column = 0; column < count; ++column) {
        std::cout << std::setw(14) << titles[column];
    }
    std::cout << std::setw(10) << "Change" << '\n';
    for (const auto& name : names) {
        std::cout << "  " << std::left << std::setw(24) << name << std::right;
        for (std::size_t column = 0; column < count; ++column) {
            std::cout << std::setw(14) << count_text(cell(censuses[column], name));
        }
        std::cout << std::setw(10)
                  << change_text(cell(censuses[change_from], name), cell(censuses[count - 1], name)) << '\n';
    }
    std::cout << "  " << std::left << std::setw(24) << "All handles" << std::right;
    for (std::size_t column = 0; column < count; ++column) {
        std::cout << std::setw(14) << count_text(censuses[column].handles);
    }
    std::cout << std::setw(10) << change_text(censuses[change_from].handles, censuses[count - 1].handles) << '\n';
    std::cout << "  " << std::left << std::setw(24) << "Threads" << std::right;
    for (std::size_t column = 0; column < count; ++column) {
        std::cout << std::setw(14) << count_text(censuses[column].threads);
    }
    std::cout << std::setw(10) << change_text(censuses[change_from].threads, censuses[count - 1].threads) << '\n';
}

std::string describe_type_changes(const HandleCensus& before, const HandleCensus& after) {
    if (!before.types_certain || !after.types_certain) {
        return "uncertain: " + (after.types_certain ? before.problem : after.problem);
    }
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
