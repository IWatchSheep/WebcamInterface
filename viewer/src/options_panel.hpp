#pragma once

#include "capture_session.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QWidget>

namespace viewer {

class OptionsPanel final : public QWidget {
public:
    explicit OptionsPanel(QWidget* parent = nullptr);
    [[nodiscard]] Options options() const;

private:
    QComboBox* matrix_;
    QComboBox* range_;
    QCheckBox* progressive_;
};

} // namespace viewer
