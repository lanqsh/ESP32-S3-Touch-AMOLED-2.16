#pragma once

#include <string>

namespace esp_brookesia::apps::wifi {
bool connected();
bool synchronized();
unsigned int generation();
void cancel();
void begin_request(unsigned int generation);
bool request_cancelled();
std::string ensure_ready();
void stop_network();
} // namespace esp_brookesia::apps::wifi
