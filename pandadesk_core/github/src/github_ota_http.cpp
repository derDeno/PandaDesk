#include "github_ota_http.hpp"
#include "pandacore/http.hpp"

#include "cJSON.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <ctime>
#include <memory>
#include <utility>

namespace pandacore::github_ota {
void HttpUpdates::start_clock() {
    const std::lock_guard<std::mutex> guard(lock_);
    if (config_.repository.empty() || started_clock_ || state_ == State::checking ||
        std::time(nullptr) >= 1700000000) return;
    const esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    started_clock_ = esp_netif_sntp_init(&sntp) == ESP_OK;
}

void HttpUpdates::check_release() {
    if (started_clock_ && std::time(nullptr) < 1700000000) {
        esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000));
    }
    Release release;
    const auto result = check(config_, esp_app_get_description()->version, release);
    const std::lock_guard<std::mutex> guard(lock_);
    offer_ = std::move(release);
    reinstall_ = result == Check::reinstall;
    check_after_ = esp_timer_get_time() + 600000000;
    switch (result) {
        case Check::reinstall:
        case Check::available: state_ = State::available; break;
        case Check::current: state_ = State::current; break;
        case Check::no_release: state_ = State::no_release; break;
        case Check::no_asset: state_ = State::no_asset; break;
        case Check::invalid_config: state_ = State::check_failed; break;
        case Check::failed:
            state_ = State::check_failed;
            check_after_ = esp_timer_get_time() + 30000000;
            break;
    }
}

void HttpUpdates::stage_release() {
    // The checking worker cannot replace the offer while this worker is active.
    const auto error = github_ota::install(config_, offer_, policy_);
    const std::lock_guard<std::mutex> guard(lock_);
    state_ = error == ESP_OK ? State::staged : State::install_failed;
}

template<void (HttpUpdates::*Work)()>
bool HttpUpdates::start_worker(State next) {
    state_ = next;
    return xTaskCreate([](void* context) {
        (static_cast<HttpUpdates*>(context)->*Work)();
        vTaskDelete(nullptr);
    }, "github-ota", 8192, this, 2, nullptr) == pdPASS;
}

const char* HttpUpdates::status_name(State value) {
    switch (value) {
        case State::idle: return "idle";
        case State::checking: return "checking";
        case State::available: return "available";
        case State::current: return "current";
        case State::no_release: return "no_release";
        case State::no_asset: return "no_asset";
        case State::check_failed: return "check_failed";
        case State::installing: return "installing";
        case State::install_failed: return "install_failed";
        case State::staged: return "staged";
    }
    return "check_failed";
}

bool HttpUpdates::installing() {
    const std::lock_guard<std::mutex> guard(lock_);
    return state_ == State::installing;
}

esp_err_t HttpUpdates::status(httpd_req_t* request) {
    if (config_.repository.empty()) return http::json(request, "{\"state\":\"disabled\"}");
    start_clock();
    const std::unique_ptr<cJSON, decltype(&cJSON_Delete)> reply(cJSON_CreateObject(), cJSON_Delete);
    bool complete;
    {
        const std::lock_guard<std::mutex> guard(lock_);
        if (state_ != State::checking && state_ != State::installing && state_ != State::staged &&
            esp_timer_get_time() >= check_after_ && !start_worker<&HttpUpdates::check_release>(State::checking)) {
            state_ = State::check_failed;
            check_after_ = esp_timer_get_time() + 30000000;
        }
        complete = reply && cJSON_AddStringToObject(reply.get(), "state", status_name(state_));
        if (complete && (state_ == State::available || state_ == State::install_failed)) {
            complete = cJSON_AddStringToObject(reply.get(), "tag", offer_.tag.c_str()) &&
                       cJSON_AddStringToObject(reply.get(), "notes", offer_.notes.c_str()) &&
                       cJSON_AddBoolToObject(reply.get(), "reinstall", reinstall_);
        }
    }
    const std::unique_ptr<char, decltype(&cJSON_free)> body(
        complete ? cJSON_PrintUnformatted(reply.get()) : nullptr, cJSON_free);
    if (!body) return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Update status unavailable");
    return http::json(request, body.get());
}

esp_err_t HttpUpdates::install(httpd_req_t* request) {
    char tag[34];
    const auto size = request->content_len;
    if (!size || size >= sizeof(tag))
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Expected the release tag");
    if (http::read_body(request, tag, sizeof(tag)) != ESP_OK) return ESP_FAIL;
    const char* error = nullptr;
    {
        const std::lock_guard<std::mutex> guard(lock_);
        if ((state_ != State::available && state_ != State::install_failed) ||
            offer_.tag != std::string_view(tag, size)) error = "The selected release is no longer available";
        else if (!start_worker<&HttpUpdates::stage_release>(State::installing)) {
            state_ = State::install_failed;
            error = "Could not start the download";
        }
    }
    if (error) return httpd_resp_send_custom_err(request, "409 Conflict", error);
    return http::json(request, "{\"state\":\"installing\"}");
}
}  // namespace pandacore::github_ota
