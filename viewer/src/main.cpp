#include "main_window.hpp"

#include <QApplication>

int main(int argc, char** argv) {
    QApplication application(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Webcam Viewer"));
    viewer::MainWindow window;
    window.show();
    const int result = QApplication::exec();
    // The window is already gone. A stuck camera cannot keep the program alive.
    window.finish_close();
    return result;
}
