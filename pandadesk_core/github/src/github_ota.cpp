#include "github_ota.hpp"
#include "release_version.hpp"

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <regex.h>
#include <strings.h>
#include <utility>

namespace pandacore::github_ota {
namespace {
constexpr std::size_t metadata_limit = 48 * 1024;
constexpr std::size_t location_limit = 2048;
constexpr std::string_view github = "https://github.com/";

Check compare_release(std::string_view tag, std::string_view installed) {
    std::array<uint32_t, 3> offered{}, running{};
    if (tag.size() > 32 || !releases::detail::parse(tag, offered) ||
        !releases::detail::parse(installed, running) || offered < running) return Check::current;
    return offered == running ? Check::reinstall : Check::available;
}

bool path_component(std::string_view value) {
    return !value.empty() && value != "." && value != ".." && value.size() <= 255 &&
           value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == value.npos;
}

std::string_view repository_name(std::string_view repo) {
    if (repo.substr(0, github.size()) == github) repo.remove_prefix(github.size());
    if (!repo.empty() && repo.back() == '/') repo.remove_suffix(1);
    if (repo.size() > 4 && repo.substr(repo.size() - 4) == ".git") repo.remove_suffix(4);
    const auto slash = repo.find('/');
    if (slash == repo.npos || !path_component(repo.substr(0, slash)) ||
        !path_component(repo.substr(slash + 1))) return {};
    return repo;
}

class AssetMatcher {
public:
    explicit AssetMatcher(const Config& config) : prefix_(config.asset_prefix) {
        if (config.asset_regex.empty()) valid = path_component(prefix_);
        else if (config.asset_regex.size() <= 256) {
            regex_ = regcomp(&pattern_, std::string(config.asset_regex).c_str(), REG_EXTENDED) == 0;
            valid = regex_;
        }
    }
    ~AssetMatcher() { if (regex_) regfree(&pattern_); }
    AssetMatcher(const AssetMatcher&) = delete;
    AssetMatcher& operator=(const AssetMatcher&) = delete;

    bool matches(const char* name, std::string_view tag) const {
        const std::string_view filename(name);
        if (!path_component(filename) || filename.size() <= 4 || filename.substr(filename.size() - 4) != ".bin")
            return false;
        if (regex_) {
            regmatch_t match;
            return regexec(&pattern_, name, 1, &match, 0) == 0 && match.rm_so == 0 &&
                   static_cast<std::size_t>(match.rm_eo) == filename.size();
        }
        tag = releases::detail::without_v(tag);
        return filename == std::string(prefix_) + "-v" + std::string(tag) + "-ota.bin";
    }

    bool valid = false;

private:
    std::string_view prefix_;
    regex_t pattern_{};
    bool regex_ = false;
};

const char* json_string(const cJSON* object, const char* field) {
    const auto* value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, field));
    return value ? value : "";
}

struct Response {
    std::string location;
    esp_http_client_handle_t client = nullptr;
    int64_t length = -1;

    ~Response() { if (client) esp_http_client_cleanup(client); }

    bool open(const std::string& url, const char* accept) {
        esp_http_client_config_t config{};
        config.url = url.c_str();
        config.user_agent = "PandaCore-OTA";
        // The signed GitHub redirect can exceed the default TX buffer by itself.
        // ESP-IDF needs room for the full request line before sending headers.
        config.buffer_size_tx = static_cast<int>(std::max<std::size_t>(DEFAULT_HTTP_BUF_SIZE, url.size() + 128));
        config.timeout_ms = 5000;
        config.disable_auto_redirect = true;
        config.crt_bundle_attach = esp_crt_bundle_attach;
        config.user_data = this;
        config.event_handler = [](esp_http_client_event_t* event) -> esp_err_t {
            if (event->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(event->header_key, "Location") &&
                std::strlen(event->header_value) <= location_limit)
                static_cast<Response*>(event->user_data)->location = event->header_value;
            return ESP_OK;
        };
        client = esp_http_client_init(&config);
        if (!client || esp_http_client_set_header(client, "Accept", accept) != ESP_OK ||
            esp_http_client_open(client, 0) != ESP_OK) return false;
        length = esp_http_client_fetch_headers(client);
        return length >= 0 || esp_http_client_is_chunked_response(client);
    }

    int status() const { return esp_http_client_get_status_code(client); }
};

bool read_metadata(Response& response, std::string& json) {
    if (response.length > static_cast<int64_t>(metadata_limit)) return false;
    const auto deadline = esp_timer_get_time() + 15000000;
    char buffer[1024];
    for (;;) {
        if (esp_timer_get_time() >= deadline) return false;
        const int count = esp_http_client_read(response.client, buffer, sizeof(buffer));
        if (count < 0 || json.size() + count > metadata_limit) return false;
        if (!count) return esp_http_client_is_complete_data_received(response.client);
        json.append(buffer, count);
    }
}

bool asset_redirect(std::string_view url) {
    if (url.find_first_of(" \t\r\n\\") != url.npos) return false;
    for (const std::string_view origin : {"https://release-assets.githubusercontent.com/",
                                          "https://objects.githubusercontent.com/",
                                          "https://github-releases.githubusercontent.com/"}) {
        if (url.substr(0, origin.size()) == origin) return true;
    }
    return false;
}

struct Download {
    esp_http_client_handle_t client;
    int64_t deadline;
    std::size_t remaining;
};

int read_asset(void* context, void* output, std::size_t size) {
    auto& download = *static_cast<Download*>(context);
    if (esp_timer_get_time() >= download.deadline) return -1;
    const int count = esp_http_client_read(download.client, static_cast<char*>(output), size);
    if (count <= 0) return count;
    if (static_cast<std::size_t>(count) > download.remaining) return -1;
    download.remaining -= count;
    if (!download.remaining && !esp_http_client_is_complete_data_received(download.client)) return -1;
    return count;
}

esp_err_t stage(Response& response, const Release& release, ota::Policy policy) {
    if (response.status() != 200 || esp_http_client_is_chunked_response(response.client) ||
        response.length != static_cast<int64_t>(release.asset_size)) return ESP_ERR_INVALID_SIZE;
    Download download{response.client, esp_timer_get_time() + 120000000, release.asset_size};
    // Validate the release tag before writing, using the same OTA policy hooks
    // in the standalone PandaCore build and in applications pinned to 0.9.0.
    struct ReleasePolicy {
        std::string_view expected;
        ota::Policy original;
    } context{releases::detail::without_v(release.tag), policy};
    policy.context = &context;
    policy.prepare = [](const esp_app_desc_t& app, void* arg) -> esp_err_t {
        const auto& policy = *static_cast<const ReleasePolicy*>(arg);
        const auto size = strnlen(app.version, sizeof(app.version));
        if (size == sizeof(app.version) ||
            releases::detail::without_v({app.version, size}) != policy.expected) return ESP_ERR_OTA_VALIDATE_FAILED;
        return policy.original.prepare ? policy.original.prepare(app, policy.original.context) : ESP_OK;
    };
    if (policy.validate) policy.validate = [](const esp_partition_t& partition, const esp_app_desc_t& app, void* arg) {
        const auto& original = static_cast<const ReleasePolicy*>(arg)->original;
        return original.validate(partition, app, original.context);
    };
    if (policy.finished) policy.finished = [](esp_err_t error, void* arg) {
        const auto& original = static_cast<const ReleasePolicy*>(arg)->original;
        original.finished(error, original.context);
    };
    return ota::install(read_asset, &download, release.asset_size, policy);
}
} // namespace

Check check(const Config& config, std::string_view installed, Release& release) {
    release = {};
    const auto repo = repository_name(config.repository);
    const AssetMatcher matcher(config);
    if (repo.empty() || !matcher.valid) return Check::invalid_config;
    std::string json;
    {
        Response response;
        if (!response.open("https://api.github.com/repos/" + std::string(repo) + "/releases/latest",
                           "application/vnd.github+json")) return Check::failed;
        if (response.status() == 404) return Check::no_release;
        if (response.status() != 200 || !read_metadata(response, json)) return Check::failed;
    }
    const std::unique_ptr<cJSON, decltype(&cJSON_Delete)> root(
        cJSON_ParseWithLengthOpts(json.c_str(), json.size() + 1, nullptr, true), cJSON_Delete);
    const auto* assets = cJSON_GetObjectItemCaseSensitive(root.get(), "assets");
    const char* tag = json_string(root.get(), "tag_name");
    if (!cJSON_IsArray(assets) || !*tag) return Check::failed;
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root.get(), "draft")) ||
        cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root.get(), "prerelease"))) return Check::no_release;
    const auto relation = compare_release(tag, installed);
    if (relation == Check::current) return relation;

    const auto* running = esp_ota_get_running_partition();
    const auto* target = esp_ota_get_next_update_partition(nullptr);
    if (!running || !target || target == running) return Check::no_asset;
    Release candidate;
    const cJSON* asset;
    cJSON_ArrayForEach(asset, assets) {
        const auto* name = json_string(asset, "name");
        const auto* size = cJSON_GetObjectItemCaseSensitive(asset, "size");
        if (std::strcmp(json_string(asset, "state"), "uploaded") || !matcher.matches(name, tag) ||
            !cJSON_IsNumber(size) || size->valueint <= 0 || size->valuedouble != size->valueint ||
            static_cast<std::size_t>(size->valueint) > target->size) continue;
        if (candidate.asset_size) return Check::no_asset;
        candidate.asset_name = name;
        candidate.asset_size = size->valueint;
    }
    if (!candidate.asset_size) return Check::no_asset;
    candidate.tag = tag;
    candidate.notes = json_string(root.get(), "body");
    release = std::move(candidate);
    return relation;
}

esp_err_t install(const Config& config, const Release& release, ota::Policy policy) {
    const auto repo = repository_name(config.repository);
    const AssetMatcher matcher(config);
    const auto* running = esp_ota_get_running_partition();
    const auto* target = esp_ota_get_next_update_partition(nullptr);
    if (!running || !target || target == running) return ESP_ERR_INVALID_STATE;
    if (repo.empty() || !matcher.valid || !matcher.matches(release.asset_name.c_str(), release.tag) ||
        compare_release(release.tag, esp_app_get_description()->version) == Check::current ||
        !release.asset_size || release.asset_size > target->size || policy.application_offset)
        return ESP_ERR_INVALID_ARG;

    std::string redirect;
    {
        Response response;
        const auto url = std::string(github) + std::string(repo) + "/releases/download/" +
                         release.tag + "/" + release.asset_name;
        if (!response.open(url, "application/octet-stream")) return ESP_FAIL;
        if (response.status() == 200) return stage(response, release, policy);
        if ((response.status() != 302 && response.status() != 307) || !asset_redirect(response.location))
            return ESP_FAIL;
        redirect = std::move(response.location);
    }
    Response response;
    if (!response.open(redirect, "application/octet-stream")) return ESP_FAIL;
    return stage(response, release, policy);
}
} // namespace pandacore::github_ota
