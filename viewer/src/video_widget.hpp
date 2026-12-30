#pragma once

#include "capture_session.hpp"

#include <QString>
#include <QWidget>

namespace viewer {

// The largest rectangle with the shape of the picture, centred in the area. Empty if there is none.
[[nodiscard]] QRect fit(QSize picture, QSize area);

// Draws the newest picture, or a text when there is none. Never keeps an older picture.
class VideoWidget final : public QWidget {
public:
    explicit VideoWidget(QWidget* parent = nullptr);

    void show_picture(std::shared_ptr<const Picture> picture);
    // Removes the picture at once.
    void show_text(const QString& text);
    [[nodiscard]] bool has_picture() const { return picture_ != nullptr; }

    [[nodiscard]] QSize sizeHint() const override { return {640, 480}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::shared_ptr<const Picture> picture_;
    QString text_;
};

} // namespace viewer
