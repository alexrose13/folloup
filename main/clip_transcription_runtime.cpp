#include "clip_transcription_runtime.h"

#include <atomic>
#include <memory>

#include "epaper_ui/toast.h"
#include "esp_log.h"
#include "followup_stack_monitor.h"
#include "followup_task_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "overlay_runtime.h"
#include "recording_session_service.h"

namespace clip_transcription_runtime {
namespace {

using recording_session_service::ArchivedTranscriptionStart;

constexpr const char* kTag = "ClipTranscribe";
constexpr uint32_t kWorkerStackBytes = 8192;

std::atomic<bool> s_worker_active{false};
std::atomic<uint32_t> s_lowest_free_stack{UINT32_MAX};

void TranscribeWorker(void* arg)
{
    std::unique_ptr<std::string> recording_id(static_cast<std::string*>(arg));
    if (recording_id != nullptr &&
        recording_session_service::BeginArchivedTranscription(*recording_id) ==
            ArchivedTranscriptionStart::kQueued) {
        epaper_ui::ToastState toast = {};
        toast.visible = true;
        toast.body_text = "Queued for transcription";
        (void)overlay_runtime::ShowToastForDuration(toast, 2500);
    }
    // vTaskDelete never returns, so nothing left on this stack would be destroyed.
    recording_id.reset();
    followup_task_config::LogStackLowWater(&s_lowest_free_stack);
    s_worker_active.store(false, std::memory_order_release);
    vTaskDelete(nullptr);
}

}  // namespace

bool TranscribeAsync(const std::string& recording_id)
{
    if (recording_id.empty()) {
        return false;
    }

    bool expected = false;
    if (!s_worker_active.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return false;
    }

    auto* recording_id_arg = new std::string(recording_id);
    const BaseType_t created = xTaskCreatePinnedToCore(
        TranscribeWorker, "clip_txcribe", kWorkerStackBytes, recording_id_arg,
        followup_task_config::kPriorityGemini, nullptr, followup_task_config::kAppCore);
    if (created != pdPASS) {
        delete recording_id_arg;
        s_worker_active.store(false, std::memory_order_release);
        ESP_LOGW(kTag, "Failed to start transcription worker for %s", recording_id.c_str());
        return false;
    }
    return true;
}

}  // namespace clip_transcription_runtime
