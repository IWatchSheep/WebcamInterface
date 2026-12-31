#pragma once

// Counts this process's own handles by type, its threads and its private memory. Windows only.
//
// Used to find where handles go when a camera is started and stopped again and again. It only reads:
// it never closes, duplicates or changes a handle. It needs no administrator rights, because it looks
// at its own process only.

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

struct HandleCensus {
    std::uint32_t handles{};                     // As GetProcessHandleCount reports them
    std::uint32_t threads{};
    std::uint64_t private_bytes{};
    std::map<std::string, std::uint32_t> types;  // Type name, for example "Event", and count
    bool types_complete{};                       // False if the handle table could not be read
};

[[nodiscard]] HandleCensus take_handle_census();

// Prints one line per type that appears in any census, with a column for each. The last column,
// "Change", is the last census minus the one at `change_from`.
void print_handle_types(
    const char* const* titles, const HandleCensus* censuses, std::size_t count, std::size_t change_from);

// Prints the types whose count differs, for example "Event +8, Thread -1", or "none".
[[nodiscard]] std::string describe_type_changes(const HandleCensus& before, const HandleCensus& after);
