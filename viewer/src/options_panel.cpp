#include "options_panel.hpp"

#include <QHBoxLayout>
#include <QLabel>

namespace viewer {

OptionsPanel::OptionsPanel(QWidget* parent)
    : QWidget(parent), matrix_(new QComboBox(this)), range_(new QComboBox(this)),
      progressive_(new QCheckBox(QStringLiteral("Treat as &progressive"), this)) {
    matrix_->setObjectName(QStringLiteral("matrix"));
    matrix_->addItem(QStringLiteral("Automatic"), WC_MATRIX_AUTO);
    matrix_->addItem(QStringLiteral("BT.601"), WC_MATRIX_BT601);
    matrix_->addItem(QStringLiteral("BT.709"), WC_MATRIX_BT709);
    matrix_->setToolTip(QStringLiteral("Try another one if skin or other colours look slightly wrong."));
    range_->setObjectName(QStringLiteral("range"));
    range_->addItem(QStringLiteral("Automatic"), WC_RANGE_AUTO);
    range_->addItem(QStringLiteral("Limited"), WC_RANGE_LIMITED);
    range_->addItem(QStringLiteral("Full"), WC_RANGE_FULL);
    range_->setToolTip(QStringLiteral("Try another one if black looks grey, or dark areas lose detail."));
    progressive_->setObjectName(QStringLiteral("progressive"));
    progressive_->setToolTip(QStringLiteral("For cameras that mark normal video as interlaced by mistake."));

    auto* const layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* const matrix_label = new QLabel(QStringLiteral("&Colours:"), this);
    matrix_label->setBuddy(matrix_);
    auto* const range_label = new QLabel(QStringLiteral("&Brightness range:"), this);
    range_label->setBuddy(range_);
    layout->addWidget(matrix_label);
    layout->addWidget(matrix_);
    layout->addWidget(range_label);
    layout->addWidget(range_);
    layout->addWidget(progressive_);
    layout->addStretch();
}

Options OptionsPanel::options() const {
    return {matrix_->currentData().toUInt(), range_->currentData().toUInt(), progressive_->isChecked()};
}

} // namespace viewer
