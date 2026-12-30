// Runs the viewer without a visible window, with the library linked in statically and fake cameras.

#include "capture_test_support.hpp"
#include "main_window.hpp"
#include "problem_text.hpp"
#include "process_runtime.hpp"

#include <QApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QMessageBox>
#include <QStandardItemModel>
#include <QTimer>

#include <cstdlib>

namespace {

using namespace backend_test;
using namespace viewer;

std::shared_ptr<CameraScript> g_script = std::make_shared<CameraScript>();

// Lets the window work until the condition holds.
template <typename Predicate>
void pump(Predicate predicate, const char* failure, std::chrono::milliseconds limit = 5s) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!predicate()) {
        CHECK(std::chrono::steady_clock::now() < deadline || (std::cout << failure << '\n', false));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        std::this_thread::sleep_for(1ms);
    }
}

void pump_for(std::chrono::milliseconds time) {
    const auto end = std::chrono::steady_clock::now() + time;
    pump([end]() { return std::chrono::steady_clock::now() >= end; }, "", time + 5s);
}

class Window {
public:
    Window() { window_.show(); }

    [[nodiscard]] QPushButton& start() { return *window_.findChild<QPushButton*>("start"); }
    [[nodiscard]] QPushButton& refresh() { return *window_.findChild<QPushButton*>("refresh"); }
    [[nodiscard]] QComboBox& devices() { return *window_.findChild<QComboBox*>("devices"); }
    [[nodiscard]] VideoWidget& video() { return *static_cast<VideoWidget*>(window_.findChild<QWidget*>("video")); }
    [[nodiscard]] QLabel& warning() { return *window_.findChild<QLabel*>("warning"); }
    [[nodiscard]] QString status() { return window_.findChild<QLabel*>("status")->text(); }
    [[nodiscard]] MainWindow& window() { return window_; }

    void wait_for_list() { pump([this]() { return refresh().isEnabled(); }, "The list did not finish."); }
    void wait_for_status(const char* text) {
        pump([&]() { return status().contains(QLatin1StringView{text}); }, text);
    }
    void wait_for_picture() { pump([this]() { return video().has_picture(); }, "No picture."); }
    // Like a click on an entry of the open list.
    void choose(int index) {
        devices().setCurrentIndex(index);
        emit devices().activated(index);
    }

private:
    MainWindow window_;
};

void send_frames() {
    g_script->frames = 1'000'000;
    g_script->frame_interval_ms = 5;
}

void test_pattern_frames() {
    std::atomic<int> calls{};
    CaptureSession session([&calls]() { ++calls; });
    session.refresh();
    Update update;
    pump([&]() { update = session.take(); return update.list_state == ListState::ready; }, "No list.");
    CHECK_EQ(update.devices.size(), 3U);
    CHECK_EQ(update.devices.back().kind, WC_DEVICE_TEST_PATTERN);
    session.start(update.devices.back().identity, {});
    int pictures{};
    std::int64_t last{};
    double rate{};
    pump([&]() {
        update = session.take();
        if (update.picture) {
            ++pictures;
            CHECK(update.picture->info.sequence > last);
            CHECK(update.picture->info.width == 640 && update.picture->info.height == 480);
            last = update.picture->info.sequence;
        }
        rate = update.frames_per_second;
        return last >= 60;
    }, "Too few pictures.");
    std::cout << pictures << " of " << last << " pictures, " << rate << " per second\n";
    CHECK(pictures >= 50);
    CHECK(rate > 27 && rate < 33);
    CHECK_EQ(g_script->opened.load(), 0);
    CHECK(calls.load() > 0);
    session.begin_close();
    const int before = calls.load();
    CHECK(session.finish_close());
    CHECK_EQ(calls.load(), before);
}

// Whatever throws on the worker, the camera is closed, every frame is given back, and it can go on.
void test_worker_exception() {
    send_frames();
    std::atomic<bool> armed{};
    std::atomic<int> thrown{};
    CaptureSession session([&]() {
        if (armed.exchange(false)) {
            ++thrown;
            throw std::runtime_error("Injected exception.");
        }
    });
    for (int round = 1; round <= 12; ++round) { // More rounds than frames that may be held at once
        session.refresh();
        Update update;
        pump([&]() { update = session.take(); return update.list_state == ListState::ready; }, "No list.");
        session.start(update.devices.front().identity, {});
        pump([&]() { return session.take().picture != nullptr; }, "No picture.");
        armed = true;
        pump([&]() { update = session.take(); return update.phase == Phase::failed; }, "The failure was not shown.");
        CHECK_EQ(thrown.load(), round);
        CHECK_EQ(update.problem.message, "Injected exception.");
        CHECK(!update.picture);
        pump([]() { return wc_retired_count() == 0; }, "The capture was not closed.");
        CHECK_EQ(g_script->opened.load(), round);
        CHECK_EQ(g_script->closed.load(), round);
    }
    session.begin_close();
    CHECK(session.finish_close());
}

void test_stop_clears_picture() {
    Window window;
    window.wait_for_list();
    CHECK(window.start().isEnabled()); // The test pattern is chosen at first
    for (int round = 0; round < 3; ++round) {
        window.start().click();
        CHECK_EQ(window.start().text(), "&Stop");
        window.wait_for_picture();
        window.start().click();
        CHECK(!window.video().has_picture()); // At once
        pump([&]() {
            CHECK(!window.video().has_picture());
            return window.status() == "Off";
        }, "It did not stop.");
        pump_for(60ms);
        CHECK(!window.video().has_picture());
    }
}

void test_aspect_ratio() {
    CHECK_EQ(fit({640, 480}, {640, 480}), QRect(0, 0, 640, 480));
    CHECK_EQ(fit({640, 480}, {1000, 480}), QRect(180, 0, 640, 480));
    CHECK_EQ(fit({640, 480}, {640, 1000}), QRect(0, 260, 640, 480));
    CHECK_EQ(fit({640, 480}, {320, 240}), QRect(0, 0, 320, 240));
    CHECK_EQ(fit({1920, 1080}, {160, 120}), QRect(0, 15, 160, 90));
    CHECK_EQ(fit({16384, 2}, {100, 100}).height(), 1);
    CHECK(fit({0, 0}, {10, 10}).isEmpty() && fit({10, 10}, {0, 10}).isEmpty());

    Window window;
    window.wait_for_list();
    window.start().click();
    window.wait_for_picture();
    // Beside the picture is the background, inside it is not.
    window.video().setMinimumSize(1000, 480);
    window.window().resize(1100, 700);
    pump_for(50ms);
    const auto image = window.video().grab().toImage();
    const auto place = fit({640, 480}, window.video().size());
    CHECK(place.left() > 10);
    CHECK_EQ(image.pixelColor(place.left() - 5, place.center().y()), QColor(24, 24, 24));
    CHECK(image.pixelColor(place.left() + 5, place.top() + 50).lightness() > 240);
}

void test_colours() {
    Window window;
    window.wait_for_list();
    window.video().setFixedSize(640, 480);
    window.start().click();
    window.wait_for_picture();
    const auto image = window.video().grab().toImage();
    CHECK_EQ(image.size(), QSize(640, 480));
    const QColor bars[] = {{255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0},
        {255, 0, 255}, {255, 0, 0}, {0, 0, 255}, {0, 0, 0}};
    for (int i = 0; i < 8; ++i) {
        const auto found = image.pixelColor(i * 80 + 40, 100);
        const auto near = [](int left, int right) { return std::abs(left - right) <= 3; };
        CHECK(near(found.red(), bars[i].red()) && near(found.green(), bars[i].green()) &&
            near(found.blue(), bars[i].blue()));
    }
}

void test_frames_are_released() {
    {
        Window window;
        window.wait_for_list();
        window.start().click();
        window.wait_for_status("pictures per second");
        // The window thread is busy, so pictures are skipped. They must not pile up.
        std::this_thread::sleep_for(700ms);
        window.wait_for_picture();
        window.window().close();
        CHECK(window.window().finish_close());
    }
    // Every one of the 8 places must be free again.
    auto& runtime = webcam_interface::process_runtime();
    auto& capture = *new_capture(runtime);
    const auto catalog = list(capture, false);
    static_cast<void>(start(capture, catalog, 0));
    std::vector<std::unique_ptr<HeldFrame>> held;
    for (std::uint32_t i = 0; i < kMaxHeldFrames; ++i) {
        held.push_back(wait_for_frame(capture));
    }
    CHECK(capture.take_latest().too_many_frames);
    held.clear();
    stop_and_wait(capture);
}

void test_stays_responsive() {
    send_frames();
    Window window;
    window.wait_for_list();
    QElapsedTimer clock;
    clock.start();
    qint64 last{};
    qint64 longest{};
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, [&]() {
        longest = std::max(longest, clock.elapsed() - last);
        last = clock.elapsed();
    });
    timer.start(5);
    // First a normal run, then a camera that hangs while it opens.
    window.choose(0);
    window.start().click();
    window.wait_for_picture();
    window.start().click();
    window.wait_for_status("Off");
    g_script->hang_at = Stage::opening;
    window.start().click();
    pump([]() { return g_script->hold.entered(); }, "The camera did not hang.");
    pump_for(300ms);
    window.start().click();
    window.wait_for_status("taking longer than usual"); // The slow step is named
    CHECK(!window.start().isEnabled());
    g_script->hang_at = Stage::none;
    g_script->hold.release();
    window.wait_for_status("Off");
    std::cout << "Longest time without an event: " << longest << " ms\n";
    CHECK(longest <= 100);
}

void test_close_while_stuck() {
    g_script->hang_at = Stage::opening;
    auto* const window = new Window; // Never destroyed, like the stuck camera
    window->wait_for_list();
    window->choose(0);
    window->start().click();
    pump([]() { return g_script->hold.entered(); }, "The camera did not hang.");
    QElapsedTimer clock;
    clock.start();
    window->window().close();
    CHECK(!window->window().isVisible());
    CHECK(clock.elapsed() <= 100);
    CHECK(window->window().finish_close()); // The worker gives the capture up by itself
    std::cout << "Closed after " << clock.elapsed() << " ms\n";
    CHECK(clock.elapsed() < 2500);
    CHECK_EQ(wc_retired_count(), 1U);
}

void test_no_camera_without_start() {
    send_frames();
    Window window;
    window.wait_for_list();
    CHECK_EQ(window.devices().currentIndex(), 2); // The test pattern, not a camera
    window.refresh().click();
    CHECK(!window.start().isEnabled()); // Not while listing
    window.wait_for_list();
    window.choose(1);
    window.refresh().click();
    window.wait_for_list();
    pump_for(50ms);
    CHECK_EQ(g_script->opened.load(), 0);
    CHECK_EQ(window.status(), "Off");
    window.start().click();
    window.wait_for_picture();
    CHECK(g_script->opened.load() == 1 && g_script->last_opened.load() == 2);
}

void test_keeps_choice() {
    g_script->name = "Left";
    g_script->second_name = "Right";
    Window window;
    window.wait_for_list();
    window.choose(1);
    window.refresh().click();
    window.wait_for_list();
    CHECK_EQ(window.devices().currentText(), "Right");
    // The cameras are gone. Nothing else may be chosen instead.
    g_script->listings_until_return = 1;
    g_script->unplugged = true;
    window.refresh().click();
    window.wait_for_list();
    CHECK(window.devices().count() == 1 && window.devices().currentIndex() == -1);
    CHECK(!window.start().isEnabled());
    window.refresh().click();
    window.wait_for_list();
    CHECK_EQ(window.devices().currentText(), "Right");
    CHECK(window.start().isEnabled());
}

void test_duplicate_names() {
    send_frames();
    const Identity a{1};
    const Identity b{2};
    const std::vector<Device> devices{{WC_DEVICE_CAMERA, "Same", a}, {WC_DEVICE_CAMERA, "Other", {}},
        {WC_DEVICE_CAMERA, "Same", b}};
    CHECK((labels(devices) == std::vector<QString>{"Same (1)", "Other", "Same (2)"}));
    CHECK_EQ(find_again(devices, b).value(), 2U);
    CHECK(!find_again(devices, {})); // Unknown is never "the same"
    CHECK(!find_again(devices, Identity{3}));
    CHECK(!find_again({devices[0], devices[0]}, a)); // Not certain

    Window window;
    window.wait_for_list();
    CHECK_EQ(window.devices().itemText(0), "Fake camera (1)");
    window.choose(1);
    window.refresh().click();
    window.wait_for_list();
    CHECK_EQ(window.devices().currentText(), "Fake camera (2)");
    window.start().click();
    window.wait_for_picture();
    CHECK_EQ(g_script->last_opened.load(), 2);
}

void test_lost_camera() {
    send_frames();
    Window window;
    window.wait_for_list();
    window.choose(0);
    window.start().click();
    window.wait_for_picture();
    g_script->reading_error = static_cast<std::int32_t>(0xC00D3EA2U);
    window.wait_for_status("The camera was disconnected.");
    CHECK(!window.video().has_picture());
    pump([&]() { return window.start().isEnabled() && window.refresh().isEnabled(); }, "It cannot start again.");
    g_script->reading_error = 0;
    window.refresh().click();
    window.wait_for_list();
    window.start().click();
    window.wait_for_picture();
}

// A picture that does not change any more must not look live.
void test_frozen_camera() {
    g_script->frames = 5;
    Window window;
    window.wait_for_list();
    window.choose(0);
    window.start().click();
    window.wait_for_picture();
    window.wait_for_status("No new pictures");
    CHECK(!window.video().has_picture());
    window.start().click();
    window.wait_for_status("Off");
}

void test_busy_camera() {
    const struct {
        std::uint32_t code;
        const char* status;
        const char* advice;
    } cases[] = {{0xC00D3704U, "Another program may be using it", "Close other programs"},
        {0xC00D3EA3U, "Another program may be using it", "Close other programs"},
#ifdef _WIN32
        {0x80070005U, "Windows does not allow", "Windows Settings"},
#else
        {static_cast<std::uint32_t>(-13), "This user may not use the camera", "group \"video\""},
        {static_cast<std::uint32_t>(-16), "Another program may be using it", "Close other programs"},
#endif
        {0x80004005U, "could not start", "try another camera"}};
    Window window;
    window.wait_for_list();
    window.choose(0);
    for (const auto& entry : cases) {
        g_script->opening_error = static_cast<std::int32_t>(entry.code);
        window.start().click();
        window.wait_for_status(entry.status);
        CHECK(window.start().isEnabled());
        const Problem problem{WC_ERROR_CAPTURE_FAILED, static_cast<std::int32_t>(entry.code), "x"};
        CHECK(explain(problem).advice.find(entry.advice) != std::string::npos);
    }
    CHECK(explain({WC_ERROR_CAPTURE_FAILED, 1, "Allow \"assume progressive\" to use it."})
              .advice.find("Treat as progressive") != std::string::npos);
    for (int code = -1; code >= -10; --code) {
        CHECK(!explain({code, 0, "x"}).what.empty() && !explain({code, 0, "x"}).advice.empty());
    }
}

void test_options() {
    OptionsPanel panel;
    CHECK(panel.options().matrix == WC_MATRIX_AUTO && panel.options().range == WC_RANGE_AUTO);
    CHECK(!panel.options().assume_progressive);
    panel.findChild<QComboBox*>("matrix")->setCurrentIndex(2);
    panel.findChild<QComboBox*>("range")->setCurrentIndex(2);
    panel.findChild<QCheckBox*>("progressive")->setChecked(true);
    const auto options = panel.options();
    CHECK(options.matrix == WC_MATRIX_BT709 && options.range == WC_RANGE_FULL && options.assume_progressive);

    CaptureSession session([]() {});
    session.refresh();
    Update update;
    pump([&]() { update = session.take(); return update.list_state == ListState::ready; }, "No list.");
    session.start(update.devices.back().identity, options);
    pump([&]() { update = session.take(); return update.format.has_value(); }, "No format.");
    CHECK(update.format->matrix == WC_MATRIX_BT709 && update.format->matrix_origin == WC_ORIGIN_CHOSEN);
    CHECK(update.format->range == WC_RANGE_FULL && update.format->range_origin == WC_ORIGIN_CHOSEN);
    // A device that is not in the list is refused, not replaced.
    session.stop();
    pump([&]() { return session.take().phase == Phase::idle; }, "It did not stop.");
    session.start(Identity{9}, {});
    pump([&]() { return session.take().phase == Phase::failed; }, "It was not refused.");
    CHECK_EQ(session.take().problem.code, WC_ERROR_STALE_SELECTION);
}

void test_about() {
    Window window;
    window.wait_for_list();
    window.window().findChild<QPushButton*>("about")->click();
    auto* const box = window.window().findChild<QMessageBox*>("notice");
    CHECK(box != nullptr && box->isVisible());
    for (const char* const part : {"Lesser General Public License", "The Qt Company", "NOTICE.txt", qVersion()}) {
        CHECK(box->text().contains(QLatin1StringView{part}));
    }
    box->close();
    pump([&]() { return window.window().findChild<QMessageBox*>("notice") == nullptr; }, "The notice stayed.");
}

void test_partial_list() {
    g_script->pattern = PatternAnswer::refuse;
    Window window;
    window.wait_for_list();
    CHECK(window.devices().count() == 2 && window.warning().isVisible());
    CHECK(window.warning().text().startsWith("Not every device"));
    CHECK_EQ(window.devices().currentIndex(), -1); // Still no camera chosen by itself
    CHECK(!window.start().isEnabled());

    g_script->listing_error = -7;
    window.refresh().click();
    window.wait_for_list();
    CHECK(window.devices().count() == 0 && window.warning().isVisible());
    CHECK(window.warning().text().startsWith("The cameras could not be listed"));

    g_script->pattern = PatternAnswer::accept;
    window.refresh().click();
    window.wait_for_list();
    CHECK(window.devices().count() == 1 && window.warning().isVisible());
    CHECK(window.start().isEnabled()); // The test pattern works without cameras

    g_script->listing_error = 0;
    window.refresh().click();
    window.wait_for_list();
    CHECK(window.devices().count() == 3 && !window.warning().isVisible());
}

} // namespace

webcam_interface::CaptureRuntime& webcam_interface::process_runtime() {
    static auto& runtime = new_runtime(scripted_config(g_script));
    return runtime;
}

int main(int argc, char** argv) {
    QApplication application(argc, argv);
    const TestCase tests[] = {
        TestCase{"VIEWER.PatternFrames", test_pattern_frames},
        TestCase{"VIEWER.StopClearsPicture", test_stop_clears_picture},
        TestCase{"VIEWER.WorkerException", test_worker_exception},
        TestCase{"VIEWER.AspectRatio", test_aspect_ratio},
        TestCase{"VIEWER.Colours", test_colours},
        TestCase{"VIEWER.FramesAreReleased", test_frames_are_released},
        TestCase{"VIEWER.StaysResponsive", test_stays_responsive},
        TestCase{"VIEWER.CloseWhileStuck", test_close_while_stuck},
        TestCase{"VIEWER.NoCameraWithoutStart", test_no_camera_without_start},
        TestCase{"VIEWER.KeepsChoice", test_keeps_choice},
        TestCase{"VIEWER.DuplicateNames", test_duplicate_names},
        TestCase{"VIEWER.LostCamera", test_lost_camera},
        TestCase{"VIEWER.FrozenCamera", test_frozen_camera},
        TestCase{"VIEWER.BusyCamera", test_busy_camera},
        TestCase{"VIEWER.Options", test_options},
        TestCase{"VIEWER.PartialList", test_partial_list},
        TestCase{"VIEWER.About", test_about}
    };
    return run_tests(tests, argc, argv);
}
