#pragma once

#include "pandacore/ota.hpp"
#include <string>
#include <string_view>

namespace pandacore::github_ota {
struct Config {
    std::string_view repository; // owner/repo or https://github.com/owner/repo
    std::string_view asset_prefix; // <prefix>-v<version>-ota.bin by default
    std::string_view asset_regex{}; // Optional POSIX ERE, matched against the entire asset name
};

struct Release {
    std::string tag;
    std::string notes;
    std::string asset_name;
    std::size_t asset_size = 0;
};

enum class Check { available, current, no_release, no_asset, invalid_config, failed, reinstall };

// Blocking calls for a worker task. Use a valid system clock and the ESP-IDF
// certificate bundle. A release offer must come from check(), never the client UI.
Check check(const Config& config, std::string_view installed, Release& release);
esp_err_t install(const Config& config, const Release& release, ota::Policy policy = {});
} // namespace pandacore::github_ota
