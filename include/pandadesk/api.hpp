#pragma once

#include <string>

#include "esp_err.h"

namespace pandadesk::api {
bool schedule_restart();
std::string firmware_update_state();
void start();
}
