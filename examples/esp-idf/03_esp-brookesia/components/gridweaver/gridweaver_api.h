#pragma once

#include <string>
#include "esp_http_client.h"

class GridweaverApi {
public:
    using Cancelled = bool (*)();
    GridweaverApi(const char *url, const char *username, const char *password, Cancelled cancelled);
    ~GridweaverApi() { finish_round(); }
    GridweaverApi(const GridweaverApi &) = delete;
    GridweaverApi &operator=(const GridweaverApi &) = delete;
    void finish_round();
    bool get(const std::string &path, const std::string &query, std::string &response, std::string &error);
    bool subscribe(int strategy_id, std::string &error);
    bool unsubscribe(int strategy_id, std::string &error);

private:
    bool http(const std::string &url, const char *method, const std::string &wire_key,
              const std::string &payload, std::string &result, int &status, std::string &error);
    esp_http_client_handle_t client = nullptr;
    size_t tx_capacity = 0;
    bool login(std::string &error);
    bool request(const char *method, const std::string &path, const std::string &query,
                 const std::string &body, std::string &response, int &status, std::string &error);
    std::string url_;
    std::string username_;
    std::string password_;
    std::string token_;
    Cancelled cancelled_;
    int http_error_count_ = 0;
};
