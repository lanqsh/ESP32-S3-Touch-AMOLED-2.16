#include "battery.h"
#include "bsp/esp-bsp.h"
#include "esp_log.h"

namespace esp_brookesia::apps {
std::string Battery::status()
{
    if (battery_device == nullptr) {
        i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
        if (bus == nullptr) return "N/A";
        i2c_device_config_t config{};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = 0x34;
        config.scl_speed_hz = 400000;
        esp_err_t err = i2c_master_bus_add_device(bus, &config, &battery_device);
        if (err != ESP_OK) {
            ESP_LOGW("Gridweaver", "Battery I2C setup: %s", esp_err_to_name(err));
            return "N/A";
        }
    }
    uint8_t reg = 0x00;
    uint8_t status[2]{};
    esp_err_t err = i2c_master_transmit_receive(battery_device, &reg, 1, status, sizeof(status), 50);
    if (err != ESP_OK) {
        ESP_LOGW("Gridweaver", "Battery status read: %s", esp_err_to_name(err));
        return "N/A";
    }
    if (!(status[0] & 0x08)) return "none";
    reg = 0xa4;
    uint8_t percent = 0;
    err = i2c_master_transmit_receive(battery_device, &reg, 1, &percent, 1, 50);
    if (err != ESP_OK) {
        ESP_LOGW("Gridweaver", "Battery percentage read: %s", esp_err_to_name(err));
        return "N/A";
    }
    if (percent > 100) {
        ESP_LOGW("Gridweaver", "Invalid battery percentage: %u", percent);
        return "N/A";
    }
    return std::to_string(percent) + "%";
}


} // namespace esp_brookesia::apps
