#pragma once

#include <string>
#include "driver/i2c_master.h"

namespace esp_brookesia::apps {
class Battery {
public:
    std::string status();

private:
    i2c_master_dev_handle_t battery_device = nullptr;
};
} // namespace esp_brookesia::apps
