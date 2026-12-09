#include "network_worker.h"
#include "wifi_connection.h"
#include "config.h"
#include "gridweaver_api.h"
#include "esp_log.h"
#include "cJSON.h"
#include <cstring>

namespace esp_brookesia::apps {

const char *NetworkWorker::start()
{
    if (started) return nullptr;
    if (!requests) requests = xQueueCreate(1, sizeof(Request));
    if (!results) results = xQueueCreate(2, sizeof(Result *));
    if (!requests || !results) return "Cannot allocate request queues";
    auto task = [](void *self) { static_cast<NetworkWorker *>(self)->run(); };
    if (xTaskCreate(task, "gridweaver", 16384, this, 4, nullptr) != pdPASS) return "Cannot start network worker";
    started = true;
    return nullptr;
}

void NetworkWorker::cancel()
{
    wifi::cancel();
    if (started) {
        const Request stop{};
        xQueueOverwrite(requests, &stop);
    }
}

bool NetworkWorker::submit(const Request &request)
{
    return started && xQueueOverwrite(requests, &request) == pdPASS;
}

std::unique_ptr<Result> NetworkWorker::receive()
{
    Result *result = nullptr;
    if (results) xQueueReceive(results, &result, 0);
    return std::unique_ptr<Result>(result);
}

using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

void NetworkWorker::run()
{
    GridweaverApi api(server_url, server_username, server_password, wifi::request_cancelled);
    Request request{};
    for (;;) {
        if (xQueueReceive(requests, &request, portMAX_DELAY) != pdTRUE) continue;
        if (!request.serial) {
            wifi::stop_network();
            continue;
        }
        wifi::begin_request(request.generation);
        if (wifi::request_cancelled()) continue;
        auto result = std::make_unique<Result>();
        result->request = request;
        result->error = wifi::ensure_ready();
        if (result->error.empty() && !wifi::request_cancelled()) {
            if (request.strategy_id == 0 && !request.include_stats) {
                api.get("/api/market", "", result->detail, result->error);
            } else if (request.strategy_id == 0) {
                if (api.get("/api/strategies", "", result->detail, result->error)) {
                    Json root(cJSON_Parse(result->detail.c_str()), cJSON_Delete);
                    const cJSON *strategies = root ? cJSON_GetObjectItemCaseSensitive(root.get(), "strategies") : nullptr;
                    if (cJSON_IsArray(strategies)) {
                        const cJSON *item;
                        cJSON_ArrayForEach(item, strategies) {
                            if (wifi::request_cancelled()) break;
                            const cJSON *id = cJSON_GetObjectItemCaseSensitive(item, "id");
                            if (!cJSON_IsNumber(id) || id->valueint <= 0) continue;
                            const cJSON *status = cJSON_GetObjectItemCaseSensitive(item, "status");
                            const char *status_str = cJSON_IsString(status) && status->valuestring ? status->valuestring : "";
                            if (strcmp(status_str, "online") == 0) {
                                std::string sub_error;
                                if (!api.subscribe(id->valueint, sub_error)) {
                                    ESP_LOGW("Gridweaver", "Subscribe strategy %d: %s", id->valueint, sub_error.c_str());
                                } else {
                                    ESP_LOGI("Gridweaver", "Subscribed to strategy %d", id->valueint);
                                }
                            }
                            std::string detail, error;
                            const std::string path = "/api/strategies/" + std::to_string(id->valueint) + "/detail";
                            if (!api.get(path, "period=today", detail, error)) {
                                if (!wifi::request_cancelled()) ESP_LOGW("Gridweaver", "Trade count for strategy %d: %s", id->valueint, error.c_str());
                                continue;
                            }
                            Json response(cJSON_Parse(detail.c_str()), cJSON_Delete);
                            const cJSON *stats = response ? cJSON_GetObjectItemCaseSensitive(response.get(), "stats") : nullptr;
                            const cJSON *count = stats ? cJSON_GetObjectItemCaseSensitive(stats, "trade_count") : nullptr;
                            if (!cJSON_IsNumber(count) || count->valuedouble < 0) {
                                ESP_LOGW("Gridweaver", "Invalid trade count for strategy %d", id->valueint);
                                continue;
                            }
                            result->trade_counts[id->valueint] = count->valueint;
                        }
                    }
                }
            } else {
                const std::string base = "/api/strategies/" + std::to_string(request.strategy_id);
                api.get(base + "/trades", "limit=20&offset=" + std::to_string(request.offset),
                        result->detail, result->error);
            }
        }
        api.finish_round();
        if (wifi::request_cancelled()) {
            wifi::stop_network();
            continue;
        }
        if (!result->error.empty()) ESP_LOGW("Gridweaver", "%s", result->error.c_str());
        Result *message = result.release();
        if (xQueueSend(results, &message, 0) != pdTRUE) {
            Result *old = nullptr;
            if (xQueueReceive(results, &old, 0) == pdTRUE) delete old;
            if (xQueueSend(results, &message, 0) != pdTRUE) delete message;
        }
    }
}

} // namespace esp_brookesia::apps
