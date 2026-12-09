#pragma once

#include <string_view>

namespace esp_brookesia::apps {

constexpr auto build_month_pos = std::string_view("JanFebMarAprMayJunJulAugSepOctNovDec")
                                     .find(std::string_view(__DATE__, 3));
static_assert(build_month_pos != std::string_view::npos, "Unknown build month");
constexpr int build_month = build_month_pos / 3 + 1;
constexpr char build_version[] = {
    '1', '.', '0', ' ', __DATE__[7], __DATE__[8], __DATE__[9], __DATE__[10], '-',
    char('0' + build_month / 10), char('0' + build_month % 10), '-',
    __DATE__[4] == ' ' ? '0' : __DATE__[4], __DATE__[5], ' ',
    __TIME__[0], __TIME__[1], ':', __TIME__[3], __TIME__[4], '\0'
};

struct WifiNetwork {
    const char *ssid;
    const char *password;
};
// Font sizes in pixels.
constexpr int status_font_size = 24;
constexpr int content_font_size = 28;

#if __has_include("config.local.h")
#include "config.local.h"
#else
constexpr WifiNetwork wifi_networks[] = {
    {"ssid1", ""},
    {"ssid2", ""},
};

constexpr char server_url[] = "https://example.com";
constexpr char server_username[] = "";
constexpr char server_password[] = "";

#endif

} // namespace esp_brookesia::apps
