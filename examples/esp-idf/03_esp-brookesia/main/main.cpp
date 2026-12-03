/*
 * SPDX-FileCopyrightText: 2023-2025 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include <algorithm>
#include "bsp/esp-bsp.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_brookesia.hpp"
#include "gridweaver_screen.h"
#include "boost/thread.hpp"
#ifdef ESP_UTILS_LOG_TAG
#   undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "Main"
#include "esp_lib_utils.h"

using namespace esp_brookesia;
using namespace esp_brookesia::gui;
using namespace esp_brookesia::systems::phone;

constexpr bool EXAMPLE_SHOW_MEM_INFO = false;

namespace {
constexpr gpio_num_t boot_button_gpio = GPIO_NUM_0;
constexpr uint32_t debounce_ms = 30;
constexpr uint32_t double_click_ms = 300;
constexpr uint32_t long_press_ms = 500;
constexpr uint32_t brightness_repeat_ms = 180;
constexpr uint32_t other_page_idle_ms = 300000;
constexpr uint32_t home_screen_idle_ms = 7200000;
constexpr int initial_brightness = 40;
constexpr int minimum_brightness = 5;
constexpr int maximum_brightness = 80;
constexpr int brightness_step = 5;

class ScreenControls {
public:
    bool start(lv_display_t *display, lv_timer_t *clock_timer)
    {
        const gpio_config_t config = {
            .pin_bit_mask = 1ULL << boot_button_gpio,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        if (gpio_config(&config) != ESP_OK) return false;
        display_ = display;
        clock_timer_ = clock_timer;
        touch_ = bsp_display_get_input_dev();
        if (!touch_) return false;
        if (bsp_display_standby_init(boot_button_gpio, [](void *ctx) {
                static_cast<ScreenControls *>(ctx)->wake();
            }, this) != ESP_OK) return false;
        lv_display_trigger_activity(display_);
        return lv_timer_create([](lv_timer_t *timer) {
            static_cast<ScreenControls *>(lv_timer_get_user_data(timer))->poll();
        }, 10, this) != nullptr;
    }

private:
    void sleep()
    {
        screen_enabled_ = false;
        lv_indev_reset(touch_, nullptr);
        lv_indev_enable(touch_, false);
        esp_brookesia::apps::gridweaver_set_screen_enabled(false);
        if (clock_timer_) lv_timer_pause(clock_timer_);
        bsp_display_request_standby();
    }

    void wake()
    {
        screen_enabled_ = true;
        raw_pressed_ = pressed_ = gpio_get_level(boot_button_gpio) == 0;
        raw_changed_at_ = lv_tick_get();
        ignore_wake_key_ = true;
        waiting_for_second_ = second_press_ = held_ = false;
        lv_indev_reset(touch_, nullptr);
        lv_indev_wait_release(touch_);
        lv_indev_enable(touch_, true);
        lv_display_trigger_activity(display_);
        esp_brookesia::apps::gridweaver_set_screen_enabled(true);
        if (clock_timer_) {
            lv_timer_resume(clock_timer_);
            lv_timer_ready(clock_timer_);
        }
        lv_obj_invalidate(lv_display_get_screen_active(display_));
        lv_refr_now(display_);
        ESP_ERROR_CHECK_WITHOUT_ABORT(bsp_display_brightness_set(brightness_));
    }

    void adjust_brightness()
    {
        const int step = second_press_ ? brightness_step : -brightness_step;
        const int next = std::clamp(brightness_ + step, minimum_brightness, maximum_brightness);
        if (next == brightness_) return;
        const esp_err_t err = bsp_display_brightness_set(next);
        if (err == ESP_OK) {
            brightness_ = next;
        } else {
            ESP_LOGW("ScreenControls", "Set brightness: %s", esp_err_to_name(err));
        }
    }

    void poll()
    {
        if (!screen_enabled_) return;
        const uint32_t now = lv_tick_get();
        const bool raw_pressed = gpio_get_level(boot_button_gpio) == 0;
        if (raw_pressed != raw_pressed_) {
            raw_pressed_ = raw_pressed;
            raw_changed_at_ = now;
        }
        if (ignore_wake_key_) {
            if (!raw_pressed && now - raw_changed_at_ >= debounce_ms) {
                ignore_wake_key_ = pressed_ = false;
            }
            return;
        }
        if (raw_pressed_ != pressed_ && now - raw_changed_at_ >= debounce_ms) {
            pressed_ = raw_pressed_;
            lv_display_trigger_activity(display_);
            if (pressed_) {
                second_press_ = waiting_for_second_ && raw_changed_at_ - released_at_ <= double_click_ms;
                if (waiting_for_second_ && !second_press_) { sleep(); return; }
                waiting_for_second_ = false;
                pressed_at_ = now;
                held_ = false;
            } else if (!held_ && !second_press_) {
                released_at_ = now;
                waiting_for_second_ = true;
            }
        }

        if (pressed_ && raw_pressed_ && now - pressed_at_ >= long_press_ms &&
            (!held_ || now - brightness_changed_at_ >= brightness_repeat_ms)) {
            held_ = true;
            brightness_changed_at_ = now;
            if (screen_enabled_) adjust_brightness();
        }
        if (waiting_for_second_ && !raw_pressed_ && now - released_at_ > double_click_ms) {
            waiting_for_second_ = false;
            sleep();
            return;
        }
        if (screen_enabled_ && !raw_pressed_ && !pressed_ && !waiting_for_second_ &&
            lv_indev_get_state(touch_) != LV_INDEV_STATE_PRESSED) {
            const uint32_t inactive_ms = lv_display_get_inactive_time(display_);
            if (inactive_ms >= other_page_idle_ms && esp_brookesia::apps::gridweaver_return_to_price()) {
                lv_display_trigger_activity(display_);
            } else if (inactive_ms >= home_screen_idle_ms && esp_brookesia::apps::gridweaver_is_price_page()) {
                sleep();
            }
        }
    }

    lv_display_t *display_ = nullptr;
    lv_indev_t *touch_ = nullptr;
    lv_timer_t *clock_timer_ = nullptr;
    uint32_t raw_changed_at_ = 0;
    uint32_t pressed_at_ = 0;
    uint32_t released_at_ = 0;
    uint32_t brightness_changed_at_ = 0;
    int brightness_ = initial_brightness;
    bool screen_enabled_ = true;
    bool ignore_wake_key_ = false;
    bool raw_pressed_ = false;
    bool pressed_ = false;
    bool held_ = false;
    bool waiting_for_second_ = false;
    bool second_press_ = false;
};
} // namespace

extern "C" void app_main(void)
{
    ESP_UTILS_LOGI("Display ESP-Brookesia phone demo");
    ESP_UTILS_CHECK_ERROR_EXIT(bsp_audio_disable_amplifier(), "Disable speaker amplifier failed");
    auto display = bsp_display_start();
    ESP_UTILS_CHECK_NULL_EXIT(display, "Start display failed");

    /* Configure GUI lock */
    LvLock::registerCallbacks([](int timeout_ms) {
        esp_err_t ret = bsp_display_lock(timeout_ms);
        ESP_UTILS_CHECK_FALSE_RETURN(ret == ESP_OK, false, "Lock failed (timeout_ms: %d)", timeout_ms);

        return true;
    }, []() {
        bsp_display_unlock();
        return true;
    });

    /* Create a phone object */
    Phone *phone = new (std::nothrow) Phone();
    ESP_UTILS_CHECK_NULL_EXIT(phone, "Create phone failed");

    {
        // When operating on non-GUI tasks, should acquire a lock before operating on LVGL
        LvLockGuard gui_guard;
        ESP_UTILS_CHECK_ERROR_EXIT(bsp_display_brightness_set(initial_brightness), "Set display brightness failed");

        /* Begin the phone */
        ESP_UTILS_CHECK_FALSE_EXIT(phone->begin(), "Begin failed");
        // assert(phone->getDisplay().showContainerBorder() && "Show container border failed");

        /* Init and install apps from registry */
        static std::vector<systems::base::Manager::RegistryAppInfo> inited_apps;
        ESP_UTILS_CHECK_FALSE_EXIT(phone->initAppFromRegistry(inited_apps), "Init app registry failed");
        ESP_UTILS_CHECK_FALSE_EXIT(phone->installAppFromRegistry(inited_apps), "Install app registry failed");

        systems::base::App *gridweaver = nullptr;
        for (auto &entry : inited_apps) {
            if (std::get<0>(entry) == "Gridweaver") {
                gridweaver = std::get<1>(entry).get();
                break;
            }
        }
        ESP_UTILS_CHECK_NULL_EXIT(gridweaver, "Gridweaver app not registered");
        ESP_UTILS_CHECK_FALSE_EXIT(phone->checkAppID_Valid(gridweaver->getId()), "Gridweaver app not installed");
        systems::base::Context::AppEventData start_event = {
            .id = gridweaver->getId(),
            .type = systems::base::Context::AppEventType::START,
            .data = nullptr,
        };
        ESP_UTILS_CHECK_FALSE_EXIT(phone->sendAppEvent(&start_event), "Start Gridweaver event failed");
        ESP_UTILS_CHECK_FALSE_EXIT(phone->getManager().getActiveApp() == gridweaver, "Start Gridweaver failed");
        /* Create a timer to update the clock */
        auto clock_timer = lv_timer_create([](lv_timer_t *t) {
            time_t now;
            struct tm timeinfo;
            Phone *phone = (Phone *)t->user_data;

            ESP_UTILS_CHECK_NULL_EXIT(phone, "Invalid phone");

            time(&now);
            localtime_r(&now, &timeinfo);

            ESP_UTILS_CHECK_FALSE_EXIT(
                phone->getDisplay().getStatusBar()->setClock(timeinfo.tm_hour, timeinfo.tm_min),
                "Refresh status bar failed"
            );
        }, 1000, phone);
        static ScreenControls screen_controls;
        ESP_UTILS_CHECK_FALSE_EXIT(screen_controls.start(display, clock_timer), "Start BOOT screen controls failed");
    }

    if constexpr (EXAMPLE_SHOW_MEM_INFO) {
        esp_utils::thread_config_guard thread_config({
            .name = "mem_info",
            .stack_size = 4096,
        });
        boost::thread([ = ]() {
            char buffer[128];    /* Make sure buffer is enough for `sprintf` */
            size_t internal_free = 0;
            size_t internal_total = 0;
            size_t external_free = 0;
            size_t external_total = 0;

            while (1) {
                internal_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
                internal_total = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
                external_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
                external_total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
                sprintf(buffer,
                        "\t           Biggest /     Free /    Total\n"
                        "\t  SRAM : [%8d / %8d / %8d]\n"
                        "\t PSRAM : [%8d / %8d / %8d]",
                        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), internal_free, internal_total,
                        heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), external_free, external_total);
                ESP_UTILS_LOGI("\n%s", buffer);

                {
                    LvLockGuard gui_guard;
                    ESP_UTILS_CHECK_FALSE_EXIT(
                        phone->getDisplay().getRecentsScreen()->setMemoryLabel(
                            internal_free / 1024, internal_total / 1024, external_free / 1024, external_total / 1024
                        ), "Set memory label failed"
                    );
                }

                boost::this_thread::sleep_for(boost::chrono::seconds(5));
            }
        }).detach();
    }
}