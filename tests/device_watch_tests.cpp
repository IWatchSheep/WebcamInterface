// The real device notifications of Windows. No camera is needed, listed or opened, and nothing is
// plugged in: this shows only that watching begins and ends cleanly. PROBE.* tests what is made of it.

#include "../tools/device_watch.hpp"
#include "../tools/probe.hpp"

#include <cstdio>

int main() {
    if (!can_watch_devices()) {
        return 1;
    }
    std::uint32_t settled{};
    for (int round = 0; round < 60; ++round) {
        const auto watch = watch_devices();
        if (!watch) {
            std::puts("Windows refused to report devices.");
            return 1;
        }
        static_cast<void>(watch->events());
        if (round == 10) {
            settled = process_use().handles;
        }
    }
    const auto end = process_use().handles;
    std::printf("Handles: %u after 10 rounds, %u after 60\n", settled, end);
    return end <= settled + 4 ? 0 : 1;
}
