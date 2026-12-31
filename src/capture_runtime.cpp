#include "capture_runtime.hpp"

#include <algorithm>
#include <chrono>
#include <new>
#include <system_error>
#include <utility>

namespace webcam_interface {
namespace {

// Order of the joined list. The test pattern is always last.
constexpr std::array kListOrder{SourceKind::camera, SourceKind::display, SourceKind::test_pattern};

[[nodiscard]] SourceStatus failure(SourceError error, const char* message, std::int32_t code = 0) {
    return SourceStatus{error, code, message};
}

// Takes the next id, or nothing once they are used up. An id is never given out twice.
template <typename T>
[[nodiscard]] std::optional<T> next_id(std::atomic<T>& counter) noexcept {
    auto value = counter.load();
    do {
        if (value < 1 || value == std::numeric_limits<T>::max()) {
            return std::nullopt;
        }
    } while (!counter.compare_exchange_weak(value, value + 1));
    return value;
}

} // namespace

HeldFrame::~HeldFrame() { runtime_.release_frame(); }

ICaptureSource& Capture::require_source(SourceKind kind) {
    auto& slot = sources_[static_cast<std::size_t>(kind)];
    if (!slot) {
        auto created = runtime_.config_.make_source(kind);
        std::lock_guard registry(runtime_.registry_);
        slot = std::move(created);
    }
    return *slot;
}

bool Capture::sources_finished() const noexcept {
    return std::all_of(sources_.begin(), sources_.end(),
        [](const auto& source) { return !source || source->finished(); });
}

bool Capture::finished() noexcept {
    std::lock_guard lock(gate_);
    return sources_finished();
}

bool Capture::close() noexcept {
    std::lock_guard lock(gate_);
    bool closed{true};
    for (const auto& source : sources_) {
        // Every source is asked, so none has to wait for another one.
        closed = (!source || source->close()) && closed;
    }
    return closed;
}

SourceStatus Capture::enumerate(bool include_cameras, std::uint64_t& catalog_id) {
    std::lock_guard lock(gate_);
    if (!sources_finished()) {
        return failure(SourceError::busy, "This capture is still listing, running or stopping.");
    }
    // Create everything that can fail first, so a refusal changes nothing.
    auto& pattern = require_source(SourceKind::test_pattern);
    auto* const cameras = include_cameras ? &require_source(SourceKind::camera) : nullptr;
    auto pattern_problem = failure(SourceError::internal, "The test pattern could not be listed.");

    std::uint64_t operation{};
    if (cameras != nullptr) {
        if (auto refused = runtime_.acquire_cameras(*this, operation); !refused) {
            return refused;
        }
    }
    const auto id = runtime_.next_catalog_id();
    if (!id) {
        if (cameras != nullptr) {
            runtime_.complete_cameras(*this, operation, false);
        }
        return failure(SourceError::internal, "All device list numbers are used up.");
    }
    if (cameras != nullptr) {
        SourceStatus answer;
        try {
            answer = cameras->enumerate(*id);
        } catch (...) {
            // It may have started, so the permit stays until the source is finished.
            runtime_.complete_cameras(*this, operation, true);
            throw;
        }
        runtime_.complete_cameras(*this, operation, static_cast<bool>(answer));
        if (!answer) {
            return answer;
        }
    }
    if (cameras != nullptr) {
        // The cameras are being listed now, so older selections must stop working in any case.
        catalog_id_ = *id;
        cameras_listed_ = true;
        // So a problem with the pattern belongs to the new list. It no longer refuses the request.
        try {
            pattern_problem = pattern.enumerate(*id);
        } catch (const std::bad_alloc&) {
            pattern_problem.error = SourceError::out_of_memory;
        } catch (...) {
            pattern_problem.error = SourceError::internal;
        }
        pattern_problem_ = std::move(pattern_problem);
    } else {
        if (auto answer = pattern.enumerate(*id); !answer) {
            return answer;
        }
        catalog_id_ = *id;
        cameras_listed_ = false;
        pattern_problem_ = {};
    }
    catalog_id = *id;
    return {};
}

RuntimeCatalog Capture::catalog() {
    std::lock_guard lock(gate_);
    return catalog_locked();
}

RuntimeCatalog Capture::catalog_locked() const {
    RuntimeCatalog result;
    result.catalog_id = catalog_id_;
    if (catalog_id_ == 0) {
        return result;
    }
    bool in_progress{};
    bool ready{};
    for (const auto kind : kListOrder) {
        const auto* const from = source(kind);
        if (from == nullptr || (kind == SourceKind::camera && !cameras_listed_)) {
            continue;
        }
        auto part = from->catalog();
        if (part.catalog_id != catalog_id_) {
            continue;
        }
        in_progress = in_progress || part.state == SourceCatalogState::in_progress;
        ready = ready || part.state == SourceCatalogState::ready;
        for (auto& device : part.devices) {
            // The id is the place in the joined list, so two kinds can never share one.
            result.devices.push_back(RuntimeDevice{
                kind, static_cast<std::uint64_t>(result.devices.size()) + 1U, std::move(device.name),
                device.identity, device.identity_kind});
        }
        // Keep the first problem, unless a later one is permanent.
        if (!part.status && (result.status || (part.status.error == SourceError::restart_required &&
                                               result.status.error != SourceError::restart_required))) {
            result.status = std::move(part.status);
        }
    }
    if (result.status) {
        result.status = pattern_problem_;
    }
    if (in_progress) {
        result.state = SourceCatalogState::in_progress;
        result.devices.clear();
        result.status = {};
    } else if (ready) {
        result.state = SourceCatalogState::ready;
    } else {
        result.state = SourceCatalogState::failed;
        if (result.status) {
            result.status = failure(SourceError::internal, "No device could be listed.");
        }
    }
    return result;
}

SourceStatus Capture::start(std::uint64_t catalog_id, std::uint64_t device_id,
    const SourceOptions& options, std::int64_t& session_id) {
    std::lock_guard lock(gate_);
    const auto list = catalog_locked();
    if (catalog_id == 0 || catalog_id != catalog_id_) {
        return failure(SourceError::stale_selection, "This device list is out of date. List the devices again.");
    }
    if (list.state == SourceCatalogState::in_progress) {
        return failure(SourceError::busy, "The devices are still being listed.");
    }
    if (list.state != SourceCatalogState::ready || device_id == 0 || device_id > list.devices.size()) {
        return failure(SourceError::stale_selection, "This device is not in the current list.");
    }
    if (!sources_finished()) {
        return failure(SourceError::busy, "The previous capture is still stopping.");
    }
    const auto index = static_cast<std::size_t>(device_id - 1U);
    const auto kind = list.devices[index].kind;
    // Entries of one kind keep their source's order, so counting them gives the source's own place.
    const auto place = std::count_if(list.devices.begin(),
        list.devices.begin() + static_cast<std::ptrdiff_t>(index),
        [kind](const RuntimeDevice& device) { return device.kind == kind; });
    auto& chosen = *source(kind);
    const auto source_devices = chosen.catalog().devices;
    if (static_cast<std::size_t>(place) >= source_devices.size()) {
        return failure(SourceError::stale_selection, "This device is not in the current list.");
    }
    const auto source_device_id = source_devices[static_cast<std::size_t>(place)].source_device_id;

    std::uint64_t operation{};
    const bool camera = kind == SourceKind::camera;
    if (camera) {
        if (auto refused = runtime_.acquire_cameras(*this, operation); !refused) {
            return refused;
        }
    }
    SourceStatus answer;
    const auto id = runtime_.next_session_id();
    if (!id) {
        if (camera) {
            runtime_.complete_cameras(*this, operation, false);
        }
        return failure(SourceError::internal, "All capture session numbers are used up.");
    }
    try {
        answer = chosen.start(catalog_id, source_device_id, options, *id);
    } catch (...) {
        chosen.stop();
        if (camera) {
            runtime_.complete_cameras(*this, operation, true);
        }
        throw;
    }
    if (camera) {
        runtime_.complete_cameras(*this, operation, static_cast<bool>(answer));
    }
    if (!answer) {
        return answer;
    }
    active_ = kind;
    last_sequence_ = 0;
    frames_taken_ = 0;
    frames_skipped_ = 0;
    session_id = *id;
    return {};
}

void Capture::stop_locked() noexcept {
    if (active_) {
        source(*active_)->stop();
    }
}

void Capture::stop() noexcept {
    std::lock_guard lock(gate_);
    stop_locked();
}

RuntimeSnapshot Capture::snapshot() {
    std::lock_guard lock(gate_);
    RuntimeSnapshot result;
    result.kind = active_;
    if (active_) {
        result.source = source(*active_)->snapshot();
    }
    result.frames_taken = frames_taken_;
    result.frames_skipped = frames_skipped_;
    return result;
}

TakeResult Capture::take_latest() {
    std::lock_guard lock(gate_);
    TakeResult result;
    if (!active_) {
        return result;
    }
    if (!runtime_.reserve_frame()) {
        result.too_many_frames = true;
        return result;
    }
    // Everything that can fail happens before the frame leaves its slot. Destroying "held" gives
    // the place back.
    std::unique_ptr<HeldFrame> held;
    try {
        held = std::make_unique<HeldFrame>(runtime_);
    } catch (...) {
        runtime_.release_frame();
        throw;
    }
    auto frame = source(*active_)->take_latest();
    if (!frame) {
        return result;
    }
    held->frame = std::move(*frame);
    const auto sequence = held->frame.packet.identity.sequence;
    if (sequence > last_sequence_ + 1) {
        frames_skipped_ += static_cast<std::uint64_t>(sequence - last_sequence_ - 1);
    }
    last_sequence_ = sequence;
    ++frames_taken_;
    result.frame = std::move(held);
    return result;
}

SourceStatus CaptureRuntime::ensure_started() {
    std::lock_guard lock(start_gate_);
    if (started_) {
        return {};
    }
    if (const auto code = config_.pin_module(); code < 0) {
        return failure(SourceError::internal, "The capture library could not be kept loaded safely.", code);
    }
    try {
        config_.start_thread([this]() { clean_up_forever(); });
    } catch (const std::system_error&) {
        return failure(SourceError::internal, "The cleanup thread could not be started.");
    }
    started_ = true;
    return {};
}

SourceStatus CaptureRuntime::create(Capture*& result) {
    if (auto status = ensure_started(); !status) {
        return status;
    }
    if (captures_.fetch_add(1) >= kMaxCaptures) {
        captures_.fetch_sub(1);
        return failure(SourceError::busy, "Too many captures exist or are still closing.");
    }
    result = new (std::nothrow) Capture(*this);
    if (result == nullptr) {
        captures_.fetch_sub(1);
        throw std::bad_alloc{};
    }
    return {};
}

bool CaptureRuntime::try_destroy(Capture* capture) noexcept {
    capture->stop();
    if (!capture->finished()) {
        return false;
    }
    retire(capture);
    return true;
}

void CaptureRuntime::retire(Capture* capture) noexcept {
    capture->stop();
    {
        std::lock_guard lock(registry_);
        capture->next_retired_ = retired_;
        retired_ = capture;
        ++retired_count_;
    }
    retired_changed_.notify_one();
}

std::uint32_t CaptureRuntime::retired_count() noexcept {
    std::lock_guard lock(registry_);
    return retired_count_;
}

void CaptureRuntime::settle_cameras_locked() noexcept {
    if (cameras_.owner == nullptr) {
        return;
    }
    const auto* const used = cameras_.owner->source(SourceKind::camera);
    // Ask this first. The work may end between the two questions, and once it has ended, the
    // second answer is final. The other way round, a permanent failure could be missed.
    const bool finished = !cameras_.passing_on && used->finished();
    if (used->permanently_failed()) {
        cameras_.blocked = true;
    }
    if (finished) {
        cameras_.owner = nullptr;
    }
}

SourceStatus CaptureRuntime::acquire_cameras(Capture& capture, std::uint64_t& operation) {
    std::lock_guard lock(registry_);
    settle_cameras_locked();
    if (!cameras_.blocked && capture.source(SourceKind::camera)->permanently_failed()) {
        cameras_.blocked = true;
    }
    if (cameras_.blocked) {
        return failure(SourceError::restart_required, "Cameras are unavailable until the application restarts.");
    }
    if (cameras_.owner != nullptr) {
        return failure(SourceError::busy, "Another capture is using the cameras or still closing one.");
    }
    cameras_.owner = &capture;
    cameras_.passing_on = true;
    operation = ++cameras_.operation;
    return {};
}

void CaptureRuntime::complete_cameras(
    const Capture& capture, std::uint64_t operation, bool accepted) noexcept {
    std::lock_guard lock(registry_);
    if (cameras_.owner != &capture || cameras_.operation != operation) {
        return;
    }
    cameras_.passing_on = false;
    if (!accepted) {
        cameras_.owner = nullptr;
    }
}

std::optional<std::uint64_t> CaptureRuntime::next_catalog_id() noexcept {
    return next_id(next_catalog_id_);
}

std::optional<std::int64_t> CaptureRuntime::next_session_id() noexcept {
    return next_id(next_session_id_);
}

bool CaptureRuntime::reserve_frame() noexcept {
    auto held = held_frames_.load();
    do {
        if (held >= kMaxHeldFrames) {
            return false;
        }
    } while (!held_frames_.compare_exchange_weak(held, held + 1));
    return true;
}

void CaptureRuntime::clean_up_forever() noexcept {
    using namespace std::chrono_literals;
    constexpr auto first_wait = 10ms;
    constexpr auto longest_wait = 500ms;
    auto wait = std::chrono::milliseconds{first_wait};
    std::uint32_t seen{};

    std::unique_lock lock(registry_);
    for (;;) {
        if (retired_ == nullptr) {
            retired_changed_.wait(lock, [this]() { return retired_ != nullptr; });
            wait = first_wait;
        }
        // Only this thread unlinks, and new captures are added in front, so "link" stays valid
        // while the registry is unlocked. A slow answer then delays nobody else.
        bool progress{};
        for (auto* capture = retired_; capture != nullptr;) {
            lock.unlock();
            const bool finished = capture->finished();
            // Closing may hang in the system, so it happens on the capture's own threads. Its camera
            // is already free for others, and it stays counted until it has closed.
            const bool closed = finished && capture->close();
            lock.lock();
            progress = progress || (finished && !capture->closing_);
            capture->closing_ = finished;
            auto* const next = capture->next_retired_;
            if (closed) {
                auto** link = &retired_;
                while (*link != capture) {
                    link = &(*link)->next_retired_;
                }
                *link = next;
                if (cameras_.owner == capture) {
                    settle_cameras_locked();
                    cameras_.owner = nullptr;
                }
                lock.unlock();
                delete capture;
                captures_.fetch_sub(1);
                lock.lock();
                --retired_count_;
                progress = true;
            }
            capture = next;
        }
        if (retired_ != nullptr) {
            // A stuck capture is asked less and less often. Any change starts over.
            if (progress || retired_count_ != seen) {
                wait = first_wait;
            }
            seen = retired_count_;
            retired_changed_.wait_for(lock, wait);
            wait = std::min(wait * 2, std::chrono::milliseconds{longest_wait});
        }
    }
}

} // namespace webcam_interface
