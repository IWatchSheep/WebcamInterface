#include "capture_session.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <utility>

namespace viewer {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto kPoll = 4ms;
// Shorter than the limit of finish_close, so giving up is normally the worker's own decision.
constexpr auto kCloseLimit = 1500ms;
constexpr std::int64_t kRateWindowNs = 2'000'000'000;
constexpr std::int64_t kShortestRateNs = 500'000'000;

struct Known {
    Device device;
    wc_selection selection{};
};

[[nodiscard]] Problem read(const wc_error& error) { return {error.code, error.native_code, error.message}; }

// Closes the camera on every way out, also when an exception ends the worker.
class CaptureHandle {
public:
    CaptureHandle() = default;
    CaptureHandle(const CaptureHandle&) = delete;
    CaptureHandle& operator=(const CaptureHandle&) = delete;
    ~CaptureHandle() {
        if (capture_ == nullptr) {
            return;
        }
        const auto deadline = Clock::now() + kCloseLimit;
        while (wc_try_destroy(&capture_, nullptr) == WC_ERROR_BUSY && Clock::now() < deadline) {
            std::this_thread::sleep_for(5ms);
        }
        wc_retire(&capture_); // Does nothing if it was destroyed
    }
    [[nodiscard]] wc_capture** out() noexcept { return &capture_; }
    [[nodiscard]] wc_capture* get() const noexcept { return capture_; }

private:
    wc_capture* capture_{};
};

// Measures the rate at which frames reach the library, including those the viewer skipped.
class RateMeter {
public:
    void add(std::int64_t sequence, std::int64_t time_ns) {
        frames_.emplace_back(sequence, time_ns);
        while (frames_.back().second - frames_.front().second > kRateWindowNs) {
            frames_.pop_front();
        }
    }
    [[nodiscard]] double rate() const {
        if (frames_.empty()) {
            return 0;
        }
        const auto time = frames_.back().second - frames_.front().second;
        return time < kShortestRateNs ? 0
            : static_cast<double>(frames_.back().first - frames_.front().first) * 1e9 / static_cast<double>(time);
    }

private:
    std::deque<std::pair<std::int64_t, std::int64_t>> frames_;
};

} // namespace

struct CaptureSession::Shared {
    struct StartRequest {
        Identity device;
        Options options;
        std::uint64_t generation;
    };

    void wake_window_locked() {
        if (!notified && changed) {
            notified = true;
            changed();
        }
    }

    std::mutex gate;
    std::condition_variable wake;
    std::function<void()> changed;
    bool notified{};
    bool refresh_requested{};
    bool stop_requested{};
    std::optional<StartRequest> start_requested;
    bool quit{};
    bool done{};
    // Rises with every start and stop. Results of an older generation are not shown.
    std::uint64_t generation{};
    Update newest;
};

void CaptureSession::report(Shared& shared, const char* reason) noexcept {
    std::lock_guard lock(shared.gate);
    auto& newest = shared.newest;
    newest.picture.reset();
    newest.stale = false;
    if (!shared.start_requested) {
        newest.phase = Phase::failed;
    }
    if (!shared.refresh_requested) {
        newest.list_state = ListState::failed; // The new worker has no list yet
        ++newest.list_number;
        newest.devices.clear();
    }
    newest.problem.code = WC_ERROR_INTERNAL;
    newest.problem.native_code = 0;
    newest.list_problem = {};
    try {
        newest.problem.message = reason;
        newest.list_problem.code = WC_ERROR_INTERNAL;
        shared.wake_window_locked();
    } catch (...) {
        // Out of memory. The state above is right, and the window sees it with the next change.
    }
}

CaptureSession::CaptureSession(std::function<void()> changed) : shared_(std::make_shared<Shared>()) {
    shared_->changed = std::move(changed);
    worker_ = std::thread([shared = shared_]() {
        // An unexpected exception closes the camera. Then the worker begins again, so the window can too.
        for (bool finished = false; !finished;) {
            try {
                work(shared);
                finished = true;
            } catch (const std::exception& exception) {
                report(*shared, exception.what());
            } catch (...) {
                report(*shared, "Unexpected failure.");
            }
        }
        std::lock_guard lock(shared->gate);
        shared->done = true;
        shared->wake.notify_all();
    });
}

CaptureSession::~CaptureSession() {
    if (worker_.joinable()) {
        begin_close();
        finish_close();
    }
}

void CaptureSession::refresh() {
    std::lock_guard lock(shared_->gate);
    shared_->refresh_requested = true;
    shared_->newest.list_state = ListState::listing;
    shared_->wake.notify_all();
}

void CaptureSession::start(const Identity& device, const Options& options) {
    std::lock_guard lock(shared_->gate);
    shared_->start_requested = Shared::StartRequest{device, options, ++shared_->generation};
    auto& newest = shared_->newest;
    newest.phase = Phase::starting;
    newest.problem = {};
    newest.stale = false;
    newest.format.reset();
    newest.picture.reset();
    shared_->wake.notify_all();
}

void CaptureSession::stop() {
    std::lock_guard lock(shared_->gate);
    ++shared_->generation;
    shared_->start_requested.reset();
    shared_->stop_requested = true;
    shared_->newest.picture.reset();
    shared_->newest.phase = Phase::stopping;
    shared_->wake.notify_all();
}

Update CaptureSession::take() {
    std::lock_guard lock(shared_->gate);
    shared_->notified = false;
    auto picture = std::move(shared_->newest.picture);
    shared_->newest.picture.reset();
    auto result = shared_->newest;
    result.picture = std::move(picture);
    return result;
}

void CaptureSession::begin_close() {
    std::lock_guard lock(shared_->gate);
    shared_->changed = nullptr;
    shared_->quit = true;
    shared_->newest.picture.reset();
    shared_->wake.notify_all();
}

bool CaptureSession::finish_close(std::chrono::milliseconds limit) {
    if (!worker_.joinable()) {
        return true;
    }
    bool done{};
    {
        std::unique_lock lock(shared_->gate);
        done = shared_->wake.wait_for(lock, limit, [this]() { return shared_->done; });
    }
    if (done) {
        worker_.join();
    } else {
        worker_.detach();
    }
    return done;
}

void CaptureSession::work(const std::shared_ptr<Shared>& shared) {
    wc_error error;
    wc_init_error(&error);
    CaptureHandle handle;
    const auto version = wc_abi_version();
    if ((version >> 16U) != WC_ABI_MAJOR || (version & 0xFFFFU) < WC_ABI_MINOR) {
        error.code = WC_ERROR_UNSUPPORTED;
        std::strcpy(error.message, "webcam_interface.dll has the wrong version.");
    } else {
        wc_create_info info;
        wc_init_create_info(&info);
        wc_create(&info, handle.out(), &error);
    }
    wc_capture* const capture = handle.get();

    std::vector<Known> known;
    bool listing{};
    bool active{};
    std::uint64_t active_generation{};
    RateMeter rate;

    const auto finish_list = [&](ListState state, std::vector<Device> devices, Problem problem) {
        listing = false;
        std::lock_guard lock(shared->gate);
        shared->newest.list_state = shared->refresh_requested ? ListState::listing : state;
        ++shared->newest.list_number;
        shared->newest.devices = std::move(devices);
        shared->newest.list_problem = std::move(problem);
        shared->wake_window_locked();
    };
    const auto finish_run = [&](Phase phase, Problem problem) {
        active = false;
        std::lock_guard lock(shared->gate);
        if (shared->start_requested) {
            return; // The window already waits for the next start.
        }
        shared->newest.phase = phase;
        shared->newest.problem = std::move(problem);
        shared->newest.picture.reset();
        shared->newest.stale = false;
        shared->wake_window_locked();
    };

    for (;;) {
        bool refresh{};
        bool stop{};
        std::optional<Shared::StartRequest> start;
        {
            std::unique_lock lock(shared->gate);
            const auto asked = [&shared]() {
                return shared->quit || shared->refresh_requested || shared->stop_requested || shared->start_requested;
            };
            if (listing || active) {
                shared->wake.wait_for(lock, kPoll, asked);
            } else {
                shared->wake.wait(lock, asked);
            }
            if (shared->quit) {
                break;
            }
            refresh = std::exchange(shared->refresh_requested, false);
            stop = std::exchange(shared->stop_requested, false);
            start = std::exchange(shared->start_requested, std::nullopt);
        }

        if (capture == nullptr) {
            if (refresh) {
                finish_list(ListState::failed, {}, read(error));
            }
            if (start || stop) {
                finish_run(start ? Phase::failed : Phase::idle, start ? read(error) : Problem{});
            }
            continue;
        }

        if (stop) {
            if (active) {
                wc_stop(capture, &error);
            } else {
                finish_run(Phase::idle, {});
            }
        }
        if (refresh) {
            if (wc_enumerate(capture, WC_ENUMERATE_CAMERAS, nullptr, &error) == WC_OK) {
                known.clear();
                listing = true;
            } else {
                // A refusal changes nothing, so the old list stays usable.
                std::vector<Device> devices;
                for (const auto& entry : known) {
                    devices.push_back(entry.device);
                }
                const auto state = devices.empty() ? ListState::failed : ListState::ready;
                finish_list(state, std::move(devices), read(error));
            }
        }
        if (listing) {
            wc_catalog catalog;
            wc_init_catalog(&catalog);
            if (wc_get_catalog(capture, &catalog, &error) != WC_OK) {
                finish_list(ListState::failed, {}, read(error));
            } else if (catalog.state == WC_CATALOG_READY) {
                std::vector<Device> devices;
                for (std::uint32_t i = 0; i < catalog.device_count; ++i) {
                    wc_device device;
                    wc_init_device(&device);
                    if (wc_get_device(capture, catalog.catalog_id, i, &device, nullptr) == WC_OK) {
                        Known entry{{device.kind, device.name, {}}, device.selection};
                        std::copy_n(device.identity, WC_IDENTITY_BYTES, entry.device.identity.begin());
                        devices.push_back(entry.device);
                        known.push_back(std::move(entry));
                    }
                }
                finish_list(ListState::ready, std::move(devices), read(catalog.status));
            } else if (catalog.state != WC_CATALOG_IN_PROGRESS) {
                finish_list(ListState::failed, {}, read(catalog.status));
            }
        }
        if (start) {
            const auto matches = [&start](const Known& entry) { return entry.device.identity == start->device; };
            const auto found = std::find_if(known.begin(), known.end(), matches);
            // Never guesses between two devices.
            if (start->device == Identity{} || std::count_if(known.begin(), known.end(), matches) != 1) {
                finish_run(Phase::failed, {WC_ERROR_STALE_SELECTION, 0, "This device is not in the current list."});
            } else {
                wc_options options;
                wc_init_options(&options);
                options.matrix = start->options.matrix;
                options.range = start->options.range;
                options.assume_progressive = start->options.assume_progressive ? 1U : 0U;
                if (wc_start(capture, &found->selection, &options, nullptr, &error) == WC_OK) {
                    active = true;
                    active_generation = start->generation;
                    rate = {};
                } else {
                    finish_run(Phase::failed, read(error));
                }
            }
        }
        if (!active) {
            continue;
        }

        std::shared_ptr<Picture> picture;
        wc_frame* taken{};
        if (wc_take_latest(capture, &taken, &error) == WC_OK) {
            FrameHandle frame(taken); // Owned before anything can throw
            picture = std::make_shared<Picture>(std::move(frame));
            wc_init_frame_info(&picture->info);
            if (wc_frame_view(taken, &picture->info, &picture->pixels, &error) != WC_OK) {
                picture.reset();
            } else {
                rate.add(picture->info.sequence, picture->info.receive_ns);
            }
        }
        wc_status status;
        wc_init_status(&status);
        if (wc_get_status(capture, &status, &error) != WC_OK) {
            wc_stop(capture, nullptr);
            continue;
        }
        if (status.cleanup_confirmed != 0 && (status.state == WC_STATE_IDLE || status.state == WC_STATE_ERROR)) {
            finish_run(status.state == WC_STATE_ERROR ? Phase::failed : Phase::idle, read(status.error));
            continue;
        }
        std::lock_guard lock(shared->gate);
        const bool current = active_generation == shared->generation;
        auto& newest = shared->newest;
        const auto phase = !current || status.state == WC_STATE_STOPPING ? Phase::stopping
            : status.state == WC_STATE_RUNNING ? Phase::running : Phase::starting;
        const bool stale = phase == Phase::running && status.freshness == WC_FRESHNESS_STALE;
        auto problem = read(status.error);
        const bool changed = newest.phase != phase || newest.stale != stale || newest.problem != problem;
        newest.phase = phase;
        newest.stale = stale;
        newest.problem = std::move(problem);
        newest.format = status.has_format != 0 ? std::optional{status.format} : std::nullopt;
        newest.frames_per_second = rate.rate();
        newest.frame_age_ns = status.frame_age_ns;
        newest.frames_skipped = status.frames_skipped;
        if (phase != Phase::running || stale) {
            newest.picture.reset();
        } else if (picture) {
            newest.picture = picture; // Replaces one the window had no time for
        }
        if (changed || picture) {
            shared->wake_window_locked();
        }
    }
}

} // namespace viewer
