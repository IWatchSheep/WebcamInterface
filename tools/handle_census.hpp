#pragma once

// Counts this process's own handles by type, its threads and its private memory. Windows only.
//
// A diagnostic for lifecycle_check, never part of the SDK. It finds where handles go when a camera is
// started and stopped again and again. It only reads: it never closes, duplicates or changes a handle.
// It needs no administrator rights, because it looks at its own process only.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>

struct HandleCensus {
    // Empty when Windows could not tell, which is not the same as zero.
    std::optional<std::uint32_t> handles;  // As GetProcessHandleCount reports them
    std::optional<std::uint32_t> threads;
    std::optional<std::uint64_t> private_bytes;
    std::map<std::string, std::uint32_t> types;  // Type name, for example "Event", and count
    // True only if the handle table was read, every handle got a type, and the types add up to `handles`.
    bool types_certain{};
    std::string problem;  // Why the types are uncertain, or empty
};

// Tries a few times to get a census whose types add up, because a thread may open or close a handle
// between the two counts.
[[nodiscard]] HandleCensus take_handle_census();

// Prints one line per type that appears in any census, with a column for each, and "?" where a census
// is uncertain. The last column, "Change", is the last census minus the one at `change_from`.
void print_handle_types(
    const char* const* titles, const HandleCensus* censuses, std::size_t count, std::size_t change_from);

// The types whose count differs, for example "Event +8, Thread -1", "none", or "uncertain: why".
[[nodiscard]] std::string describe_type_changes(const HandleCensus& before, const HandleCensus& after);

// "245", or "?" when unknown.
[[nodiscard]] std::string count_text(const std::optional<std::uint32_t>& value);
