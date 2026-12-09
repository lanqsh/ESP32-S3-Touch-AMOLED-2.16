#pragma once

namespace esp_brookesia::apps {
// Call from the LVGL task or with the GUI lock held.
void gridweaver_set_screen_enabled(bool enabled);
bool gridweaver_return_to_price();
bool gridweaver_is_price_page();
}
