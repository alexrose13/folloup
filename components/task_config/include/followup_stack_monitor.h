#pragma once

#include <atomic>
#include <cstdint>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace followup_task_config {

// Logs the calling task's worst-case free stack whenever it reaches a new low, so a task that is
// getting close to its limit shows up in the log before it overflows. `lowest_free_bytes` is the
// caller's static, starting at UINT32_MAX.
inline void LogStackLowWater(std::atomic<uint32_t>* lowest_free_bytes)
{
    // ESP-IDF measures stacks in bytes, not words.
    const uint32_t free_bytes = static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr));
    if (free_bytes >= lowest_free_bytes->load(std::memory_order_relaxed)) {
        return;
    }
    lowest_free_bytes->store(free_bytes, std::memory_order_relaxed);
    ESP_LOGI("StackMonitor", "%s: lowest free stack %u bytes", pcTaskGetName(nullptr),
             static_cast<unsigned>(free_bytes));
}

}  // namespace followup_task_config
