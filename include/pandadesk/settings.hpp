#pragma once

#include "nvs.h"
#include "sdkconfig.h"

#ifdef CONFIG_PANDACORE_STORAGE
#include "pandacore/storage.hpp"
#endif

namespace pandadesk {

#ifdef CONFIG_PANDACORE_STORAGE
using SettingsNamespace = pandacore::storage::Namespace;
#else
class SettingsNamespace {
 public:
  SettingsNamespace(const char *name, nvs_open_mode_t mode)
      : status_(nvs_open(name, mode, &handle_)) {}
  ~SettingsNamespace() { close(); }
  SettingsNamespace(const SettingsNamespace &) = delete;
  SettingsNamespace &operator=(const SettingsNamespace &) = delete;

  esp_err_t status() const { return status_; }
  nvs_handle_t handle() const { return handle_; }
  esp_err_t commit() const { return status_ == ESP_OK ? nvs_commit(handle_) : status_; }

  void close() {
    if (status_ != ESP_OK) return;
    nvs_close(handle_);
    handle_ = {};
    status_ = ESP_ERR_INVALID_STATE;
  }

 private:
  nvs_handle_t handle_{};
  esp_err_t status_;
};
#endif

}  // namespace pandadesk
