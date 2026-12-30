#include "video_widget.hpp"

#include <QImage>
#include <QPainter>

#include <utility>

namespace viewer {

QRect fit(QSize picture, QSize area) {
    if (picture.isEmpty() || area.isEmpty()) {
        return {};
    }
    const auto size = picture.scaled(area, Qt::KeepAspectRatio).expandedTo({1, 1});
    return {QPoint{(area.width() - size.width()) / 2, (area.height() - size.height()) / 2}, size};
}

VideoWidget::VideoWidget(QWidget* parent) : QWidget(parent) {
    setMinimumSize(160, 120);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAttribute(Qt::WA_OpaquePaintEvent); // paintEvent fills everything
    setAccessibleName(QStringLiteral("Video"));
}

void VideoWidget::show_picture(std::shared_ptr<const Picture> picture) {
    picture_ = std::move(picture);
    text_.clear();
    update();
}

void VideoWidget::show_text(const QString& text) {
    if (picture_ || text_ != text) {
        picture_.reset();
        text_ = text;
        update();
    }
}

void VideoWidget::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor{24, 24, 24});
    if (!picture_) {
        painter.setPen(QColor{220, 220, 220});
        painter.drawText(rect().adjusted(16, 16, -16, -16), Qt::AlignCenter | Qt::TextWordWrap, text_);
        return;
    }
    // Uses the library's memory directly. A is always 255, so RGBX avoids blending.
    const auto& info = picture_->info;
    const QImage image(picture_->pixels, static_cast<int>(info.width), static_cast<int>(info.height),
        static_cast<qsizetype>(info.stride_bytes), QImage::Format_RGBX8888);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(fit(image.size(), size()), image);
}

} // namespace viewer
