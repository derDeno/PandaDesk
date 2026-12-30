// Host test for the real TX loop. Run with python tests/check_jiecang_transport.py.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

// ESP-IDF interfaces outside the command path.
using esp_err_t = int;
using gpio_num_t = int;
using uart_port_t = int;
using nvs_handle_t = int;
using nvs_open_mode_t = int;
using TickType_t = uint32_t;
using UBaseType_t = unsigned;
using QueueHandle_t = void *;
using QueueSetHandle_t = void *;
using QueueSetMemberHandle_t = void *;
using SemaphoreHandle_t = void *;
enum {
  ESP_OK, ESP_FAIL, ESP_ERR_INVALID_STATE, ESP_ERR_NO_MEM, ESP_ERR_TIMEOUT, ESP_ERR_INVALID_ARG,
  ESP_ERR_NOT_SUPPORTED, ESP_ERR_NOT_ALLOWED, ESP_ERR_NOT_FOUND, NVS_READONLY, GPIO_MODE_OUTPUT,
  GPIO_NUM_19, GPIO_NUM_18, GPIO_NUM_5, GPIO_NUM_15, GPIO_NUM_10, GPIO_NUM_23, GPIO_NUM_22,
  GPIO_NUM_21, GPIO_NUM_20, GPIO_NUM_7, UART_NUM_1, UART_NUM_0, UART_DATA_8_BITS, UART_PARITY_DISABLE,
  UART_STOP_BITS_1, UART_HW_FLOWCTRL_DISABLE, UART_SCLK_DEFAULT, UART_PIN_NO_CHANGE, UART_DATA,
  UART_BREAK, UART_FIFO_OVF, UART_BUFFER_FULL, UART_FRAME_ERR, UART_PARITY_ERR
};
struct uart_event_t { int type; size_t size; };
struct uart_config_t { int baud_rate, data_bits, parity, stop_bits, flow_ctrl, rx_flow_ctrl_thresh, source_clk; };
constexpr int pdTRUE = 1, pdPASS = 1, CONFIG_LWIP_TCPIP_TASK_PRIO = 18;
constexpr TickType_t portMAX_DELAY = UINT32_MAX;
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define UNUSED_SDK_FUNCTION(name) int name(...) { assert(false); return 0; }
UNUSED_SDK_FUNCTION(nvs_open)
UNUSED_SDK_FUNCTION(nvs_get_str)
UNUSED_SDK_FUNCTION(nvs_close)
UNUSED_SDK_FUNCTION(nvs_commit)
UNUSED_SDK_FUNCTION(nvs_get_blob)
UNUSED_SDK_FUNCTION(nvs_set_blob)
enum { ESP_ERR_INVALID_SIZE = 200, ESP_ERR_INVALID_RESPONSE, NVS_READWRITE };
#include "storage.cpp"
UNUSED_SDK_FUNCTION(gpio_reset_pin)
UNUSED_SDK_FUNCTION(gpio_set_level)
UNUSED_SDK_FUNCTION(gpio_set_direction)
UNUSED_SDK_FUNCTION(uart_driver_install)
UNUSED_SDK_FUNCTION(uart_driver_delete)
UNUSED_SDK_FUNCTION(uart_set_pin)
UNUSED_SDK_FUNCTION(uart_set_rx_timeout)
UNUSED_SDK_FUNCTION(uart_param_config)
UNUSED_SDK_FUNCTION(uart_flush_input)
UNUSED_SDK_FUNCTION(uart_read_bytes)
UNUSED_SDK_FUNCTION(xQueueReset)
UNUSED_SDK_FUNCTION(xQueueOverwrite)
UNUSED_SDK_FUNCTION(xQueueAddToSet)
UNUSED_SDK_FUNCTION(xSemaphoreTake)
UNUSED_SDK_FUNCTION(xSemaphoreGive)
UNUSED_SDK_FUNCTION(xTaskCreate)
UNUSED_SDK_FUNCTION(vTaskDelete)
UNUSED_SDK_FUNCTION(vTaskDelay)
void *xQueueCreate(...) { return nullptr; }
void *xQueueCreateSet(...) { return nullptr; }
void *xSemaphoreCreateMutex(...) { return nullptr; }

static TickType_t now;
TickType_t pdMS_TO_TICKS(uint32_t ms) { return ms; }
TickType_t xTaskGetTickCount() { return now; }
int uart_wait_tx_done(...) { return ESP_OK; }
int uart_write_bytes(int, const uint8_t *, size_t);
int xQueueSendToBack(void *, const void *, int);
int xQueueSendToFront(void *, const void *, int);
int xQueueReceive(void *, void *, TickType_t);
void *xQueueSelectFromSet(void *, TickType_t);

#include "../src/jiecang_transport.cpp"

using namespace pandadesk::jiecang_transport;
using namespace pandadesk::jiecang_rj12;

struct Idle {};
static int api, handset;
static void *source;
static TxItem queued;
static void (*during_wait)();
static std::vector<std::vector<uint8_t>> sent;

int uart_write_bytes(int, const uint8_t *bytes, size_t size) {
  assert(sent.size() < 5);  // Catch unbounded retries.
  sent.emplace_back(bytes, bytes + size);
  return static_cast<int>(size);
}

int xQueueSendToBack(void *queue, const void *item, int) {
  assert(!source);
  source = queue;
  queued = *static_cast<const TxItem *>(item);
  return pdTRUE;
}
int xQueueSendToFront(void *queue, const void *item, int wait) {
  return xQueueSendToBack(queue, item, wait);
}
int xQueueReceive(void *queue, void *item, TickType_t) {
  assert(queue == source);
  *static_cast<TxItem *>(item) = queued;
  source = nullptr;
  return pdTRUE;
}
void *xQueueSelectFromSet(void *, TickType_t wait) {
  if (source) return source;
  if (wait == portMAX_DELAY) throw Idle{};
  if (during_wait) {
    auto action = during_wait;
    during_wait = nullptr;
    now += 100;
    wait -= 100;
    action();
    if (source) return source;
  }
  now += wait;
  return nullptr;
}

void report_height(uint16_t height) {
  const uint8_t params[] = {static_cast<uint8_t>(height >> 8), static_cast<uint8_t>(height), 0};
  auto frame = make_handset_command(kHeightResponse, params, 3);
  frame.bytes[0] = frame.bytes[1] = kControllerAddress;
  update_controller_state(frame);
}

void run(void (*action)() = nullptr) {
  sent.clear();
  now = 0;
  during_wait = action;
  try { tx_task(nullptr); } catch (Idle &) {}
  assert(!during_wait);
}

int main() {
  gApiTxQueue = &api;
  gHandsetTxQueue = &handset;
  gReady = gTargetHeightSupported = gHasPresetReports = true;
  gProfile = Profile::rj12;
  gPresetHeights[0] = 1000;

  // The first wake-up sample establishes a baseline. No third attempt.
  assert(queue_target_height(1000) == ESP_OK);
  run([] { report_height(750); });
  assert(now == 1000 && sent.size() == 2 && sent[0] == sent[1]);

  // An unchanged report can trigger a read-only lock refresh during the check.
  assert(queue_preset(1, 600, 1250) == ESP_OK);
  run([] { report_height(750); assert(queue_child_lock_frame(false) == ESP_OK); });
  assert(now == 1000 && sent.size() == 3 && sent[0] == sent[2] && sent[0][2] == kPresetCommands[0]);

  assert(queue_target_height(1000) == ESP_OK);
  run();  // A completely silent controller also gets just one retry.
  assert(now == 1000 && sent.size() == 2 && sent[0] == sent[1]);
  assert(queue_preset(1, 600, 1250) == ESP_OK);
  run([] { report_height(760); });
  assert(sent.size() == 1);
  assert(queue_target_height(1000) == ESP_OK);
  run([] { report_height(761); report_height(760); });
  assert(sent.size() == 1);  // Even brief motion counts.
  assert(queue_target_height(760) == ESP_OK);
  run();
  assert(sent.size() == 1);
  assert(queue_preset(1, 600, 1250) == ESP_OK);
  run([] { gPresetHeights[0] = 1050; });
  assert(sent.size() == 1);
  assert(queue_target_height(1000) == ESP_OK);
  run([] { gChildLock = 1; });
  assert(sent.size() == 1);
  gChildLock = 0;

  assert(queue_target_height(1000) == ESP_OK);
  run([] { assert(queue_move(Direction::stop, 0) == ESP_OK); });
  assert(now == 100 && sent.size() == 2 && sent.back()[2] == kStopCommand);
  assert(queue_target_height(1000) == ESP_OK);
  run([] {
    TxItem stop{};
    const auto frame = make_stop_command();
    stop.size = frame.size;
    std::memcpy(stop.bytes, frame.bytes, frame.size);
    assert(queue_handset_item(stop));
  });
  assert(now == 100 && sent.size() == 2 && sent.back()[2] == kStopCommand);
  assert(queue_target_height(1000) == ESP_OK);
  run([] { assert(queue_target_height(900) == ESP_OK); });
  assert(now == 1100 && sent.size() == 3 && sent[0] != sent[1] && sent[1] == sent[2]);
  assert(queue_target_height(1000) == ESP_OK);
  run([] { assert(queue_move(Direction::up, 300) == ESP_OK); });
  assert(now == 400 && sent.size() == 3 && sent.back()[2] == kStopCommand);
  assert(queue_save_preset(1) == ESP_OK);
  run();
  assert(now == 0 && sent.size() == 2 && sent.back()[2] == kReadSettingsCommand);
}
