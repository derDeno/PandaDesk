#include "pandadesk/logs.hpp"

#include <cstdarg>
#include <cstdio>

#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

#ifdef CONFIG_PANDACORE_LOGGING
#include "pandacore/logs.hpp"
#endif

namespace pandadesk::logs {
namespace {
#ifdef CONFIG_PANDACORE_LOGGING
static_assert(CONFIG_PANDACORE_LOG_CAPACITY == kCapacity, "Preserve the PandaDesk log capacity");
#else
Buffer buffer;
portMUX_TYPE buffer_lock = portMUX_INITIALIZER_UNLOCKED;
#endif
vprintf_like_t previous_output = nullptr;
uint32_t boot = 0;

int capture(const char *format, va_list arguments) {
  char text[512];
  va_list copy;
  va_copy(copy, arguments);
  const int length = std::vsnprintf(text, sizeof(text), format, copy);
  va_end(copy);
  if (length > 0) {
    const size_t size = static_cast<size_t>(length) < sizeof(text) ? length : sizeof(text) - 1;
    // shortcut: cap each log fragment at 511 bytes; increase if diagnostics need longer messages.
    if (static_cast<size_t>(length) >= sizeof(text)) text[size - 1] = '\n';
#ifdef CONFIG_PANDACORE_LOGGING
    pandacore::logs::write(text, size);
#else
    portENTER_CRITICAL(&buffer_lock);
    buffer.append(text, size);
    portEXIT_CRITICAL(&buffer_lock);
#endif
  }
  return previous_output(format, arguments);
}
}  // namespace

void start() {
  if (previous_output != nullptr) return;
  boot = esp_random();
  previous_output = &std::vprintf;
  previous_output = esp_log_set_vprintf(capture);
}

uint32_t boot_id() { return boot; }

Snapshot read(uint64_t since, char *output) {
#ifdef CONFIG_PANDACORE_LOGGING
  const auto snapshot = pandacore::logs::read(since, output, kCapacity);
  return {snapshot.next, snapshot.size, snapshot.dropped};
#else
  portENTER_CRITICAL(&buffer_lock);
  const Snapshot snapshot = buffer.read(since, output);
  portEXIT_CRITICAL(&buffer_lock);
  return snapshot;
#endif
}
}  // namespace pandadesk::logs
