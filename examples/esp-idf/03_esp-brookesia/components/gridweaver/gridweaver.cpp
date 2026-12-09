#include "gridweaver_app.h"
#include "gridweaver_style.h"
#include "wifi_connection.h"
#include "battery.h"
#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "gridweaver_screen.h"
#include "esp_lib_utils.h"
#include <ctime>

namespace esp_brookesia::apps {
namespace {
constexpr uint32_t pixel_shift_interval_ms = 60000;
constexpr uint32_t refresh_update_ms = 50;
NetworkWorker worker;
Battery battery;
bool screen_enabled = true;
unsigned int next_serial;
} // namespace

bool Gridweaver::run()
{
    auto screen = lv_screen_active();
    style_surface(screen, 0x000000);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    auto content = lv_obj_create(screen);
    lv_obj_remove_style_all(content);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(content, lv_pct(100), lv_pct(100));
    lv_obj_center(content);
    lv_obj_set_style_pad_top(content, 8, 0);
    lv_obj_set_style_pad_bottom(content, 8, 0);
    lv_obj_set_style_pad_row(content, 5, 0);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(content, [](lv_event_t *e) {
        auto app = static_cast<Gridweaver *>(lv_event_get_user_data(e));
        if (app->view_mode == ViewMode::PRICE_DISPLAY) {
            app->view_mode = ViewMode::DETAIL;
            app->request_data();
        }
    }, LV_EVENT_CLICKED, this);
    auto status_row = lv_obj_create(content);
    lv_obj_remove_style_all(status_row);
    lv_obj_remove_flag(status_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(status_row, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_size(status_row, lv_pct(90), lv_font_get_line_height(status_font) + 4);
    lv_obj_set_style_pad_column(status_row, 8, 0);
    lv_obj_set_flex_flow(status_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    status_label = lv_label_create(status_row);
    lv_obj_set_style_text_color(status_label, lv_color_hex(muted_text_color), 0);
    lv_obj_set_style_text_font(status_label, status_font, 0);
    lv_label_set_text(status_label, "--:--:--  --%");
    auto wifi_icon = lv_label_create(status_row);
    lv_obj_set_style_text_color(wifi_icon, lv_color_hex(muted_text_color), 0);
    lv_obj_set_style_text_font(wifi_icon, status_font, 0);
    lv_label_set_text(wifi_icon, LV_SYMBOL_WIFI);
    wifi_disconnected = lv_label_create(wifi_icon);
    lv_obj_set_style_text_font(wifi_disconnected, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(wifi_disconnected, lv_color_hex(sell_color), 0);
    lv_obj_set_style_bg_color(wifi_disconnected, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(wifi_disconnected, LV_OPA_COVER, 0);
    lv_label_set_text(wifi_disconnected, LV_SYMBOL_CLOSE);
    lv_obj_align(wifi_disconnected, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    toolbar = lv_obj_create(content);
    style_surface(toolbar, 0x000000);
    lv_obj_remove_flag(toolbar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(toolbar, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(toolbar, lv_pct(90), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(toolbar, 2, 0);
    lv_obj_set_style_pad_column(toolbar, 4, 0);
    lv_obj_set_style_pad_row(toolbar, 4, 0);
    lv_obj_set_flex_flow(toolbar, LV_FLEX_FLOW_ROW_WRAP);
    panel = lv_obj_create(content);
    style_surface(panel, 0x000000);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x334348), LV_PART_SCROLLBAR);
    lv_obj_set_scroll_dir(panel, LV_DIR_VER);
    lv_obj_set_size(panel, lv_pct(90), 0);
    lv_obj_set_flex_grow(panel, 1);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(panel, 6, 0);
    view_mode = ViewMode::PRICE_DISPLAY;
    strategy_id = 0;
    offset = 0;
    busy = false;
    touch_down = false;
    tracking_swipe = false;
    auto_refresh = false;
    last_refresh_second = -1;
    status_ticks = 0;
    serial = ++next_serial;
    if (const char *error = worker.start()) {
        show_message(error);
    } else {
        request_data();
    }
    refresh_timer = lv_timer_create([](lv_timer_t *t) {
        auto *app = static_cast<Gridweaver *>(lv_timer_get_user_data(t));
        app->check_trade_swipe(bsp_display_get_input_dev());
        const time_t now = time(nullptr);
        if (app->status_ticks++ % (1000 / refresh_update_ms) == 0) {
            char clock[16] = "--:--:--";
            if (wifi::synchronized()) {
                struct tm local{};
                localtime_r(&now, &local);
                snprintf(clock, sizeof(clock), "%02d:%02d:%02d", local.tm_hour, local.tm_min, local.tm_sec);
            }
            if (app->battery_ticks++ % 5 == 0) app->battery_text = battery.status();
            std::string text = std::string(clock) + "  " + app->battery_text;
            lv_label_set_text(app->status_label, text.c_str());
            if (wifi::connected()) lv_obj_add_flag(app->wifi_disconnected, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_remove_flag(app->wifi_disconnected, LV_OBJ_FLAG_HIDDEN);
        }
        while (auto result = worker.receive()) {
            if (result->request.serial == app->serial) {
                app->busy = false;
                app->render(*result);
            }
        }
        if (app->auto_refresh && now >= 0 && now % 10 == 0 && now != app->last_refresh_second) {
            app->last_refresh_second = now;
            if (!app->busy) app->request_data(true);
        }
    }, refresh_update_ms, this);
    if (!refresh_timer) {
        ESP_LOGE("Gridweaver", "Cannot create refresh timer");
        return false;
    }
    shift_index = 0;
    shift_timer = lv_timer_create([](lv_timer_t *t) {
        auto *app = static_cast<Gridweaver *>(lv_timer_get_user_data(t));
        constexpr int offsets[][2] = {{0, 0}, {-4, -4}, {4, 4}, {-4, 4}, {4, -4}};
        if (lv_indev_get_state(bsp_display_get_input_dev()) == LV_INDEV_STATE_PRESSED ||
            lv_obj_is_scrolling(app->panel)) return;
        app->shift_index = (app->shift_index + 1) % (sizeof(offsets) / sizeof(offsets[0]));
        const auto &position = offsets[app->shift_index];
        auto content = lv_obj_get_parent(app->panel);
        lv_obj_set_style_translate_x(content, position[0], 0);
        lv_obj_set_style_translate_y(content, position[1], 0);
    }, pixel_shift_interval_ms, this);
    if (!shift_timer) {
        ESP_LOGE("Gridweaver", "Cannot create pixel shift timer");
        lv_timer_delete(refresh_timer);
        refresh_timer = nullptr;
        return false;
    }
    active_instance = this;
    if (!screen_enabled) suspend_refresh();
    return true;
}

bool Gridweaver::close()
{
    if (active_instance == this) active_instance = nullptr;
    refresh_timer = nullptr;
    shift_timer = nullptr;
    return true;
}

void Gridweaver::set_screen_enabled(bool enabled)
{
    if (screen_enabled == enabled) return;
    screen_enabled = enabled;
    if (!enabled) {
        worker.cancel();
        if (active_instance) active_instance->suspend_refresh();
    } else if (active_instance) {
        active_instance->resume_refresh();
    }
}

bool Gridweaver::return_to_price()
{
    if (!active_instance || active_instance->view_mode == ViewMode::PRICE_DISPLAY) return false;
    active_instance->view_mode = ViewMode::PRICE_DISPLAY;
    active_instance->strategy_id = 0;
    active_instance->offset = 0;
    active_instance->request_data();
    return true;
}

bool Gridweaver::is_price_page()
{
    return active_instance && active_instance->view_mode == ViewMode::PRICE_DISPLAY;
}

bool Gridweaver::back() {
    if (view_mode == ViewMode::DETAIL) {
        view_mode = ViewMode::PRICE_DISPLAY;
        strategy_id = 0;
        offset = 0;
        request_data();
        return true;
    }
    if (strategy_id != 0) {
        strategy_id = 0;
        offset = 0;
        request_data();
        return true;
    }
    serial = ++next_serial;
    return notifyCoreClosed();
}

void Gridweaver::suspend_refresh()
{
    tracking_swipe = false;
    serial = ++next_serial;
    busy = false;
    lv_timer_pause(refresh_timer);
    lv_timer_pause(shift_timer);
    while (worker.receive()) {}
}

void Gridweaver::resume_refresh()
{
    battery_ticks = 0;
    status_ticks = 0;
    lv_timer_resume(refresh_timer);
    lv_timer_ready(refresh_timer);
    lv_timer_resume(shift_timer);
    lv_timer_reset(shift_timer);
    request_data(true);
}

void Gridweaver::request_data(bool preserve)
{
    if (!screen_enabled) return;
    serial = ++next_serial;
    busy = true;
    preserve_scroll = preserve;
    if (!preserve) {
        if (wifi::connected()) show_message("Loading...");
        else show_message(std::string("Version ") + build_version + "\nConnecting to Wi-Fi...");
    }
    if (!worker.running()) {
        busy = false;
        auto_refresh = false;
        show_message("Network worker unavailable");
        return;
    }
    const Request request{serial, wifi::generation(), strategy_id, offset,
                          view_mode == ViewMode::DETAIL && strategy_id == 0};
    auto_refresh = true;
    if (!worker.submit(request)) {
        busy = false;
        show_message("Cannot queue request");
    }
}

void gridweaver_set_screen_enabled(bool enabled)
{
    Gridweaver::set_screen_enabled(enabled);
}

bool gridweaver_return_to_price()
{
    return Gridweaver::return_to_price();
}

bool gridweaver_is_price_page()
{
    return Gridweaver::is_price_page();
}

ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, Gridweaver, "Gridweaver", []() {
    return std::make_shared<Gridweaver>();
})
} // namespace esp_brookesia::apps
