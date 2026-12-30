#include "device_list.hpp"

#include <QSignalBlocker>

#include <algorithm>

namespace viewer {

std::optional<std::size_t> find_again(const std::vector<Device>& devices, const Identity& wanted) {
    const auto same = [&wanted](const Device& device) { return device.identity == wanted; };
    if (wanted == Identity{} || std::count_if(devices.begin(), devices.end(), same) != 1) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(std::find_if(devices.begin(), devices.end(), same) - devices.begin());
}

std::vector<QString> labels(const std::vector<Device>& devices) {
    std::vector<QString> result;
    for (std::size_t i = 0; i < devices.size(); ++i) {
        const auto same = [&](const Device& other) { return other.name == devices[i].name; };
        auto text = QString::fromStdString(devices[i].name);
        if (std::count_if(devices.begin(), devices.end(), same) > 1) {
            const auto number = 1 + std::count_if(devices.begin(), devices.begin() + static_cast<std::ptrdiff_t>(i), same);
            text += QStringLiteral(" (%1)").arg(number);
        }
        result.push_back(std::move(text));
    }
    return result;
}

DeviceList::DeviceList(QWidget* parent) : QComboBox(parent) {
    setAccessibleName(QStringLiteral("Camera"));
    setPlaceholderText(QStringLiteral("Choose a camera"));
    setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    setMinimumContentsLength(24);
    connect(this, &QComboBox::activated, this, [this]() { remembered_ = chosen(); });
}

void DeviceList::show_devices(const std::vector<Device>& devices) {
    const QSignalBlocker quiet(this);
    devices_ = devices;
    clear();
    for (const auto& label : labels(devices_)) {
        addItem(label);
    }
    std::optional<std::size_t> place;
    if (remembered_) {
        place = find_again(devices_, *remembered_); // Stays remembered while it is unplugged
    } else {
        const auto pattern = std::find_if(devices_.begin(), devices_.end(),
            [](const Device& device) { return device.kind == WC_DEVICE_TEST_PATTERN; });
        if (pattern != devices_.end()) {
            place = static_cast<std::size_t>(pattern - devices_.begin());
            remembered_ = pattern->identity;
        }
    }
    setCurrentIndex(place ? static_cast<int>(*place) : -1);
}

std::optional<Identity> DeviceList::chosen() const {
    const auto index = currentIndex();
    if (index < 0 || static_cast<std::size_t>(index) >= devices_.size()) {
        return std::nullopt;
    }
    return devices_[static_cast<std::size_t>(index)].identity;
}

} // namespace viewer
