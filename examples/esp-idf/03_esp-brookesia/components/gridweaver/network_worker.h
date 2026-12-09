#pragma once

#include <map>
#include <memory>
#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

namespace esp_brookesia::apps {

struct Request {
    unsigned int serial;
    unsigned int generation;
    int strategy_id;
    int offset;
    bool include_stats;
};

struct Result {
    Request request;
    std::string detail;
    std::map<int, int> trade_counts;
    std::string error;
};

class NetworkWorker {
public:
    const char *start();
    void cancel();
    bool submit(const Request &request);
    std::unique_ptr<Result> receive();
    bool running() const { return started; }

private:
    void run();
    QueueHandle_t requests = nullptr;
    QueueHandle_t results = nullptr;
    bool started = false;
};

} // namespace esp_brookesia::apps
