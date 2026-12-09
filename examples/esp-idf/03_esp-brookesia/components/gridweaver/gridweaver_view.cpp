#include "gridweaver_app.h"
#include "gridweaver_style.h"
#include "cJSON.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <cstring>
#include <ctime>
#include <iterator>
#include <string_view>
#include <tuple>
#include <vector>

namespace esp_brookesia::apps {
namespace {
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
const char *string_value(const cJSON *object, const char *key, const char *fallback = "-")
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) && item->valuestring ? item->valuestring : fallback;
}

auto strategy_sort_key(const cJSON *item)
{
    const std::string_view symbol = string_value(item, "market_symbol", "");
    const std::string_view type = string_value(item, "strategy_type", "");
    constexpr std::string_view types[] = {"spot", "long", "short", "martin"};
    const auto rank = std::find(std::begin(types), std::end(types), type) - std::begin(types);
    return std::make_tuple(strcmp(string_value(item, "status"), "offline") == 0,
                           symbol.substr(0, symbol.find('_')), rank,
                           std::string_view(string_value(item, "exchange_type", "")));
}

std::string format_number(const cJSON *item)
{
    if (!cJSON_IsNumber(item)) return "-";
    char text[32];
    snprintf(text, sizeof(text), "%.12g", item->valuedouble);
    std::string value(text);
    const auto exponent = value.find('e');
    const std::string suffix = exponent == std::string::npos ? "" : value.substr(exponent);
    if (!suffix.empty()) value.resize(exponent);
    const auto point = value.find('.');
    if (point == std::string::npos) return value + ".00" + suffix;
    value.resize(std::min(value.size(), point + 5));
    while (value.size() > point + 3 && value.back() == '0') value.pop_back();
    if (value.size() < point + 3) value.resize(point + 3, '0');
    return value + suffix;
}

std::string number_value(const cJSON *object, const char *key)
{
    return format_number(cJSON_GetObjectItemCaseSensitive(object, key));
}

std::string format_market_value(const cJSON *item)
{
    if (!cJSON_IsNumber(item) || !std::isfinite(item->valuedouble)) return "-";
    const double value = item->valuedouble;
    if (value == 0) return "0";
    const int exponent = static_cast<int>(std::floor(std::log10(std::abs(value))));
    const int decimals = std::max(0, 3 - exponent);
    char text[std::numeric_limits<double>::max_exponent10 + std::numeric_limits<double>::max_digits10 + 8];
    snprintf(text, sizeof(text), "%.*f", decimals, value);
    if (decimals > 0) {
        char *end = text + strlen(text);
        while (end[-1] == '0') --end;
        if (end[-1] == '.') --end;
        *end = '\0';
    }
    return text;
}

} // namespace

void Gridweaver::label(lv_obj_t *parent, const std::string &text)
{
    auto obj = lv_label_create(parent);
    lv_obj_set_style_text_font(obj, content_font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(text_color), 0);
    lv_obj_set_width(obj, lv_pct(100));
    lv_label_set_long_mode(obj, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(obj, text.c_str());
}

void Gridweaver::button(const char *text, lv_event_cb_t callback)
{
    auto obj = lv_button_create(toolbar);
    style_button(obj);
    lv_obj_set_style_pad_hor(obj, 8, 0);
    lv_obj_set_width(obj, lv_pct(32));
    lv_obj_set_height(obj, lv_font_get_line_height(content_font) + 12);
    lv_obj_add_event_cb(obj, callback, LV_EVENT_CLICKED, this);
    auto caption = lv_label_create(obj);
    lv_obj_set_style_text_font(caption, content_font, 0);
    lv_obj_set_style_text_color(caption, lv_color_hex(text_color), 0);
    lv_label_set_text(caption, text);
    lv_obj_center(caption);
}

void Gridweaver::controls(bool more)
{
    more_trades = more;
    lv_obj_clean(toolbar);
    if (view_mode == ViewMode::PRICE_DISPLAY) return;
    button("Home", [](lv_event_t *) {
        Gridweaver::return_to_price();
    });
    button("Back", [](lv_event_t *e) {
        auto app = static_cast<Gridweaver *>(lv_event_get_user_data(e));
        app->view_mode = ViewMode::PRICE_DISPLAY;
        app->strategy_id = 0;
        app->offset = 0;
        app->request_data();
    });
    button("Refresh", [](lv_event_t *e) {
        static_cast<Gridweaver *>(lv_event_get_user_data(e))->request_data();
    });
}

void Gridweaver::check_trade_swipe(lv_indev_t *input)
{
    const bool pressed = lv_indev_get_state(input) == LV_INDEV_STATE_PRESSED;
    if (pressed && !touch_down) {
        lv_area_t bounds;
        lv_obj_get_coords(panel, &bounds);
        lv_indev_get_point(input, &swipe_start);
        tracking_swipe = strategy_id && (!busy || preserve_scroll) &&
                         swipe_start.x >= bounds.x1 && swipe_start.x <= bounds.x2 &&
                         swipe_start.y >= bounds.y1 && swipe_start.y <= bounds.y2;
    }
    if (pressed) {
        touch_down = true;
        confirming_release = false;
        swipe_page_delta = 0;
        if (!tracking_swipe) return;
        lv_point_t swipe_end;
        lv_indev_get_point(input, &swipe_end);
        const int dy = swipe_end.y - swipe_start.y;
        constexpr int minimum_swipe_pixels = 12;
        if (std::abs(dy) < minimum_swipe_pixels ||
            std::abs(dy) <= std::abs(swipe_end.x - swipe_start.x)) return;
        if (dy < 0 && more_trades && lv_obj_get_scroll_bottom(panel) <= 0) swipe_page_delta = 20;
        if (dy > 0 && offset > 0 && lv_obj_get_scroll_top(panel) <= 0) swipe_page_delta = -20;
        return;
    }
    if (!touch_down) return;
    // Confirm lift on consecutive input samples; a brief dropout is still one drag.
    if (tracking_swipe && !confirming_release) {
        confirming_release = true;
        return;
    }
    touch_down = false;
    if (!tracking_swipe) return;
    tracking_swipe = false;
    if (!swipe_page_delta) return;
    offset = std::max(0, offset + swipe_page_delta);
    request_data();
}

void Gridweaver::show_message(const std::string &message)
{
    tracking_swipe = false;
    market_rows_visible = false;
    empty_prices = nullptr;
    lv_obj_clean(panel);
    controls(false);
    label(panel, message);
}

void Gridweaver::render(const Result &result)
{
    if (!result.error.empty()) { show_message(result.error); return; }
    Json root(cJSON_Parse(result.detail.c_str()), cJSON_Delete);
    const bool market = view_mode == ViewMode::PRICE_DISPLAY;
    const char *key = market ? "market" : (strategy_id ? "trades" : "strategies");
    const cJSON *array = root ? cJSON_GetObjectItemCaseSensitive(root.get(), key) : nullptr;
    if (!cJSON_IsArray(array)) { show_message(market ? "Invalid market response" : "Invalid strategy response"); return; }
    const int scroll = preserve_scroll ? lv_obj_get_scroll_y(panel) : 0;
    if (!market || !market_rows_visible) {
        lv_obj_clean(panel);
        empty_prices = nullptr;
        controls(strategy_id && cJSON_GetArraySize(array) == 20);
    }
    market_rows_visible = market;

    if (market) {
        std::vector<const cJSON *> prices;
        prices.reserve(cJSON_GetArraySize(array));
        const cJSON *item;
        cJSON_ArrayForEach(item, array) {
            prices.push_back(cJSON_GetObjectItemCaseSensitive(item, "price"));
        }
        std::sort(prices.begin(), prices.end(), [](const cJSON *a, const cJSON *b) {
            if (!cJSON_IsNumber(a)) return false;
            return !cJSON_IsNumber(b) || a->valuedouble > b->valuedouble;
        });
        constexpr int price_scale = 2;
        if (empty_prices && !prices.empty()) {
            lv_obj_delete(empty_prices);
            empty_prices = nullptr;
        }
        uint32_t index = 0;
        auto update_row = [&](const std::string &value, uint32_t color) {
            if (index < lv_obj_get_child_count(panel)) {
                auto row = lv_obj_get_child(panel, index++);
                auto text = lv_obj_get_child(row, 0);
                if (value != lv_label_get_text(text)) lv_label_set_text(text, value.c_str());
                return;
            }
            ++index;
            auto row = lv_obj_create(panel);
            lv_obj_remove_style_all(row);
            lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_add_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
            lv_obj_set_width(row, lv_pct(100));
            lv_obj_set_height(row, LV_SIZE_CONTENT);
            auto text = lv_label_create(row);
            lv_obj_set_width(text, lv_pct(100 / price_scale));
            lv_obj_set_style_text_font(text, content_font, 0);
            lv_obj_set_style_text_color(text, lv_color_hex(color), 0);
            lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_transform_pivot_x(text, 0, 0);
            lv_obj_set_style_transform_pivot_y(text, 0, 0);
            lv_obj_set_style_transform_scale(text, 256 * price_scale, 0);
            lv_label_set_long_mode(text, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
            lv_label_set_text(text, value.c_str());
            lv_obj_set_height(row, price_scale * lv_font_get_line_height(content_font));
        };
        const auto *balance = cJSON_GetObjectItemCaseSensitive(root.get(), "total_balance");
        update_row(format_market_value(balance), buy_color);
        for (const auto *price : prices) update_row(format_market_value(price), text_color);
        while (lv_obj_get_child_count(panel) > index + (empty_prices ? 1U : 0U)) {
            lv_obj_delete(lv_obj_get_child(panel, -1));
        }
        if (prices.empty() && !empty_prices) {
            label(panel, "No online prices");
            empty_prices = lv_obj_get_child(panel, -1);
        }
        return;
    }

    if (!strategy_id) {
        label(panel, "Strategies: " + std::to_string(cJSON_GetArraySize(array)));
        if (!cJSON_GetArraySize(array)) label(panel, "No strategies found");
        std::vector<const cJSON *> strategies;
        const cJSON *item;
        cJSON_ArrayForEach(item, array) {
            strategies.push_back(item);
        }
        std::stable_sort(strategies.begin(), strategies.end(), [](const cJSON *a, const cJSON *b) {
            return strategy_sort_key(a) < strategy_sort_key(b);
        });
        for (const cJSON *item : strategies) {
            const cJSON *id = cJSON_GetObjectItemCaseSensitive(item, "id");
            if (!cJSON_IsNumber(id) || id->valueint <= 0) continue;
            auto obj = lv_button_create(panel);
            style_button(obj);
            lv_obj_set_width(obj, lv_pct(100));
            lv_obj_set_height(obj, LV_SIZE_CONTENT);
            lv_obj_set_user_data(obj, reinterpret_cast<void *>(static_cast<intptr_t>(id->valueint)));
            lv_obj_add_event_cb(obj, [](lv_event_t *e) {
                auto app = static_cast<Gridweaver *>(lv_event_get_user_data(e));
                app->strategy_id = static_cast<int>(reinterpret_cast<intptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_target(e)))));
                app->offset = 0;
                app->request_data();
            }, LV_EVENT_CLICKED, this);
            const auto count = result.trade_counts.find(id->valueint);
            const std::string trade_count = count == result.trade_counts.end() ? "-" : std::to_string(count->second);
            label(obj, "#" + std::to_string(id->valueint) + " " + string_value(item, "market_symbol") +
                  "\n" + string_value(item, "exchange_type") + " / " + string_value(item, "strategy_type") +
                  " / " + string_value(item, "status") + " / " + string_value(item, "martin_direction") +
                  "\nPrice " + number_value(item, "current_price") + "  Position " + number_value(item, "position_size") +
                  "\nToday TP " + trade_count);
        }
        lv_obj_update_layout(panel);
        lv_obj_scroll_to_y(panel, scroll, LV_ANIM_OFF);
        return;
    }
    int displayed = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, array) {
        const char *trade_type = string_value(item, "trade_type");
        if (strcmp(trade_type, "tp") != 0 && strcmp(trade_type, "entry") != 0) continue;
        ++displayed;
        const cJSON *timestamp_item = cJSON_GetObjectItemCaseSensitive(item, "timestamp");
        std::string time_str = "-";
        if (cJSON_IsNumber(timestamp_item) && timestamp_item->valuedouble > 0) {
            time_t timestamp = static_cast<time_t>(timestamp_item->valuedouble);
            struct tm local{};
            char text[16];
            if (localtime_r(&timestamp, &local) && strftime(text, sizeof(text), "%H:%M", &local)) {
                time_str = text;
            }
        }
        const char *side = string_value(item, "side");
        const uint32_t color = strcmp(side, "buy") == 0 ? buy_color :
                               strcmp(side, "sell") == 0 ? sell_color : text_color;
        auto row = lv_obj_create(panel);
        lv_obj_remove_style_all(row);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_width(row, lv_pct(100));
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        const auto cell = [&](const std::string &text) {
            auto obj = lv_label_create(row);
            lv_obj_set_width(obj, lv_pct(25));
            lv_obj_set_style_text_font(obj, font_for_size(std::min(content_font_size, 20)), 0);
            lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
            lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_LEFT, 0);
            lv_label_set_long_mode(obj, LV_LABEL_LONG_MODE_WRAP);
            lv_label_set_text(obj, text.c_str());
        };
        cell(time_str);
        cell(number_value(item, "price"));
        cell(strcmp(side, "buy") == 0 ? "B" : strcmp(side, "sell") == 0 ? "S" : side);
        cell(strcmp(trade_type, "tp") == 0 ? "TP" : "E");
    }
    if (!displayed) label(panel, "No TP/ENTRY trades");
    lv_obj_update_layout(panel);
    lv_obj_scroll_to_y(panel, scroll, LV_ANIM_OFF);
}


} // namespace esp_brookesia::apps
