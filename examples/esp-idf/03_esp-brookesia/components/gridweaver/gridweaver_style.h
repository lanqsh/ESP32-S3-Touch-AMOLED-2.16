#pragma once

#include "config.h"
#include "lvgl.h"

namespace esp_brookesia::apps {
constexpr uint32_t text_color = 0xB0BABE;
constexpr uint32_t muted_text_color = 0x8B9B9F;
constexpr uint32_t buy_color = 0x70D49C;
constexpr uint32_t sell_color = 0xFF8080;

inline void style_surface(lv_obj_t *obj, uint32_t color)
{
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
}

inline void style_button(lv_obj_t *obj)
{
    style_surface(obj, 0x10181C);
    lv_obj_set_style_bg_color(obj, lv_color_hex(0x243138), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(obj, 0, LV_STATE_PRESSED);
    lv_obj_set_style_outline_width(obj, 0, LV_STATE_FOCUS_KEY);
}

constexpr const lv_font_t *font_for_size(int size)
{
    switch (size) {
    case 12: return &lv_font_montserrat_12;
    case 16: return &lv_font_montserrat_16;
    case 18: return &lv_font_montserrat_18;
    case 20: return &lv_font_montserrat_20;
    case 22: return &lv_font_montserrat_22;
    case 24: return &lv_font_montserrat_24;
    case 26: return &lv_font_montserrat_26;
    case 28: return &lv_font_montserrat_28;
    case 30: return &lv_font_montserrat_30;
    case 32: return &lv_font_montserrat_32;
    default: return nullptr;
    }
}

constexpr bool supported_font_size(int size)
{
    return size == 12 || (size >= 16 && size <= 32 && size % 2 == 0);
}

static_assert(supported_font_size(status_font_size), "Unsupported status_font_size");
static_assert(supported_font_size(content_font_size), "Unsupported content_font_size");
constexpr auto status_font = font_for_size(status_font_size);
constexpr auto content_font = font_for_size(content_font_size);

} // namespace esp_brookesia::apps
