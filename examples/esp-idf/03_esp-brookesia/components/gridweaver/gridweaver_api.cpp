#include "gridweaver_api.h"

#include <array>
#include <algorithm>
#include <limits>
#include <memory>
#include <vector>
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "sodium.h"

namespace {
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
constexpr size_t response_limit = 512 * 1024;

std::string json_string(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsString(item) && item->valuestring ? item->valuestring : "";
}

bool serialize(cJSON *json, std::string &text)
{
    if (!json) return false;
    char *value = cJSON_PrintUnformatted(json);
    if (!value) return false;
    text = value;
    cJSON_free(value);
    return true;
}

std::string encode(const unsigned char *data, size_t size)
{
    std::string result(sodium_base64_encoded_len(size, sodium_base64_VARIANT_ORIGINAL), '\0');
    sodium_bin2base64(&result[0], result.size(), data, size, sodium_base64_VARIANT_ORIGINAL);
    result.pop_back();
    return result;
}

bool decode(const std::string &input, std::vector<unsigned char> &output)
{
    output.resize(input.size());
    size_t size = 0;
    if (sodium_base642bin(output.data(), output.size(), input.data(), input.size(), nullptr,
                          &size, nullptr, sodium_base64_VARIANT_ORIGINAL) != 0) return false;
    output.resize(size);
    return true;
}

struct Keys {
    std::array<unsigned char, crypto_kx_PUBLICKEYBYTES> public_key{};
    std::array<unsigned char, crypto_kx_SECRETKEYBYTES> secret_key{};
    std::array<unsigned char, crypto_kx_SESSIONKEYBYTES> rx{}, tx{};
    ~Keys() {
        sodium_memzero(secret_key.data(), secret_key.size());
        sodium_memzero(rx.data(), rx.size());
        sodium_memzero(tx.data(), tx.size());
    }
};

} // namespace

void GridweaverApi::finish_round()
{
    if (client) esp_http_client_cleanup(client);
    client = nullptr;
    tx_capacity = 0;
}

bool GridweaverApi::http(const std::string &url, const char *method, const std::string &wire_key,
                         const std::string &payload, std::string &result, int &status, std::string &error)
{
    if (cancelled_()) return false;
    const bool post = std::string(method) == "POST";
    size_t tx_buffer_size = 1024;
    const size_t max_buffer_size = std::numeric_limits<int>::max();
    for (size_t size : {url.size(), wire_key.size(), post ? size_t{0} : payload.size()}) {
        if (size > max_buffer_size - tx_buffer_size) {
            error = "HTTPS request headers are too large";
            return false;
        }
        tx_buffer_size += size;
    }
    if (tx_buffer_size > tx_capacity) {
        finish_round();
        esp_http_client_config_t config{};
        config.url = url.c_str();
        config.timeout_ms = 5000;
        tx_capacity = std::max<size_t>(4096, tx_buffer_size);
        config.buffer_size_tx = static_cast<int>(tx_capacity);
        config.crt_bundle_attach = esp_crt_bundle_attach;
        config.disable_auto_redirect = true;
        client = esp_http_client_init(&config);
        if (!client) { tx_capacity = 0; error = "Cannot create HTTPS client"; return false; }
    }
    esp_err_t err = esp_http_client_set_url(client, url.c_str());
    if (err == ESP_OK) err = esp_http_client_set_method(client, post ? HTTP_METHOD_POST : HTTP_METHOD_GET);
    for (const char *header : {"X-Wire-Key", "X-Wire-Data", "Content-Type"}) {
        esp_http_client_delete_header(client, header);
    }
    if (err == ESP_OK && !wire_key.empty()) err = esp_http_client_set_header(client, "X-Wire-Key", wire_key.c_str());
    if (err == ESP_OK && !wire_key.empty()) err = esp_http_client_set_header(client, post ? "Content-Type" : "X-Wire-Data", post ? "text/plain" : payload.c_str());
    if (err == ESP_OK && !cancelled_()) err = esp_http_client_open(client, post ? payload.size() : 0);
    if (err == ESP_OK && post) {
        size_t written = 0;
        while (!cancelled_() && written < payload.size()) {
            int n = esp_http_client_write(client, payload.data() + written, payload.size() - written);
            if (n <= 0) { err = ESP_FAIL; break; }
            written += n;
        }
    }
    if (err == ESP_OK && !cancelled_() && esp_http_client_fetch_headers(client) < 0) err = ESP_FAIL;
    result.clear();
    if (err == ESP_OK) {
        status = esp_http_client_get_status_code(client);
        char buffer[1024];
        while (!cancelled_()) {
            int n = esp_http_client_read(client, buffer, sizeof(buffer));
            if (n < 0) { err = ESP_FAIL; break; }
            if (n == 0) {
                if (!esp_http_client_is_complete_data_received(client)) err = ESP_FAIL;
                break;
            }
            if (result.size() + n > response_limit) { error = "Response exceeds 512 KB"; err = ESP_FAIL; break; }
            result.append(buffer, n);
        }
    }
    const bool cancelled = cancelled_();
    if (cancelled || err != ESP_OK || !esp_http_client_is_persistent_connection(client)) finish_round();
    if (cancelled) return false;
    if (err != ESP_OK) {
        http_error_count_++;
        if (http_error_count_ >= 3) {
            if (error.empty()) error = std::string("HTTPS error: ") + esp_err_to_name(err);
        }
        return false;
    }
    http_error_count_ = 0;
    return true;
}

GridweaverApi::GridweaverApi(const char *url, const char *username, const char *password, Cancelled cancelled)
    : url_(url), username_(username), password_(password), cancelled_(cancelled) {}

bool GridweaverApi::request(const char *method, const std::string &path, const std::string &query,
                            const std::string &body, std::string &response, int &status, std::string &error)
{
    if (url_.compare(0, 8, "https://") != 0 || url_.back() == '/') {
        error = "Configure HTTPS server_url without trailing slash";
        return false;
    }
    if (sodium_init() < 0) { error = "Encryption initialization failed"; return false; }
    std::string bootstrap;
    if (!http(url_ + "/api/wire/key", "GET", "", "", bootstrap, status, error)) return false;
    if (status != 200) { error = "Secure key HTTP " + std::to_string(status); return false; }
    Json key_json(cJSON_Parse(bootstrap.c_str()), cJSON_Delete);
    std::vector<unsigned char> server_key;
    if (!key_json || !decode(json_string(key_json.get(), "publicKey"), server_key) ||
        server_key.size() != crypto_kx_PUBLICKEYBYTES) {
        error = "Invalid secure server key";
        return false;
    }
    Keys keys;
    if (crypto_kx_keypair(keys.public_key.data(), keys.secret_key.data()) != 0 ||
        crypto_kx_client_session_keys(keys.rx.data(), keys.tx.data(), keys.public_key.data(),
                                      keys.secret_key.data(), server_key.data()) != 0) {
        error = "Secure key exchange failed";
        return false;
    }
    Json envelope(cJSON_CreateObject(), cJSON_Delete);
    if (!envelope || !cJSON_AddStringToObject(envelope.get(), "token", token_.c_str()) ||
        !cJSON_AddStringToObject(envelope.get(), "query", query.c_str()) ||
        !cJSON_AddStringToObject(envelope.get(), "body", body.c_str())) {
        error = "Cannot allocate request";
        return false;
    }
    std::string plain;
    if (!serialize(envelope.get(), plain)) { error = "Cannot encode request"; return false; }
    const std::string binding = std::string(method) + "\n" + path;
    const std::string aad = "gw1/request\n" + binding;
    constexpr size_t nonce_size = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
    constexpr size_t tag_size = crypto_aead_xchacha20poly1305_ietf_ABYTES;
    std::vector<unsigned char> packed(nonce_size + plain.size() + tag_size);
    randombytes_buf(packed.data(), nonce_size);
    if (crypto_aead_xchacha20poly1305_ietf_encrypt(packed.data() + nonce_size, nullptr,
        reinterpret_cast<const unsigned char *>(plain.data()), plain.size(),
        reinterpret_cast<const unsigned char *>(aad.data()), aad.size(), nullptr,
        packed.data(), keys.tx.data()) != 0) { error = "Request encryption failed"; return false; }
    sodium_memzero(&plain[0], plain.size());
    std::string encrypted;
    if (!http(url_ + path, method, encode(keys.public_key.data(), keys.public_key.size()),
              encode(packed.data(), packed.size()), encrypted, status, error)) return false;
    if (!decode(encrypted, packed) || packed.size() <= nonce_size + tag_size) {
        error = "Invalid encrypted response";
        return false;
    }
    const std::string response_aad = "gw1/response\n" + binding + "\n" + std::to_string(status);
    response.resize(packed.size() - nonce_size - tag_size);
    if (crypto_aead_xchacha20poly1305_ietf_decrypt(
            reinterpret_cast<unsigned char *>(&response[0]), nullptr, nullptr,
            packed.data() + nonce_size, packed.size() - nonce_size,
            reinterpret_cast<const unsigned char *>(response_aad.data()), response_aad.size(),
            packed.data(), keys.rx.data()) != 0) {
        response.clear();
        error = "Response authentication failed";
        return false;
    }
    return true;
}

bool GridweaverApi::login(std::string &error)
{
    if (username_.empty() || password_.empty()) { error = "Set server credentials in config.local.h"; return false; }
    Json body(cJSON_CreateObject(), cJSON_Delete);
    if (!body || !cJSON_AddStringToObject(body.get(), "username", username_.c_str()) ||
        !cJSON_AddStringToObject(body.get(), "password", password_.c_str())) {
        error = "Cannot allocate login request"; return false;
    }
    std::string text, response;
    if (!serialize(body.get(), text)) { error = "Cannot encode login"; return false; }
    int status = 0;
    bool ok = request("POST", "/api/auth/login", "", text, response, status, error);
    sodium_memzero(&text[0], text.size());
    if (!ok) return false;
    Json json(cJSON_Parse(response.c_str()), cJSON_Delete);
    if (status != 200 || !json || !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json.get(), "success"))) {
        error = json ? json_string(json.get(), "message") : "";
        if (error.empty()) error = "Login HTTP " + std::to_string(status);
        return false;
    }
    token_ = json_string(json.get(), "token");
    if (token_.empty()) { error = "Login response missing token"; return false; }
    return true;
}

bool GridweaverApi::get(const std::string &path, const std::string &query, std::string &response, std::string &error)
{
    error.clear();
    if (token_.empty() && !login(error)) return false;
    int status = 0;
    if (!request("GET", path, query, "", response, status, error)) return false;
    if (status == 401) {
        token_.clear();
        if (!login(error) || !request("GET", path, query, "", response, status, error)) return false;
    }
    if (status != 200) {
        Json json(cJSON_Parse(response.c_str()), cJSON_Delete);
        error = json ? json_string(json.get(), "message") : "";
        if (error.empty()) error = "API HTTP " + std::to_string(status);
        return false;
    }
    return true;
}

bool GridweaverApi::subscribe(int strategy_id, std::string &error)
{
    error.clear();
    if (token_.empty() && !login(error)) return false;
    std::string response;
    int status = 0;
    const std::string path = "/api/strategies/" + std::to_string(strategy_id) + "/subscribe";
    if (!request("GET", path, "", "", response, status, error)) return false;
    if (status == 401) {
        token_.clear();
        if (!login(error) || !request("GET", path, "", "", response, status, error)) return false;
    }
    if (status != 200) {
        Json json(cJSON_Parse(response.c_str()), cJSON_Delete);
        error = json ? json_string(json.get(), "message") : "";
        if (error.empty()) error = "Subscribe HTTP " + std::to_string(status);
        return false;
    }
    return true;
}

bool GridweaverApi::unsubscribe(int strategy_id, std::string &error)
{
    error.clear();
    if (token_.empty()) return true;
    std::string response;
    int status = 0;
    const std::string path = "/api/strategies/" + std::to_string(strategy_id) + "/unsubscribe";
    if (!request("GET", path, "", "", response, status, error)) return false;
    if (status == 401) {
        token_.clear();
        return true;
    }
    if (status != 200) {
        Json json(cJSON_Parse(response.c_str()), cJSON_Delete);
        error = json ? json_string(json.get(), "message") : "";
        if (error.empty()) error = "Unsubscribe HTTP " + std::to_string(status);
        return false;
    }
    return true;
}
