#pragma once

#include "capture_session.hpp"
#include "device_list.hpp"
#include "options_panel.hpp"
#include "video_widget.hpp"

#include <QLabel>
#include <QMainWindow>
#include <QPushButton>

namespace viewer {

class MainWindow final : public QMainWindow {
public:
    MainWindow();
    ~MainWindow() override;

    // Call after the event loop has ended. Returns false if a stuck camera was left behind.
    bool finish_close() { return session_->finish_close(); }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void show_update();
    void press_start_or_stop();
    void refresh();
    void show_state();
    void show_about();

    VideoWidget* video_;
    DeviceList* devices_;
    QPushButton* refresh_;
    QPushButton* start_;
    OptionsPanel* options_;
    QLabel* warning_;
    QLabel* status_;
    Update shown_; // Without the picture
    std::uint64_t shown_list_{};
    std::unique_ptr<CaptureSession> session_;
};

} // namespace viewer
