#pragma once

#include <ctime>

#include "esp_brookesia.hpp"
#include "network_worker.h"

namespace esp_brookesia::apps {
class Gridweaver : public systems::phone::App {
public:
    Gridweaver() : App("Gridweaver", nullptr, true, false, true) {}

    bool run() override;
    bool close() override;
    static void set_screen_enabled(bool enabled);
    static bool return_to_price();
    static bool is_price_page();
    bool back() override;

private:
    enum class ViewMode {
        PRICE_DISPLAY,
        DETAIL
    };
    void suspend_refresh();
    void resume_refresh();
    void label(lv_obj_t *parent, const std::string &text);
    void button(const char *text, lv_event_cb_t callback);
    void controls(bool more);
    void check_trade_swipe(lv_indev_t *input);
    void show_message(const std::string &message);
    void request_data(bool preserve = false);
    void render(const Result &result);

    lv_obj_t *status_label = nullptr;
    lv_obj_t *wifi_disconnected = nullptr;
    lv_obj_t *toolbar = nullptr;
    lv_obj_t *panel = nullptr;
    ViewMode view_mode = ViewMode::PRICE_DISPLAY;
    unsigned int battery_ticks = 0;
    unsigned int shift_index = 0;
    unsigned int serial = 0;
    unsigned int status_ticks = 0;
    std::time_t last_refresh_second = -1;
    int strategy_id = 0;
    int offset = 0;
    bool more_trades = false;
    bool touch_down = false;
    bool tracking_swipe = false;
    lv_point_t swipe_start{};
    int swipe_page_delta = 0;
    bool confirming_release = false;
    bool busy = false;
    bool auto_refresh = false;
    bool preserve_scroll = false;
    bool market_rows_visible = false;
    lv_obj_t *empty_prices = nullptr;
    lv_timer_t *refresh_timer = nullptr;
    lv_timer_t *shift_timer = nullptr;
    static inline Gridweaver *active_instance = nullptr;
    std::string battery_text = "--%";
};

} // namespace esp_brookesia::apps
