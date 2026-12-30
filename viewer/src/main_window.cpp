#include "main_window.hpp"

#include "problem_text.hpp"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QStatusBar>
#include <QVBoxLayout>

namespace viewer {
namespace {

QString text(const std::string& value) { return QString::fromStdString(value); }

QString both(const ProblemText& problem) { return text(problem.what + "\n" + problem.advice); }

const char* name_of_format(std::uint32_t format) {
    switch (format) {
    case WC_CAMERA_FORMAT_RGB32: return "RGB32";
    case WC_CAMERA_FORMAT_YUY2: return "YUY2";
    case WC_CAMERA_FORMAT_NV12: return "NV12";
    case WC_CAMERA_FORMAT_MJPEG: return "MJPEG";
    default: return "";
    }
}

} // namespace

MainWindow::MainWindow() {
    setWindowTitle(QStringLiteral("Webcam Viewer"));
    auto* const content = new QWidget(this);
    auto* const layout = new QVBoxLayout(content);
    video_ = new VideoWidget(content);
    video_->setObjectName(QStringLiteral("video"));
    devices_ = new DeviceList(content);
    devices_->setObjectName(QStringLiteral("devices"));
    refresh_ = new QPushButton(QStringLiteral("&Refresh"), content);
    refresh_->setObjectName(QStringLiteral("refresh"));
    refresh_->setToolTip(QStringLiteral("Look for cameras again. This does not turn a camera on."));
    start_ = new QPushButton(content);
    start_->setObjectName(QStringLiteral("start"));
    options_ = new OptionsPanel(content);
    warning_ = new QLabel(content);
    warning_->setObjectName(QStringLiteral("warning"));
    warning_->setWordWrap(true);
    warning_->hide();
    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("status"));

    auto* const row = new QHBoxLayout;
    row->addWidget(devices_, 1);
    row->addWidget(refresh_);
    row->addWidget(start_);
    layout->addLayout(row);
    layout->addWidget(warning_);
    layout->addWidget(video_, 1);
    layout->addWidget(options_);
    setCentralWidget(content);
    statusBar()->addWidget(status_, 1);
    auto* const about = new QPushButton(QStringLiteral("&About"), this);
    about->setObjectName(QStringLiteral("about"));
    about->setFlat(true);
    statusBar()->addPermanentWidget(about);
    connect(about, &QPushButton::clicked, this, [this]() { show_about(); });

    connect(refresh_, &QPushButton::clicked, this, [this]() { refresh(); });
    connect(start_, &QPushButton::clicked, this, [this]() { press_start_or_stop(); });
    connect(devices_, &QComboBox::activated, this, [this]() { show_state(); });

    // Called on the worker. The queued call runs later in the window thread.
    session_ = std::make_unique<CaptureSession>([this]() {
        QMetaObject::invokeMethod(this, [this]() { show_update(); }, Qt::QueuedConnection);
    });
    refresh(); // Only lists. Nothing but the Start button turns a camera on.
}

MainWindow::~MainWindow() = default;

void MainWindow::closeEvent(QCloseEvent* event) {
    hide();
    video_->show_text({});
    session_->begin_close(); // From here on the worker does not call the window any more.
    event->accept();
}

// The licence of Qt asks for a notice that is easy to find.
void MainWindow::show_about() {
    auto* const box = new QMessageBox(QMessageBox::NoIcon, QStringLiteral("About Webcam Viewer"),
        QStringLiteral("<p><b>Webcam Viewer</b> shows a camera or a test pattern. It never saves or sends a picture. "
                       "It is in the public domain.</p>"
                       "<p>It uses the libraries of <b>Qt %1</b> under the GNU Lesser General Public License, version 3 "
                       "(LGPL). Copyright The Qt Company Ltd and other contributors. You may replace these libraries "
                       "with your own versions.</p>"
                       "<p>The licences and the way to Qt's source code are in NOTICE.txt and in the folder "
                       "\"licenses\" beside this program, or come with your system's Qt package.</p>")
            .arg(QLatin1StringView{qVersion()}),
        QMessageBox::Ok, this);
    box->setObjectName(QStringLiteral("notice"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void MainWindow::refresh() {
    session_->refresh();
    shown_ = session_->take();
    show_state();
}

void MainWindow::press_start_or_stop() {
    if (shown_.phase == Phase::starting || shown_.phase == Phase::running) {
        session_->stop();
        video_->show_text({}); // At once, before the camera has reacted
    } else if (const auto chosen = devices_->chosen()) {
        session_->start(*chosen, options_->options());
    } else {
        return;
    }
    shown_ = session_->take();
    shown_.picture.reset();
    show_state();
}

void MainWindow::show_update() {
    shown_ = session_->take();
    if (auto picture = std::move(shown_.picture)) {
        video_->show_picture(std::move(picture));
    }
    shown_.picture.reset();
    show_state();
}

void MainWindow::show_state() {
    if (shown_.list_number != shown_list_) {
        shown_list_ = shown_.list_number;
        devices_->show_devices(shown_.devices);
    }
    const bool on = shown_.phase == Phase::starting || shown_.phase == Phase::running;
    const bool idle = shown_.phase == Phase::idle || shown_.phase == Phase::failed;
    const bool listing = shown_.list_state == ListState::listing;
    start_->setText(on ? QStringLiteral("&Stop") : QStringLiteral("&Start"));
    start_->setEnabled(on || (idle && !listing && devices_->chosen().has_value()));
    refresh_->setEnabled(idle && !listing);
    devices_->setEnabled(idle && !listing);
    options_->setEnabled(idle);

    const bool list_problem = !listing && shown_.list_problem.code != WC_OK;
    if (list_problem) {
        warning_->setText(shown_.list_state == ListState::failed
            ? QStringLiteral("The cameras could not be listed. Press Refresh to try again.")
            : QStringLiteral("Not every device could be listed. You can use the ones shown here."));
        warning_->setToolTip(text(shown_.list_problem.message));
    }
    warning_->setVisible(list_problem);

    QString status;
    status_->setToolTip(text(shown_.problem.message));
    switch (shown_.phase) {
    case Phase::idle:
        status = listing ? QStringLiteral("Looking for cameras...") : QStringLiteral("Off");
        video_->show_text(devices_->chosen() || listing
            ? QStringLiteral("Press Start to see the picture.")
            : QStringLiteral("Choose a camera, then press Start."));
        break;
    case Phase::starting:
        status = QStringLiteral("Starting...");
        video_->show_text(status);
        break;
    case Phase::stopping:
        // A slow stop names its step, so a stuck camera is not a mystery.
        status = shown_.problem.message.empty() ? QStringLiteral("Stopping...") : text(shown_.problem.message);
        video_->show_text(QStringLiteral("Stopping..."));
        break;
    case Phase::failed:
        status = text(explain(shown_.problem).what);
        video_->show_text(both(explain(shown_.problem)));
        break;
    case Phase::running:
        if (shown_.stale) {
            status = QStringLiteral("No new pictures");
            video_->show_text(QStringLiteral("The camera is on but sends no new pictures."));
            break;
        }
        if (!video_->has_picture()) {
            video_->show_text(QStringLiteral("Waiting for the first picture..."));
        }
        status = QStringLiteral("On");
        if (const auto& format = shown_.format) {
            status += QStringLiteral("  |  %1 x %2 %3").arg(format->width).arg(format->height)
                .arg(QLatin1StringView{name_of_format(format->camera_format)});
        }
        if (shown_.frames_per_second > 0) {
            status += QStringLiteral("  |  %1 pictures per second").arg(shown_.frames_per_second, 0, 'f', 1);
        }
        if (shown_.frame_age_ns >= 0) {
            status += QStringLiteral("  |  %1 ms old").arg(shown_.frame_age_ns / 1'000'000);
        }
        break;
    }
    status_->setText(status);
}

} // namespace viewer
