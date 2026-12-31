#include "capture_test_support.hpp"

#include <algorithm>
#include <array>
#include <system_error>

namespace {

using namespace backend_test;

SourceError error_of(const SourceStatus& status) { return status.error; }

std::array<int, 3> pixel(const RgbaFrame& frame, int x, int y) {
    const auto offset = (static_cast<std::size_t>(y) * static_cast<std::size_t>(frame.width) +
                         static_cast<std::size_t>(x)) * 4U;
    return {std::to_integer<int>(frame.pixels[offset]), std::to_integer<int>(frame.pixels[offset + 1]),
        std::to_integer<int>(frame.pixels[offset + 2])};
}

SourceStatus try_list(Capture& capture, bool cameras) {
    std::uint64_t id{};
    return capture.enumerate(cameras, id);
}

SourceStatus try_start(Capture& capture, const RuntimeCatalog& catalog, std::size_t index) {
    std::int64_t session{};
    return capture.start(catalog.catalog_id, catalog.devices.at(index).device_id, {}, session);
}

void test_pattern_sessions() {
    auto& runtime = new_runtime(scripted_config(std::make_shared<CameraScript>()));
    auto* const capture = new_capture(runtime);
    CHECK(!capture->take_latest().frame);
    const auto catalog = list(*capture, false);
    CHECK_EQ(catalog.devices.size(), 1U);
    CHECK(catalog.devices[0].kind == SourceKind::test_pattern);
    // Uses up one number, so the runtime's and the service's own session numbers differ.
    auto* const other = new_capture(runtime);
    static_cast<void>(start(*other, list(*other, false), 0));
    stop_and_wait(*other);
    std::int64_t last_session{};
    for (int round = 0; round < 50; ++round) {
        const auto session = start(*capture, catalog, 0);
        CHECK(session > last_session);
        last_session = session;
        const auto held = wait_for_frame(*capture);
        const auto& frame = held->frame.packet.frame;
        CHECK_EQ(held->frame.packet.identity.session_id, session);
        CHECK(pixel(frame, 40, 100) == (std::array{255, 255, 255}));
        CHECK(pixel(frame, 280, 100) == (std::array{0, 255, 1}));
        CHECK(pixel(frame, 440, 100) == (std::array{254, 0, 0}));
        CHECK(pixel(frame, 520, 100) == (std::array{0, 0, 255}));
        capture->stop();
        for (int i = 0; i < 5; ++i) {
            CHECK(!capture->take_latest().frame);
        }
        stop_and_wait(*capture);
    }
    CHECK(runtime.try_destroy(capture));
}

void test_joined_list() {
    auto script = std::make_shared<CameraScript>();
    auto& runtime = new_runtime(scripted_config(script));
    auto* const capture = new_capture(runtime);
    CHECK(capture->catalog().state == SourceCatalogState::none);

    const auto all = list(*capture, true);
    CHECK(all.state == SourceCatalogState::ready);
    CHECK_EQ(all.devices.size(), 3U);
    CHECK(all.devices[0].kind == SourceKind::camera);
    CHECK(all.devices[1].name == all.devices[0].name);
    CHECK(all.devices[1].device_id != all.devices[0].device_id);
    CHECK(all.devices[2].kind == SourceKind::test_pattern);

    // An ordinary failure leaves a warning, the pattern, and a free permit.
    script->listing_error = -7;
    const auto partial = list(*capture, true);
    CHECK(partial.state == SourceCatalogState::ready);
    CHECK_EQ(partial.devices.size(), 1U);
    CHECK(error_of(partial.status) == SourceError::capture_failed);
    CHECK_EQ(partial.status.native_code, -7);
    CHECK(error_of(try_start(*capture, all, 0)) == SourceError::stale_selection);
    CHECK(error_of(try_start(*capture, all, 2)) == SourceError::stale_selection);
    script->listing_error = 0;
    CHECK_EQ(list(*capture, true).devices.size(), 3U);

    // Leaving the cameras out must not show the earlier camera list.
    const auto pattern_only = list(*capture, false);
    CHECK_EQ(pattern_only.devices.size(), 1U);
    CHECK(pattern_only.status);
}

void test_selections() {
    auto script = std::make_shared<CameraScript>();
    auto& runtime = new_runtime(scripted_config(script));
    auto* const first = new_capture(runtime);
    auto* const second = new_capture(runtime);
    const auto mine = list(*first, false);
    const auto other = list(*second, false);
    CHECK(mine.catalog_id != other.catalog_id);
    CHECK(error_of(try_start(*second, mine, 0)) == SourceError::stale_selection);
    std::int64_t session{};
    for (const std::uint64_t device : {std::uint64_t{0}, std::uint64_t{2}, ~std::uint64_t{0}}) {
        CHECK(error_of(first->start(mine.catalog_id, device, {}, session)) == SourceError::stale_selection);
    }
    CHECK(error_of(first->start(0, 1, {}, session)) == SourceError::stale_selection);

    script->hang_at = Stage::listing;
    std::uint64_t id{};
    CHECK(first->enumerate(true, id));
    CHECK(error_of(try_start(*first, mine, 0)) == SourceError::stale_selection);
    CHECK(error_of(first->start(id, 1, {}, session)) == SourceError::busy);
    CHECK(first->catalog().devices.empty());
    script->hold.release();
    wait_until([first]() { return first->catalog().state == SourceCatalogState::ready; }, "No list.");
    CHECK(error_of(try_start(*first, mine, 0)) == SourceError::stale_selection);

    // A refused listing changes nothing.
    const auto current = first->catalog();
    static_cast<void>(start(*first, current, 2));
    CHECK(error_of(try_list(*first, false)) == SourceError::busy);
    CHECK_EQ(first->catalog().catalog_id, current.catalog_id);
    CHECK(error_of(try_start(*first, current, 2)) == SourceError::busy);
    stop_and_wait(*first);
    static_cast<void>(start(*first, current, 2));
    stop_and_wait(*first);
}

void test_errors() {
    auto script = std::make_shared<CameraScript>();
    auto& runtime = new_runtime(scripted_config(script));
    auto* const capture = new_capture(runtime);
    const auto catalog = list(*capture, true);
    const auto failed_with = [&](std::atomic<std::int32_t>& where, std::uint32_t code) {
        where = static_cast<std::int32_t>(code);
        static_cast<void>(start(*capture, catalog, 0));
        wait_until([&]() { return capture->finished(); }, "The failure did not finish.");
        where = 0;
        const auto snapshot = capture->snapshot();
        CHECK(snapshot.source.state == SourceState::error);
        CHECK(snapshot.source.cleanup_confirmed);
        CHECK(!snapshot.source.status.message.empty());
        CHECK_EQ(snapshot.source.status.native_code, static_cast<std::int32_t>(code));
        return snapshot.source.status.error;
    };
    CHECK(failed_with(script->reading_error, 0xC00D3EA2U) == SourceError::source_lost);
    CHECK(failed_with(script->reading_error, 0x8007048FU) == SourceError::source_lost);
    CHECK(failed_with(script->opening_error, 0x80070005U) == SourceError::capture_failed);
    CHECK(failed_with(script->opening_error, 0x8007000EU) == SourceError::out_of_memory);
    // After every failure the same selection works again.
    static_cast<void>(start(*capture, catalog, 0));
    CHECK(wait_for_frame(*capture) != nullptr);
    stop_and_wait(*capture);
    CHECK(capture->snapshot().source.status);
}

// All four rows of the permit table, with a second capture that also runs the test pattern.
void test_camera_permit() {
    const auto pattern_works = [](CaptureRuntime& runtime) {
        auto* const other = new_capture(runtime);
        const auto catalog = list(*other, false);
        static_cast<void>(start(*other, catalog, 0));
        CHECK(wait_for_frame(*other) != nullptr);
        stop_and_wait(*other);
        CHECK(runtime.try_destroy(other));
    };
    {
        auto script = std::make_shared<CameraScript>();
        auto& runtime = new_runtime(scripted_config(script));
        auto* const a = new_capture(runtime);
        auto* const b = new_capture(runtime);
        const auto list_a = list(*a, true);
        const auto list_b = list(*b, true); // Free again after a listing
        static_cast<void>(start(*a, list_a, 0));
        CHECK(error_of(try_start(*b, list_b, 0)) == SourceError::busy);
        CHECK(error_of(try_list(*b, true)) == SourceError::busy);
        CHECK_EQ(b->catalog().catalog_id, list_b.catalog_id);
        pattern_works(runtime);
        stop_and_wait(*a);
        static_cast<void>(start(*b, list_b, 0)); // Free again after a stop
        CHECK(error_of(try_start(*a, list_a, 0)) == SourceError::busy);
        // Giving up a running capture frees the permit once it has closed.
        runtime.retire(b);
        wait_until([&]() { return static_cast<bool>(try_start(*a, list_a, 0)); }, "The permit was not freed.");
        stop_and_wait(*a);
    }
    for (const auto stage : {Stage::listing, Stage::preparing, Stage::opening, Stage::reading, Stage::flushing,
             Stage::releasing, Stage::closing, Stage::shutting_down}) {
        auto script = std::make_shared<CameraScript>();
        auto& runtime = new_runtime(scripted_config(script));
        auto* const stuck = new_capture(runtime);
        auto* const other = new_capture(runtime);
        if (stage == Stage::listing) {
            script->hang_at = stage;
            CHECK(try_list(*stuck, true));
        } else {
            const auto catalog = list(*stuck, true);
            script->hang_at = stage;
            static_cast<void>(start(*stuck, catalog, 0));
            if (stage != Stage::preparing && stage != Stage::opening && stage != Stage::reading) {
                CHECK(wait_for_frame(*stuck) != nullptr);
                stuck->stop();
            }
        }
        wait_until([&]() { return script->hold.entered(); }, "The camera did not hang.");
        CHECK(!runtime.try_destroy(stuck));
        CHECK(error_of(try_list(*stuck, false)) == SourceError::busy);
        const auto begin = MonotonicClock::now();
        runtime.retire(stuck);
        CHECK(MonotonicClock::now() - begin < 1s);
        CHECK(error_of(try_list(*other, true)) == SourceError::busy);
        pattern_works(runtime);
        wait_until([&]() { return runtime.retired_count() == 1; }, "The pattern capture was not destroyed.");
        script->hold.release();
        wait_until([&]() { return runtime.retired_count() == 0; }, "The released camera was not cleaned up.");
        CHECK(try_list(*other, true));
    }
    // Media Foundation did not close properly: blocked until the process ends.
    for (const bool seen_by_platform : {false, true}) {
        auto script = std::make_shared<CameraScript>();
        auto& runtime = new_runtime(scripted_config(script));
        auto* const a = new_capture(runtime);
        auto* const b = new_capture(runtime);
        script->listing_cleanup_fails = true;
        const auto broken = list(*a, true);
        CHECK(broken.state == SourceCatalogState::ready);
        CHECK(error_of(broken.status) == SourceError::restart_required);
        CHECK_EQ(broken.devices.size(), 1U);
        script->listing_cleanup_fails = false;
        script->available = !seen_by_platform;
        CHECK(error_of(try_list(*b, true)) == SourceError::restart_required);
        CHECK(error_of(try_list(*a, true)) == SourceError::restart_required);
        static_cast<void>(start(*a, broken, 0));
        CHECK(wait_for_frame(*a) != nullptr);
        CHECK(runtime.try_destroy(b));
        runtime.retire(a);
        wait_until([&]() { return runtime.retired_count() == 0; }, "Retired captures remained.");
        CHECK(error_of(try_list(*new_capture(runtime), true)) == SourceError::restart_required);
        pattern_works(runtime);
    }
}

// Controls the moment between taking the permit and the source's answer.
class SlowSource final : public ICaptureSource {
public:
    struct Script {
        Hold enumerating;
        std::atomic<bool> refuse{};
        std::atomic<bool> throws{};
        std::atomic<int> calls{};
        std::atomic<std::int64_t> destroy_delay_ms{};
        std::atomic<bool> destroying{};
    };
    SlowSource(SourceKind kind, std::shared_ptr<Script> script) : kind_(kind), script_(std::move(script)) {}
    ~SlowSource() override {
        if (kind_ == SourceKind::camera) {
            script_->destroying = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(script_->destroy_delay_ms.load()));
        }
    }
    [[nodiscard]] SourceKind kind() const noexcept override { return kind_; }
    [[nodiscard]] SourceStatus enumerate(std::uint64_t id) override {
        if (kind_ == SourceKind::camera) {
            ++script_->calls;
            script_->enumerating.wait();
            if (script_->throws) {
                throw std::bad_alloc{};
            }
            if (script_->refuse) {
                return {SourceError::capture_failed, -1, "Injected refusal."};
            }
        }
        id_ = id;
        return {};
    }
    [[nodiscard]] SourceCatalog catalog() const override {
        return {id_ == 0 ? SourceCatalogState::none : SourceCatalogState::ready, id_, {{0, "Fake"}}, {}, true};
    }
    [[nodiscard]] SourceStatus start(
        std::uint64_t, std::uint64_t, const SourceOptions&, std::int64_t) override { return {}; }
    void stop() noexcept override {}
    [[nodiscard]] SourceSnapshot snapshot() const override { return {}; }
    [[nodiscard]] std::optional<SourceFrame> take_latest() override { return std::nullopt; }
    [[nodiscard]] bool finished() const noexcept override { return true; } // Looks idle all the time
    [[nodiscard]] bool permanently_failed() const noexcept override { return false; }
    [[nodiscard]] bool close() noexcept override { return true; }

private:
    SourceKind kind_;
    std::shared_ptr<Script> script_;
    std::uint64_t id_{};
};

CaptureRuntime& slow_runtime(const std::shared_ptr<SlowSource::Script>& script) {
    auto config = scripted_config(std::make_shared<CameraScript>());
    config.make_source = [script](SourceKind kind) -> std::unique_ptr<ICaptureSource> {
        return std::make_unique<SlowSource>(kind, script);
    };
    return new_runtime(std::move(config));
}

void test_permit_race() {
    for (const int outcome : {0, 1, 2}) { // Accepted, refused, exception
        auto script = std::make_shared<SlowSource::Script>();
        script->refuse = outcome == 1;
        script->throws = outcome == 2;
        auto& runtime = slow_runtime(script);
        auto* const a = new_capture(runtime);
        auto* const b = new_capture(runtime);
        std::atomic<int> result{-1};
        std::thread first([&]() {
            try {
                result = static_cast<int>(error_of(try_list(*a, true)));
            } catch (const std::bad_alloc&) {
                result = 100;
            }
        });
        wait_until([&]() { return script->enumerating.entered(); }, "The source was not asked.");
        // A looks idle here, but its request is still being passed on.
        const auto refused = error_of(try_list(*b, true));
        script->enumerating.release();
        first.join();
        CHECK(refused == SourceError::busy);
        CHECK_EQ(script->calls.load(), 1);
        CHECK_EQ(result.load(), outcome == 0 ? 0 : outcome == 1 ? static_cast<int>(SourceError::capture_failed) : 100);
        script->refuse = false;
        script->throws = false;
        CHECK(try_list(*b, true)); // Refusals, errors and finished work all free the permit.
    }
    // Many captures asking at once: one at a time gets through, and nobody is lost.
    auto camera = std::make_shared<CameraScript>();
    auto& runtime = new_runtime(scripted_config(camera));
    std::atomic<int> accepted{};
    std::atomic<int> wrong{};
    std::vector<std::thread> threads;
    std::vector<Capture*> captures;
    for (int i = 0; i < 6; ++i) {
        captures.push_back(new_capture(runtime));
    }
    camera->hang_at = Stage::listing;
    for (auto* const capture : captures) {
        threads.emplace_back([&, capture]() {
            const auto status = try_list(*capture, true);
            accepted += status ? 1 : 0;
            wrong += !status && status.error != SourceError::busy ? 1 : 0;
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    camera->hold.release();
    CHECK_EQ(accepted.load(), 1);
    CHECK_EQ(wrong.load(), 0);
}

// A camera listing that ends, without proof of a proper cleanup, right after any question about it.
class EndingSource final : public ICaptureSource {
public:
    explicit EndingSource(SourceKind kind) : kind_(kind) {}
    [[nodiscard]] SourceKind kind() const noexcept override { return kind_; }
    [[nodiscard]] SourceStatus enumerate(std::uint64_t id) override {
        id_ = id;
        listing_ = kind_ == SourceKind::camera;
        return {};
    }
    [[nodiscard]] SourceCatalog catalog() const override { return {SourceCatalogState::ready, id_, {}, {}, true}; }
    [[nodiscard]] SourceStatus start(
        std::uint64_t, std::uint64_t, const SourceOptions&, std::int64_t) override { return {}; }
    void stop() noexcept override {}
    [[nodiscard]] SourceSnapshot snapshot() const override { return {}; }
    [[nodiscard]] std::optional<SourceFrame> take_latest() override { return std::nullopt; }
    [[nodiscard]] bool finished() const noexcept override {
        const bool answer = !listing_;
        end();
        return answer;
    }
    [[nodiscard]] bool permanently_failed() const noexcept override {
        const bool answer = failed_;
        end();
        return answer;
    }
    [[nodiscard]] bool close() noexcept override { return true; }

private:
    void end() const noexcept {
        if (listing_.exchange(false)) {
            failed_ = true;
        }
    }
    SourceKind kind_;
    std::uint64_t id_{};
    mutable std::atomic<bool> listing_{};
    mutable std::atomic<bool> failed_{};
};

void test_permanent_failure_race() {
    auto config = scripted_config(std::make_shared<CameraScript>());
    config.make_source = [](SourceKind kind) -> std::unique_ptr<ICaptureSource> {
        return std::make_unique<EndingSource>(kind);
    };
    auto& runtime = new_runtime(std::move(config));
    auto* const a = new_capture(runtime);
    auto* const b = new_capture(runtime);
    CHECK(try_list(*a, true));
    // The listing of A fails for good while B asks. B may be told to wait, but may never go ahead.
    CHECK(!try_list(*b, true));
    for (int i = 0; i < 3; ++i) {
        CHECK(error_of(try_list(*b, true)) == SourceError::restart_required);
    }
}

// Once the cameras accepted, the new list counts, also when the test pattern does not join it.
void test_pattern_refusal() {
    auto script = std::make_shared<CameraScript>();
    auto& runtime = new_runtime(scripted_config(script));
    auto* const capture = new_capture(runtime);
    const auto first = list(*capture, true);
    for (const auto answer : {PatternAnswer::refuse, PatternAnswer::fail_to_allocate}) {
        const auto expected = answer == PatternAnswer::refuse
            ? SourceError::capture_failed : SourceError::out_of_memory;
        script->pattern = answer;
        const auto partial = list(*capture, true);
        CHECK(partial.state == SourceCatalogState::ready);
        CHECK_EQ(partial.devices.size(), 2U);
        CHECK(partial.devices[1].kind == SourceKind::camera);
        CHECK(error_of(partial.status) == expected);
        CHECK(!partial.status.message.empty());
        CHECK(error_of(try_start(*capture, first, 0)) == SourceError::stale_selection);
        static_cast<void>(start(*capture, partial, 0));
        CHECK(wait_for_frame(*capture) != nullptr);
        stop_and_wait(*capture);

        // Nothing at all could be listed. The camera's own problem is the one to show.
        script->listing_error = -7;
        const auto none = list(*capture, true);
        script->listing_error = 0;
        CHECK(none.state == SourceCatalogState::failed);
        CHECK(none.devices.empty());
        CHECK_EQ(none.status.native_code, -7);

        // Without cameras the request itself is refused and changes nothing.
        const auto before = list(*capture, true);
        try {
            CHECK(error_of(try_list(*capture, false)) == expected);
        } catch (const std::bad_alloc&) {
            CHECK(answer == PatternAnswer::fail_to_allocate); // The C interface turns it into a result
        }
        CHECK_EQ(capture->catalog().catalog_id, before.catalog_id);
        CHECK_EQ(capture->catalog().devices.size(), 2U);
        CHECK(error_of(capture->catalog().status) == expected);
        script->pattern = PatternAnswer::accept;
        const auto whole = list(*capture, true);
        CHECK_EQ(whole.devices.size(), 3U);
        CHECK(whole.status);
    }
}

void test_held_frames() {
    auto script = std::make_shared<CameraScript>();
    script->frames = 1;
    auto& runtime = new_runtime(scripted_config(script));
    std::vector<Capture*> captures;
    for (int i = 0; i < 3; ++i) {
        captures.push_back(new_capture(runtime));
        const auto catalog = list(*captures.back(), false);
        static_cast<void>(start(*captures.back(), catalog, 0));
    }
    std::mutex gate;
    std::vector<std::unique_ptr<HeldFrame>> held;
    std::atomic<int> refused{};
    std::vector<std::thread> threads;
    for (auto* const capture : captures) {
        threads.emplace_back([&, capture]() {
            const auto deadline = MonotonicClock::now() + 600ms;
            while (MonotonicClock::now() < deadline) {
                auto taken = capture->take_latest();
                refused += taken.too_many_frames ? 1 : 0;
                if (taken.frame) {
                    std::lock_guard lock(gate);
                    held.push_back(std::move(taken.frame));
                }
                std::this_thread::sleep_for(1ms);
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    CHECK_EQ(held.size(), static_cast<std::size_t>(kMaxHeldFrames));
    CHECK(refused.load() > 0);
    CHECK(captures[0]->snapshot().source.state == SourceState::running);

    // One released place is one new frame, also when released on another thread.
    std::thread([frame = std::move(held.back())]() mutable { frame.reset(); }).join();
    held.pop_back();
    held.push_back(wait_for_frame(*captures[0]));
    CHECK(captures[0]->take_latest().too_many_frames);

    // Frames outlive their captures.
    const auto copy = held.front()->frame.packet.frame.pixels;
    for (auto* const capture : captures) {
        runtime.retire(capture);
    }
    wait_until([&]() { return runtime.retired_count() == 0; }, "The captures were not destroyed.");
    CHECK(held.front()->frame.packet.frame.pixels == copy);
    CHECK_EQ(held.front()->frame.packet.frame.width, 640);
    held.clear();

    // Asking when there is no new frame must not use up places.
    auto* const camera = new_capture(runtime);
    const auto catalog = list(*camera, true);
    static_cast<void>(start(*camera, catalog, 0));
    CHECK(wait_for_frame(*camera) != nullptr);
    for (int i = 0; i < 100; ++i) {
        const auto taken = camera->take_latest();
        CHECK(!taken.frame && !taken.too_many_frames);
    }
    stop_and_wait(*camera);
}

void test_frame_counts() {
    auto& runtime = new_runtime(scripted_config(std::make_shared<CameraScript>()));
    auto* const capture = new_capture(runtime);
    const auto catalog = list(*capture, false);
    static_cast<void>(start(*capture, catalog, 0));
    std::int64_t last{};
    for (int i = 0; i < 4; ++i) {
        std::this_thread::sleep_for(120ms); // A slow consumer misses several frames.
        last = wait_for_frame(*capture)->frame.packet.identity.sequence;
    }
    const auto counted = capture->snapshot();
    CHECK_EQ(counted.frames_taken, 4U);
    CHECK(counted.frames_skipped > 0);
    CHECK_EQ(counted.frames_taken + counted.frames_skipped, static_cast<std::uint64_t>(last));
    stop_and_wait(*capture);
    static_cast<void>(start(*capture, catalog, 0));
    CHECK_EQ(capture->snapshot().frames_taken, 0U);
    stop_and_wait(*capture);
}

void test_giving_up() {
    auto script = std::make_shared<SlowSource::Script>();
    script->enumerating.release();
    script->destroy_delay_ms = 1500;
    auto& runtime = slow_runtime(script);
    auto* const slow = new_capture(runtime);
    CHECK(try_list(*slow, true));
    auto begin = MonotonicClock::now();
    CHECK(runtime.try_destroy(slow));
    CHECK(MonotonicClock::now() - begin < 750ms);
    wait_until([&]() { return script->destroying.load(); }, "Destruction did not begin.");
    // Still counted while it is being destroyed, and nobody else has to wait for it.
    begin = MonotonicClock::now();
    CHECK_EQ(runtime.retired_count(), 1U);
    auto* const other = new_capture(runtime);
    CHECK(try_list(*other, true));
    CHECK(MonotonicClock::now() - begin < 750ms);
    wait_until([&]() { return runtime.retired_count() == 0; }, "Destruction did not end.");

    // Stuck captures do not keep finished ones from being destroyed.
    auto camera = std::make_shared<CameraScript>();
    camera->hang_at = Stage::listing;
    auto& mixed = new_runtime(scripted_config(camera));
    auto* const stuck = new_capture(mixed);
    CHECK(try_list(*stuck, true));
    mixed.retire(stuck);
    for (int i = 0; i < 5; ++i) {
        mixed.retire(new_capture(mixed));
    }
    wait_until([&]() { return mixed.retired_count() == 1; }, "Finished captures were not destroyed.");
    camera->hold.release();
    wait_until([&]() { return mixed.retired_count() == 0; }, "The last capture was not destroyed.");
}

// The system does not answer when a capture gives back what it kept between sessions. Its camera is
// closed by then. Only this capture may stay behind, and nobody may wait for it.
void test_stuck_giving_back() {
    for (const bool stopped_before : {true, false}) {
        auto script = std::make_shared<CameraScript>();
        auto& runtime = new_runtime(scripted_config(script));
        auto* const stuck = new_capture(runtime);
        auto* const other = new_capture(runtime);
        auto* const listed = new_capture(runtime);
        static_cast<void>(list(*listed, true));
        const auto catalog = list(*stuck, true);
        CHECK_EQ(script->prepared.load(), 0); // Listing needs nothing lasting.
        for (int round = 0; round < 3; ++round) {
            static_cast<void>(start(*stuck, catalog, 0));
            CHECK(wait_for_frame(*stuck) != nullptr);
            if (stopped_before || round < 2) {
                stop_and_wait(*stuck);
            }
        }
        CHECK_EQ(script->prepared.load(), 1);
        CHECK_EQ(script->given_back.load(), 0);

        script->hang_at = Stage::giving_back;
        auto begin = MonotonicClock::now();
        if (stopped_before) {
            CHECK(runtime.try_destroy(stuck));
        } else {
            runtime.retire(stuck);
        }
        CHECK(MonotonicClock::now() - begin < 750ms);
        wait_until([&]() { return script->hold.entered(); }, "Giving back did not begin.");
        script->hang_at = Stage::none;

        // The camera is free, and other captures start, stop and are destroyed as usual.
        begin = MonotonicClock::now();
        const auto other_catalog = list(*other, true);
        static_cast<void>(start(*other, other_catalog, 0));
        CHECK(wait_for_frame(*other) != nullptr);
        stop_and_wait(*other);
        CHECK(runtime.try_destroy(other));
        CHECK(runtime.try_destroy(listed));
        wait_until([&]() { return runtime.retired_count() == 1; }, "The other captures were not destroyed.");
        CHECK(MonotonicClock::now() - begin < 3s);
        CHECK_EQ(script->prepared.load(), 2);
        CHECK_EQ(script->given_back.load(), 1);
        std::this_thread::sleep_for(100ms);
        CHECK_EQ(runtime.retired_count(), 1U); // Still counted, because it is not proven to be closed.

        script->hold.release();
        wait_until([&]() { return runtime.retired_count() == 0; }, "The released capture was not destroyed.");
        CHECK_EQ(script->given_back.load(), 2);
    }
}

void test_limits_and_startup() {
    auto config = scripted_config(std::make_shared<CameraScript>());
    auto pin = std::make_shared<std::atomic<int>>(-3);
    auto thread_fails = std::make_shared<std::atomic<bool>>(true);
    config.pin_module = [pin]() { return pin->load(); };
    config.start_thread = [thread_fails](std::function<void()> work) {
        if (*thread_fails) {
            throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
        }
        std::thread(std::move(work)).detach();
    };
    config.first_catalog_id = std::numeric_limits<std::uint64_t>::max() - 1;
    config.first_session_id = std::numeric_limits<std::int64_t>::max() - 1;
    auto& runtime = new_runtime(std::move(config));
    Capture* capture{};
    auto status = runtime.create(capture);
    CHECK(status.error == SourceError::internal && status.native_code == -3 && capture == nullptr);
    *pin = 0;
    status = runtime.create(capture);
    CHECK(status.error == SourceError::internal && !status.message.empty() && capture == nullptr);
    *thread_fails = false;
    CHECK(runtime.create(capture));

    const auto catalog = list(*capture, false);
    static_cast<void>(start(*capture, catalog, 0));
    stop_and_wait(*capture);
    CHECK(error_of(try_start(*capture, catalog, 0)) == SourceError::internal);
    CHECK(error_of(try_list(*capture, false)) == SourceError::internal);
    CHECK(error_of(try_list(*capture, true)) == SourceError::internal);
    CHECK_EQ(capture->catalog().catalog_id, catalog.catalog_id);

    std::vector<Capture*> many{capture};
    while (many.size() < kMaxCaptures) {
        many.push_back(new_capture(runtime));
    }
    Capture* extra{};
    CHECK(error_of(runtime.create(extra)) == SourceError::busy);
    CHECK(extra == nullptr);
    runtime.retire(many.back());
    wait_until([&]() { return static_cast<bool>(runtime.create(extra)); }, "The place was not given back.");
}

void test_parallel_calls() {
    auto& runtime = new_runtime(scripted_config(std::make_shared<CameraScript>()));
    std::vector<Capture*> captures{new_capture(runtime), new_capture(runtime), new_capture(runtime)};
    std::atomic<bool> done{};
    std::atomic<std::uint64_t> frames{};
    std::vector<std::thread> threads;
    for (int i = 0; i < 9; ++i) {
        threads.emplace_back([&, i]() {
            auto& capture = *captures[static_cast<std::size_t>(i) % captures.size()];
            for (unsigned step = static_cast<unsigned>(i); !done; ++step) {
                switch (step % 6U) {
                case 0: static_cast<void>(try_list(capture, step % 4U == 0)); break;
                case 1: case 2: {
                    const auto catalog = capture.catalog();
                    if (!catalog.devices.empty()) {
                        static_cast<void>(try_start(capture, catalog, step % catalog.devices.size()));
                    }
                    break;
                }
                case 3: frames += capture.take_latest().frame ? 1 : 0; break;
                case 4: static_cast<void>(capture.snapshot()); break;
                default: if (step % 5U == 0) { capture.stop(); } break;
                }
                std::this_thread::sleep_for(200us);
            }
        });
    }
    std::this_thread::sleep_for(1500ms);
    done = true;
    for (auto& thread : threads) {
        thread.join();
    }
    CHECK(frames.load() > 0);
    for (auto* const capture : captures) {
        runtime.retire(capture);
    }
    wait_until([&]() { return runtime.retired_count() == 0; }, "The captures were not destroyed.");
}

// Leaves one given-up and one kept capture behind, with a camera that never answers. CTest then
// checks that the process still ends in time.
template <Stage stage>
void leave_stuck_camera() {
    for (const bool give_up : {true, false}) {
        auto script = std::make_shared<CameraScript>();
        auto& runtime = new_runtime(scripted_config(script));
        auto* const capture = new_capture(runtime);
        if (stage == Stage::listing) {
            script->hang_at = stage;
            CHECK(try_list(*capture, true));
        } else {
            const auto catalog = list(*capture, true);
            script->hang_at = stage;
            static_cast<void>(start(*capture, catalog, 0));
            if (stage != Stage::preparing && stage != Stage::opening) {
                CHECK(wait_for_frame(*capture) != nullptr);
                capture->stop();
            }
        }
        wait_until([&]() { return script->hold.entered(); }, "The camera did not hang.");
        if (give_up) {
            runtime.retire(capture);
        }
    }
}

// The same for a capture that hangs while it gives back what it kept, and for one that still keeps it.
void leave_stuck_giving_back() {
    auto script = std::make_shared<CameraScript>();
    auto& runtime = new_runtime(scripted_config(script));
    for (const bool give_up : {false, true}) {
        auto* const capture = new_capture(runtime);
        const auto catalog = list(*capture, true);
        static_cast<void>(start(*capture, catalog, 0));
        CHECK(wait_for_frame(*capture) != nullptr);
        stop_and_wait(*capture);
        if (give_up) {
            script->hang_at = Stage::giving_back;
            CHECK(runtime.try_destroy(capture));
            wait_until([&]() { return script->hold.entered(); }, "Giving back did not begin.");
        }
    }
    CHECK_EQ(script->prepared.load(), 2);
    CHECK_EQ(script->given_back.load(), 0);
}

} // namespace

int main(int argc, char** argv) {
    const TestCase tests[] = {
        TestCase{"SOURCE.PatternSessions", test_pattern_sessions},
        TestCase{"SOURCE.JoinedList", test_joined_list},
        TestCase{"SOURCE.Selections", test_selections},
        TestCase{"SOURCE.Errors", test_errors},
        TestCase{"RUNTIME.CameraPermit", test_camera_permit},
        TestCase{"RUNTIME.PermitRace", test_permit_race},
        TestCase{"RUNTIME.PermanentFailureRace", test_permanent_failure_race},
        TestCase{"RUNTIME.PatternRefusal", test_pattern_refusal},
        TestCase{"RUNTIME.HeldFrames", test_held_frames},
        TestCase{"RUNTIME.FrameCounts", test_frame_counts},
        TestCase{"RUNTIME.GivingUp", test_giving_up},
        TestCase{"RUNTIME.StuckGivingBack", test_stuck_giving_back},
        TestCase{"RUNTIME.LimitsAndStartup", test_limits_and_startup},
        TestCase{"RUNTIME.ParallelCalls", test_parallel_calls},
        TestCase{"EXIT.Listing", leave_stuck_camera<Stage::listing>},
        TestCase{"EXIT.Preparing", leave_stuck_camera<Stage::preparing>},
        TestCase{"EXIT.Opening", leave_stuck_camera<Stage::opening>},
        TestCase{"EXIT.Flushing", leave_stuck_camera<Stage::flushing>},
        TestCase{"EXIT.Releasing", leave_stuck_camera<Stage::releasing>},
        TestCase{"EXIT.Closing", leave_stuck_camera<Stage::closing>},
        TestCase{"EXIT.GivingBack", leave_stuck_giving_back}
    };
    return run_tests(tests, argc, argv);
}
