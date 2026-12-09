#include "wifi_connection.h"
#include "config.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

namespace esp_brookesia::apps::wifi {
namespace {
constexpr EventBits_t wifi_connected_bit = BIT0;
constexpr EventBits_t wifi_failed_bit = BIT1;
EventGroupHandle_t wifi_events;
esp_netif_t *wifi_station;
bool wifi_initialized;
bool wifi_started;
bool sntp_initialized;
std::atomic<bool> wifi_connected{false};
std::atomic<bool> clock_synchronized{false};
std::atomic<unsigned int> network_generation{0};
unsigned int request_generation;
} // namespace

bool request_cancelled()
{
    return request_generation != network_generation.load();
}

EventBits_t wait_for_wifi(EventBits_t mask, int timeout_ms)
{
    const TickType_t start = xTaskGetTickCount();
    const TickType_t timeout = pdMS_TO_TICKS(timeout_ms);
    const TickType_t slice = pdMS_TO_TICKS(100);
    while (!request_cancelled()) {
        const TickType_t elapsed = xTaskGetTickCount() - start;
        if (elapsed >= timeout) break;
        const auto bits = xEventGroupWaitBits(wifi_events, mask, pdFALSE, pdFALSE,
                                              std::min(slice, timeout - elapsed));
        if (bits & mask) return bits;
    }
    return 0;
}

void on_wifi_event(void *, esp_event_base_t, int32_t event_id, void *)
{
    if (event_id == WIFI_EVENT_STA_DISCONNECTED && wifi_events != nullptr) {
        wifi_connected.store(false);
        xEventGroupClearBits(wifi_events, wifi_connected_bit);
        xEventGroupSetBits(wifi_events, wifi_failed_bit);
    }
}

void on_ip_event(void *, esp_event_base_t, int32_t event_id, void *)
{
    if (event_id == IP_EVENT_STA_GOT_IP && wifi_events != nullptr) {
        wifi_connected.store(true);
        xEventGroupSetBits(wifi_events, wifi_connected_bit);
    }
}

void on_time_sync(struct timeval *)
{
    clock_synchronized.store(true);
}

std::string connect_wifi()
{
    esp_err_t err;
    if (!wifi_initialized) {
        err = nvs_flash_init();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return std::string("NVS: ") + esp_err_to_name(err);
        err = esp_netif_init();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return std::string("Network init: ") + esp_err_to_name(err);
        err = esp_event_loop_create_default();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return std::string("Event loop: ") + esp_err_to_name(err);

        wifi_station = esp_netif_create_default_wifi_sta();
        if (wifi_station == nullptr) return "Cannot create Wi-Fi station";

        wifi_events = xEventGroupCreate();
        if (wifi_events == nullptr) return "Cannot create Wi-Fi event group";

        wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
        err = esp_wifi_init(&init_config);
        if (err != ESP_OK) return std::string("Wi-Fi init: ") + esp_err_to_name(err);
        err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, nullptr);
        if (err != ESP_OK) return std::string("Wi-Fi handler: ") + esp_err_to_name(err);
        err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_ip_event, nullptr);
        if (err != ESP_OK) return std::string("IP handler: ") + esp_err_to_name(err);

        err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
        if (err == ESP_OK) err = esp_wifi_set_mode(WIFI_MODE_STA);
        if (err != ESP_OK) return std::string("Wi-Fi setup: ") + esp_err_to_name(err);

        wifi_initialized = true;
    }

    if (request_cancelled()) return {};
    if (!wifi_started) {
        err = esp_wifi_start();
        if (err != ESP_OK) return std::string("Wi-Fi start: ") + esp_err_to_name(err);
        wifi_started = true;
    }
    for (int attempt = 0; attempt < 2 && !wifi_connected.load() && !request_cancelled(); ++attempt) {
        for (size_t i = 0; i < sizeof(wifi_networks) / sizeof(wifi_networks[0]) && !request_cancelled(); ++i) {
            const auto &network = wifi_networks[i];
            if (!network.ssid[0] || !network.password[0] ||
                strlen(network.ssid) > 32 || strlen(network.password) > 63) {
                return "Invalid Wi-Fi credentials in config.local.h";
            }
            wifi_config_t config{};
            memcpy(config.sta.ssid, network.ssid, strlen(network.ssid));
            memcpy(config.sta.password, network.password, strlen(network.password));
            config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
            xEventGroupClearBits(wifi_events, wifi_connected_bit | wifi_failed_bit);
            err = esp_wifi_set_config(WIFI_IF_STA, &config);
            if (err != ESP_OK) return std::string("Wi-Fi config: ") + esp_err_to_name(err);
            if (request_cancelled()) return {};
            ESP_LOGI("Gridweaver", "Connecting to Wi-Fi %s", network.ssid);
            err = esp_wifi_connect();
            if (err == ESP_OK) {
                EventBits_t bits = wait_for_wifi(wifi_connected_bit | wifi_failed_bit, 10000);
                if (request_cancelled()) return {};
                if (bits & wifi_connected_bit) {
                    ESP_LOGI("Gridweaver", "Connected to Wi-Fi %s", network.ssid);
                    break;
                }
                if (!(bits & wifi_failed_bit)) {
                    err = esp_wifi_disconnect();
                    if (err == ESP_OK) {
                        wait_for_wifi(wifi_failed_bit, 1000);
                    } else if (err != ESP_ERR_WIFI_NOT_CONNECT) {
                        return std::string("Wi-Fi disconnect: ") + esp_err_to_name(err);
                    }
                }
            } else {
                ESP_LOGW("Gridweaver", "Wi-Fi connect failed: %s", esp_err_to_name(err));
            }
            for (int i = 0; i < 10 && !request_cancelled(); ++i) vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    if (request_cancelled()) return {};
    if (!wifi_connected.load()) return "Wi-Fi connection failed; tap Refresh to retry";

    if (!clock_synchronized.load() && !sntp_initialized) {
        setenv("TZ", "CST-8", 1);
        tzset();
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        config.sync_cb = on_time_sync;
        err = esp_netif_sntp_init(&config);
        if (err != ESP_OK) return std::string("Time sync: ") + esp_err_to_name(err);
        sntp_initialized = true;
    }
    return {};
}

void stop_network()
{
    if (sntp_initialized) {
        esp_netif_sntp_deinit();
        sntp_initialized = false;
    }
    if (wifi_started) {
        const auto err = esp_wifi_stop();
        if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_STARTED) {
            ESP_LOGW("Gridweaver", "Wi-Fi stop: %s", esp_err_to_name(err));
            return;
        }
        wifi_started = false;
        wifi_connected.store(false);
    }
}

bool connected() { return wifi_connected.load(); }
bool synchronized() { return clock_synchronized.load(); }
unsigned int generation() { return network_generation.load(); }
void cancel() { network_generation.fetch_add(1); }

void begin_request(unsigned int generation)
{
    if (request_generation != generation) stop_network();
    request_generation = generation;
}

std::string ensure_ready()
{
    if (!connected() || (!sntp_initialized && !synchronized())) {
        auto error = connect_wifi();
        if (!error.empty()) return error;
    }
    for (int i = 0; i < 300 && !synchronized() && !request_cancelled(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return synchronized() ? "" : "Time sync failed; check network and retry";
}
} // namespace esp_brookesia::apps::wifi
