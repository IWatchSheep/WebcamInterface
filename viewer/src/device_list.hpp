#pragma once

#include "capture_session.hpp"

#include <QComboBox>
#include <QString>

namespace viewer {

// Where the remembered device is in this list. Nothing unless it is certainly the same one.
[[nodiscard]] std::optional<std::size_t> find_again(const std::vector<Device>& devices, const Identity& wanted);

// Names for the list. Devices with the same name get a number, so they can be told apart.
[[nodiscard]] std::vector<QString> labels(const std::vector<Device>& devices);

// Chooses the test pattern at first, never a camera. If a chosen camera is gone, nothing is chosen.
class DeviceList final : public QComboBox {
public:
    explicit DeviceList(QWidget* parent = nullptr);

    void show_devices(const std::vector<Device>& devices);
    [[nodiscard]] std::optional<Identity> chosen() const;

private:
    std::vector<Device> devices_;
    std::optional<Identity> remembered_;
};

} // namespace viewer
