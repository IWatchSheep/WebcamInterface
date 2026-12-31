// Runs capture_probe with the library linked in statically and fake cameras.

#include "../tools/closing.hpp"
#include "../tools/probe.hpp"
#include "capture_test_support.hpp"
#include "process_runtime.hpp"

#include <sstream>

namespace {

using namespace backend_test;

std::shared_ptr<CameraScript> g_script = std::make_shared<CameraScript>();

struct Outcome {
    int code;
    std::string text;

    [[nodiscard]] bool failed_with(const char* message) const {
        return code == EXIT_FAILURE && text.find(message) != std::string::npos &&
            text.find("OK\n") == std::string::npos;
    }
};

Outcome probe(const std::vector<std::string>& arguments) {
    std::ostringstream text;
    auto* const old = std::cout.rdbuf(text.rdbuf());
    int code{};
    try {
        code = run_probe(arguments);
    } catch (...) {
        std::cout.rdbuf(old);
        throw;
    }
    std::cout.rdbuf(old);
    std::cout << text.str();
    return {code, text.str()};
}

void use_two_names() {
    g_script->name = "Left camera";
    g_script->second_name = "Right cam\xC3\xA9ra";
}

void test_working_camera() {
    use_two_names();
    g_script->frames = 1'000'000;
    g_script->frame_interval_ms = 5;
    const auto result = probe({"--camera", "Right cam\xC3\xA9ra", "--seconds", "1"});
    CHECK_EQ(result.code, EXIT_SUCCESS);
    CHECK(result.text.find("OK\n") != std::string::npos);
    CHECK_EQ(g_script->opened.load(), 1);
    CHECK_EQ(g_script->last_opened.load(), 2);
}

// The first frames are fine, then nothing more comes and no error is reported.
void test_frozen_camera() {
    use_two_names();
    g_script->frames = 5;
    for (const char* const seconds : {"1", "4"}) {
        CHECK(probe({"--camera", "Left camera", "--seconds", seconds}).failed_with("The frames stopped arriving."));
    }
}

void test_lost_camera() {
    use_two_names();
    g_script->reading_error = static_cast<std::int32_t>(0xC00D3EA2U);
    CHECK(probe({"--camera", "Left camera"}).failed_with("The capture failed"));
}

void test_selection() {
    // Both fake cameras have the same name.
    CHECK(probe({"--camera", "Fake camera"}).failed_with("Several cameras have this name"));
    use_two_names();
    CHECK(probe({"--camera", "Left"}).failed_with("There is no camera with this name."));
    CHECK(probe({"--camera", "Test pattern (no camera)"}).failed_with("There is no camera with this name."));
    CHECK(probe({"--device", "0"}).failed_with("capture_probe [--cameras]"));
    CHECK(probe({"--camera"}).failed_with("capture_probe [--cameras]"));
    CHECK_EQ(probe({"--cameras", "--list"}).code, EXIT_SUCCESS);
    CHECK_EQ(probe({"--camera", "Left camera", "--list"}).code, EXIT_SUCCESS);
    CHECK_EQ(probe({"--cameras", "--seconds", "1"}).code, EXIT_SUCCESS); // The test pattern
    // Without the test pattern, no camera may take its place.
    g_script->pattern = PatternAnswer::refuse;
    CHECK(probe({"--cameras"}).failed_with("Injected pattern refusal."));
    CHECK_EQ(g_script->opened.load(), 0);
}

// The interface shortens long names, so equal texts may be different cameras.
void test_shortened_name() {
    const std::string longest(WC_TEXT_BYTES - 1U, 'a');
    g_script->name = longest + " left";
    g_script->second_name = "Right camera";
    CHECK(probe({"--camera", longest}).failed_with("The name of this camera is too long"));
    CHECK(probe({"--camera", g_script->name}).failed_with("There is no camera with this name."));
    g_script->second_name = longest + " right";
    CHECK(probe({"--camera", longest}).failed_with("The name of this camera is too long"));
    // One of them has exactly this name, but the other one looks the same.
    g_script->second_name = longest;
    CHECK(probe({"--camera", longest}).failed_with("The name of this camera is too long"));
    CHECK_EQ(probe({"--cameras", "--list"}).code, EXIT_SUCCESS);
    CHECK_EQ(g_script->opened.load(), 0);

    // The longest name that still fits is a normal name.
    g_script->name = longest;
    g_script->second_name = "Right camera";
    g_script->frames = 1'000'000;
    g_script->frame_interval_ms = 5;
    CHECK_EQ(probe({"--camera", longest, "--seconds", "1"}).code, EXIT_SUCCESS);
    CHECK_EQ(g_script->last_opened.load(), 1);
}

std::size_t count(const std::string& text, const std::string& part) {
    std::size_t result{};
    for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size())) {
        ++result;
    }
    return result;
}

void test_repeat() {
    use_two_names();
    g_script->frames = 1'000'000;
    g_script->frame_interval_ms = 5;
    const auto result = probe({"--camera", "Left camera", "--seconds", "1", "--repeat", "3"});
    CHECK_EQ(result.code, EXIT_SUCCESS);
    CHECK_EQ(g_script->opened.load(), 3);
    CHECK_EQ(count(result.text, "Stopped after"), 3U);
    CHECK_EQ(count(result.text, "Process after round"), 3U);
    CHECK_EQ(count(result.text, " 0 handles"), 0U);
    // A failure in any round ends the run.
    g_script->opening_error = -5;
    CHECK(probe({"--camera", "Left camera", "--repeat", "3"}).failed_with("Injected opening failure."));
    CHECK_EQ(g_script->opened.load(), 4);
    CHECK(probe({"--repeat", "0"}).failed_with("capture_probe [--cameras]"));
}

void test_return() {
    use_two_names();
    g_script->frames = 1'000'000;
    g_script->frame_interval_ms = 5;
    g_script->unplug_after_frames = 20;
    g_script->listings_until_return = 3;
    g_script->refuse_before_return = true;
    const auto result = probe({"--camera", "Left camera", "--seconds", "9", "--wait-for-return"});
    CHECK_EQ(result.code, EXIT_SUCCESS);
    CHECK(result.text.find("Reported as lost") != std::string::npos);
    CHECK(result.text.find("Listed again after") != std::string::npos);
    CHECK_EQ(g_script->opened.load(), 2);
    // Nobody unplugs it.
    CHECK(probe({"--camera", "Left camera", "--seconds", "1", "--wait-for-return"})
        .failed_with("The camera was not unplugged."));
    // Another failure is not mistaken for a lost camera.
    g_script->opening_error = -5;
    CHECK(probe({"--camera", "Left camera", "--wait-for-return"}).failed_with("Injected opening failure."));
    CHECK(probe({"--wait-for-return"}).failed_with("capture_probe [--cameras]"));
    CHECK(probe({"--camera", "Left camera", "--wait-for-return", "--repeat", "2"})
        .failed_with("capture_probe [--cameras]"));
}

// Another camera with the same name is never turned on in place of the one that was unplugged.
void test_stranger() {
    use_two_names();
    g_script->frames = 1'000'000;
    g_script->frame_interval_ms = 5;
    g_script->unplug_after_frames = 20;
    g_script->listings_until_return = 2;
    g_script->listings_of_stranger = 3;
    g_script->identity_kind = IdentityKind::place;
    const auto result = probe({"--camera", "Left camera", "--seconds", "9", "--wait-for-return"});
    CHECK_EQ(result.code, EXIT_SUCCESS);
    CHECK(result.text.find("Use the same port again.") != std::string::npos);
    CHECK(result.text.find("It stays off.") < result.text.find("Listed again after"));
    CHECK_EQ(g_script->opened.load(), 2);
    CHECK_EQ(g_script->last_opened.load(), 1); // Not the stranger, which would be 2
    // Without an identity it does not even begin.
    g_script->identity_kind = IdentityKind::unknown;
    CHECK(probe({"--camera", "Left camera", "--wait-for-return"}).failed_with("does not say enough"));
    CHECK_EQ(g_script->opened.load(), 2);
}

void test_long_run() {
    // 30 minutes, measured every 10 seconds.
    const auto run = [](double minutes, auto handles, auto megabytes) {
        std::vector<UseSample> samples;
        for (double minute = 1.0 / 6; minute <= minutes; minute += 1.0 / 6) {
            samples.push_back({minute, {static_cast<std::uint32_t>(handles(minute)),
                static_cast<std::uint64_t>(megabytes(minute) * 1024 * 1024)}});
        }
        return judge_use(samples);
    };
    const auto flat = [](double) { return 100.0; };
    CHECK(run(30, flat, flat).judged && run(30, flat, flat).good);
    CHECK(!run(14.9, flat, flat).judged && run(14.9, flat, flat).good);
    CHECK(!judge_use({}).judged);
    // Growing only in the first minutes is normal.
    CHECK(run(30, flat, [](double minute) { return std::min(minute, 4.0) * 20; }).good);
    // 4 and 6 MB between the averages, which are 20 minutes apart.
    CHECK(run(30, flat, [](double minute) { return 50 + minute * 0.2; }).good);
    const auto leak = run(30, flat, [](double minute) { return 50 + minute * 0.3; });
    CHECK(!leak.good && leak.megabytes_gained > 5.8 && leak.megabytes_gained < 6.2);
    CHECK(run(30, [](double minute) { return minute < 29 ? 100 : 110; }, flat).good);
    CHECK(!run(30, [](double minute) { return minute < 29 ? 100 : 111; }, flat).good);
}

void test_closing() {
    wc_capture* none{};
    std::ostringstream text;
    auto* const old = std::cout.rdbuf(text.rdbuf());
    const bool closed = close_capture(none);
    std::cout.rdbuf(old);
    CHECK(!closed);
    CHECK(text.str().find("Closing failed") != std::string::npos);
}

// Giving COM back takes a while after the session is closed. The probe must wait for it.
void test_freed_later() {
    use_two_names();
    g_script->frames = 1'000'000;
    g_script->frame_interval_ms = 5;
    g_script->hang_at = Stage::giving_back;
    bool still_there{};
    std::thread helper([&]() {
        wait_until([]() { return g_script->hold.entered(); }, "Giving back did not begin.");
        still_there = !wait_until_freed(std::chrono::milliseconds{300}) && g_script->given_back.load() == 0;
        g_script->hold.release();
    });
    const auto result = probe({"--camera", "Left camera", "--seconds", "1"});
    helper.join();
    CHECK(still_there);
    CHECK_EQ(result.code, EXIT_SUCCESS);
    CHECK_EQ(g_script->given_back.load(), 1);
    const auto closed = result.text.find("Session closed after");
    const auto freed = result.text.find("Capture freed after");
    CHECK(closed != std::string::npos && freed != std::string::npos && closed < freed);
    CHECK(freed < result.text.find("Process after closing"));
}

// Giving COM back never ends. The session is closed, but success would be a false report.
void test_never_freed() {
    use_two_names();
    g_script->frames = 1'000'000;
    g_script->frame_interval_ms = 5;
    g_script->hang_at = Stage::giving_back;
    const auto result = probe({"--camera", "Left camera", "--seconds", "1"});
    CHECK(result.failed_with("CLEANUP NOT CONFIRMED"));
    CHECK(result.text.find("Session closed after") != std::string::npos);
    CHECK(result.text.find("Capture freed after") == std::string::npos);
    CHECK(result.text.find("Process after closing") == std::string::npos);
    CHECK_EQ(g_script->given_back.load(), 0);
}

} // namespace

webcam_interface::CaptureRuntime& webcam_interface::process_runtime() {
    static auto& runtime = new_runtime(scripted_config(g_script));
    return runtime;
}

int main(int argc, char** argv) {
    const TestCase tests[] = {
        TestCase{"PROBE.WorkingCamera", test_working_camera},
        TestCase{"PROBE.FrozenCamera", test_frozen_camera},
        TestCase{"PROBE.LostCamera", test_lost_camera},
        TestCase{"PROBE.Selection", test_selection},
        TestCase{"PROBE.ShortenedName", test_shortened_name},
        TestCase{"PROBE.Repeat", test_repeat},
        TestCase{"PROBE.Return", test_return},
        TestCase{"PROBE.Stranger", test_stranger},
        TestCase{"PROBE.LongRun", test_long_run},
        TestCase{"PROBE.Closing", test_closing},
        TestCase{"PROBE.FreedLater", test_freed_later},
        TestCase{"PROBE.NeverFreed", test_never_freed}
    };
    return run_tests(tests, argc, argv);
}
