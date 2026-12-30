#include "transcription_retry_service.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "esp_log.h"
#include "esp_timer.h"
#include "followup_stack_monitor.h"
#include "followup_task_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gemini_service.h"
#include "recording_archive_service.h"
#include "recording_service.h"
#include "storage_service.h"
#include "transcription_service.h"

namespace transcription_retry_service {
namespace {

constexpr const char* kTag = "TranscribeRetry";
constexpr int64_t kUsPerSecond = 1000 * 1000;
// DNS and routing are not usable the instant Wi-Fi reports an address (see gemini_service's auth
// retry), so give a new connection a moment before spending an attempt on it.
constexpr uint32_t kNetworkSettleMs = 3000;
// Covers gemini_service's own sign-in retries.
constexpr int64_t kReadyTimeoutUs = 60 * kUsPerSecond;
// Every network step in gemini_service has its own timeout, so a request always ends by itself.
// This only guards against waiting forever if that ever stops being true; it has to stay above
// the longest legitimate request (a ten-minute clip on slow Wi-Fi).
constexpr int64_t kItemTimeoutUs = 20 * 60 * kUsPerSecond;
constexpr uint32_t kPollIntervalMs = 250;
// After this many temporary failures in a row, assume the problem isn't specific to a recording
// and leave the rest of the queue for the next batch.
constexpr int kMaxConsecutiveDeferrals = 2;
// Delay before the next batch while recordings are still pending.
constexpr std::array<int64_t, 4> kBackoffSeconds = {60, 5 * 60, 15 * 60, 60 * 60};
// After a crash, leave the device usable for a while before transcribing on its own again, in case
// that is what brought it down.
constexpr int64_t kHoldAfterCrashUs = 5 * 60 * kUsPerSecond;
// Same as clip_transcription_runtime's worker: loading a clip back off SD needs a
// generously sized stack.
constexpr uint32_t kRetryTaskStackBytes = 8192;
constexpr const char* kRetryTaskName = "transcribe_retry";

std::mutex s_mutex;
Snapshot s_snapshot = {};
EventHandler s_event_handler = nullptr;
void* s_event_context = nullptr;
std::mutex s_timer_mutex;
esp_timer_handle_t s_retry_timer = nullptr;
std::atomic<size_t> s_backoff_index{0};
std::atomic<bool> s_batch_in_flight{false};
std::atomic<bool> s_queue_all_requested{false};
std::atomic<bool> s_network_connected{false};
std::atomic<bool> s_initialized{false};
std::atomic<uint32_t> s_lowest_free_stack{UINT32_MAX};

enum class ItemOutcome : uint8_t {
    kSucceeded = 0,
    kGaveUp,
    kDeferred,
    // The batch can't continue (offline, or Gemini unavailable). Nothing was charged to the item.
    kStopBatch,
};

// What the worker task reports back. Shared, so a request that outlives the wait stays safe.
struct PendingResult {
    std::atomic<bool> done{false};
    transcription_service::Result result = {};
};

struct BatchCounts {
    int attempted = 0;
    int succeeded = 0;
    int failed = 0;
    int deferred = 0;
};

void NotifyLocked()
{
    EventHandler handler = s_event_handler;
    void* context = s_event_context;
    if (handler == nullptr) {
        return;
    }
    const Event event = {.snapshot = s_snapshot};
    handler(event, context);
}

bool IsNetworkConnected()
{
    return s_network_connected.load(std::memory_order_relaxed);
}

bool IsGeminiReady()
{
    return gemini_service::GetSnapshot().runtime.ready;
}

bool WaitForGeminiReady()
{
    if (!IsGeminiReady()) {
        // Sign-in may have run out of its own retries; no-op if one is already running.
        (void)gemini_service::BeginAuthentication();
    }
    const int64_t deadline_us = esp_timer_get_time() + kReadyTimeoutUs;
    while (IsNetworkConnected()) {
        if (IsGeminiReady()) {
            return true;
        }
        if (esp_timer_get_time() > deadline_us) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(kPollIntervalMs));
    }
    return false;
}

ItemOutcome RecordFailure(const std::string& recording_id, const std::string& message,
                          bool retryable)
{
    const recording_archive_service::FailureResult saved =
        recording_archive_service::SaveTranscriptionFailure(
            recording_id, message, retryable,
            recording_archive_service::AttemptOrigin::kAutomatic);
    ESP_LOGW(kTag, "Retry for %s failed: %s (%s)", recording_id.c_str(), message.c_str(),
             saved.still_pending ? "will retry" : "giving up");
    return saved.still_pending ? ItemOutcome::kDeferred : ItemOutcome::kGaveUp;
}

// A new take has priority: don't start another upload while one is being captured or saved.
bool IsRecorderBusy()
{
    if (!recording_service::IsInitialized()) {
        return false;
    }
    const recording_service::UiState state = recording_service::GetUiState();
    return state.armed || state.recording || state.saving;
}

// Hands the clip to transcription_service, waiting for its single slot if a live recording (or a
// manual Transcribe) has it. Deliberately does not go through
// recording_session_service::BeginArchivedTranscription -- that shares a single-slot phase machine
// with the live recording UI flow, and a background batch running alongside a user press-and-hold
// would corrupt it.
bool SubmitWhenFree(const recording_service::RecordedClipPtr& clip,
                    const std::shared_ptr<PendingResult>& pending)
{
    const int64_t deadline_us = esp_timer_get_time() + kItemTimeoutUs;
    while (IsNetworkConnected() && IsGeminiReady() && esp_timer_get_time() < deadline_us) {
        if (!IsRecorderBusy() && !transcription_service::GetSnapshot().request_in_flight &&
            transcription_service::BeginTranscription(
                clip, [pending](const transcription_service::Result& result) {
                    pending->result = result;
                    pending->done.store(true, std::memory_order_release);
                })) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(kPollIntervalMs));
    }
    return false;
}

ItemOutcome StopWithoutCharge(const std::string& recording_id)
{
    (void)recording_archive_service::MarkTranscriptionNotRun(recording_id);
    return ItemOutcome::kStopBatch;
}

ItemOutcome RetryOne(const std::string& recording_id)
{
    // Counted before anything else, so that an attempt that crashes the device is counted too.
    if (!recording_archive_service::MarkTranscriptionStarted(
            recording_id, recording_archive_service::AttemptOrigin::kAutomatic)) {
        ESP_LOGW(kTag, "Retry for %s: couldn't update its metadata", recording_id.c_str());
        return ItemOutcome::kDeferred;
    }

    recording_service::RecordedClipPtr clip = recording_archive_service::LoadClip(recording_id);
    if (!clip || clip->empty()) {
        return RecordFailure(recording_id, "Couldn't read the saved recording", true);
    }

    auto pending = std::make_shared<PendingResult>();
    if (!SubmitWhenFree(clip, pending)) {
        return StopWithoutCharge(recording_id);
    }
    clip.reset();

    const int64_t deadline_us = esp_timer_get_time() + kItemTimeoutUs;
    while (!pending->done.load(std::memory_order_acquire)) {
        if (esp_timer_get_time() > deadline_us) {
            ESP_LOGW(kTag, "Retry for %s: no result", recording_id.c_str());
            return ItemOutcome::kStopBatch;
        }
        vTaskDelay(pdMS_TO_TICKS(kPollIntervalMs));
    }

    // Keep the result until the computer gives the card back; saving now would lose it.
    while (storage_service::IsUsbModeActive()) {
        vTaskDelay(pdMS_TO_TICKS(kPollIntervalMs));
    }

    const transcription_service::Result& result = pending->result;
    if (!result.success) {
        if (result.retryable && !IsNetworkConnected()) {
            return StopWithoutCharge(recording_id);  // Wi-Fi went away; not the recording's fault
        }
        return RecordFailure(
            recording_id,
            result.error_message.empty() ? "Transcription failed" : result.error_message,
            result.retryable);
    }

    const recording_archive_service::SaveResult save_result =
        recording_archive_service::SaveTranscript(recording_id, result.transcript);
    if (!save_result.transcript_saved) {
        return RecordFailure(recording_id, save_result.error_message, true);
    }

    ESP_LOGI(kTag, "Retry succeeded for %s", recording_id.c_str());
    return ItemOutcome::kSucceeded;  // SaveTranscript already clears pending_transcription.
}

void HandleQueueAllRequest()
{
    if (!s_queue_all_requested.exchange(false)) {
        return;
    }
    int count = 0;
    const bool ok = recording_archive_service::QueueAudioOnlyTranscriptions(&count);
    ESP_LOGI(kTag, "Queued audio-only recordings: ok=%d count=%d", ok ? 1 : 0, count);

    const bool online = IsNetworkConnected() && gemini_service::HasApiKey();
    std::lock_guard<std::mutex> lock(s_mutex);
    s_snapshot.last_queue_ok = ok;
    s_snapshot.last_queue_count = count;
    s_snapshot.last_queue_online = online;
    s_snapshot.last_queue_generation++;
    NotifyLocked();
}

BatchCounts ProcessQueue()
{
    BatchCounts counts = {};
    std::set<std::string> attempted;
    int consecutive_deferrals = 0;
    // List again after each pass: recordings queued while the batch was running (a new take that
    // found the transcription slot taken, or QueueAllAudioOnly) are picked up here.
    while (true) {
        HandleQueueAllRequest();
        esp_err_t status = ESP_OK;
        std::vector<std::string> queue;
        for (const auto& entry : recording_archive_service::ListRecordings(&status)) {
            if (!entry.metadata.pending_transcription ||
                attempted.count(entry.recording_id) != 0) {
                continue;
            }
            if (!entry.has_audio_file) {
                (void)recording_archive_service::ClearPendingTranscription(entry.recording_id);
                attempted.insert(entry.recording_id);
                continue;
            }
            queue.push_back(entry.recording_id);
        }
        if (status != ESP_OK) {
            ESP_LOGW(kTag, "Archive listing failed: %s", esp_err_to_name(status));
            return counts;
        }
        if (queue.empty()) {
            return counts;
        }

        for (const std::string& recording_id : queue) {
            if (storage_service::IsUsbModeActive()) {
                return counts;  // app_shell schedules another retry when OTG ends
            }
            const ItemOutcome outcome = RetryOne(recording_id);
            if (outcome == ItemOutcome::kStopBatch) {
                return counts;
            }
            attempted.insert(recording_id);
            counts.attempted++;
            if (outcome == ItemOutcome::kDeferred) {
                counts.deferred++;
                if (++consecutive_deferrals >= kMaxConsecutiveDeferrals) {
                    return counts;
                }
                continue;
            }
            consecutive_deferrals = 0;
            if (outcome == ItemOutcome::kSucceeded) {
                counts.succeeded++;
            } else {
                counts.failed++;
            }
        }
    }
}

bool CanRetryNow()
{
    return !storage_service::IsUsbModeActive() && IsNetworkConnected() &&
           gemini_service::HasApiKey() &&
           recording_archive_service::GetSnapshot().pending_transcription_count > 0;
}

bool StartBatch();

void RetryTimerCallback(void*)
{
    if (CanRetryNow()) {
        (void)StartBatch();
    }
}

int64_t RemainingCrashHoldUs()
{
    if (!recording_archive_service::RestartedAfterCrash()) {
        return 0;
    }
    return std::max<int64_t>(0, kHoldAfterCrashUs - esp_timer_get_time());
}

// Leaves an already armed timer alone, so repeated calls can't keep pushing the retry back.
void ArmRetryTimer()
{
    std::lock_guard<std::mutex> lock(s_timer_mutex);
    if (s_retry_timer == nullptr) {
        const esp_timer_create_args_t args = {
            .callback = &RetryTimerCallback,
            .arg = nullptr,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "transcribe_retry",
            .skip_unhandled_events = true,
        };
        if (esp_timer_create(&args, &s_retry_timer) != ESP_OK) {
            ESP_LOGW(kTag, "Failed to create retry timer");
            s_retry_timer = nullptr;
            return;
        }
    }
    if (esp_timer_is_active(s_retry_timer)) {
        return;
    }
    const size_t index = std::min(s_backoff_index.load(), kBackoffSeconds.size() - 1);
    const int64_t delay_us =
        std::max(kBackoffSeconds[index] * kUsPerSecond, RemainingCrashHoldUs());
    const esp_err_t err =
        esp_timer_start_once(s_retry_timer, static_cast<uint64_t>(delay_us));
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "Failed to arm retry timer: %s", esp_err_to_name(err));
        return;
    }
    s_backoff_index.store(index + 1);  // wait longer next time
}

// Runs on its own dedicated one-shot task -- deliberately NOT on gemini_service's shared
// worker task (see gemini_service::RunOnWorker). RetryOne blocks waiting for each item's
// transcription to finish, but BeginTranscription's actual HTTP work is itself queued onto
// that shared worker; if this batch ran there too, RetryOne's wait would block the very
// task needed to run the work it's waiting on, and every item would time out.
void RunBatch()
{
    HandleQueueAllRequest();

    BatchCounts counts = {};
    if (CanRetryNow()) {
        vTaskDelay(pdMS_TO_TICKS(kNetworkSettleMs));
        if (WaitForGeminiReady()) {
            counts = ProcessQueue();
        } else {
            ESP_LOGI(kTag, "Gemini not ready; recordings stay queued");
        }
    }

    if (counts.succeeded > 0 ||
        recording_archive_service::GetSnapshot().pending_transcription_count == 0) {
        s_backoff_index.store(0);
    }

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.batch_in_flight = false;
        s_snapshot.last_batch_attempted = counts.attempted;
        s_snapshot.last_batch_succeeded = counts.succeeded;
        s_snapshot.last_batch_failed = counts.failed;
        s_snapshot.last_batch_deferred = counts.deferred;
        s_snapshot.last_batch_generation++;
        NotifyLocked();
    }

    ESP_LOGI(kTag, "Retry batch complete: attempted=%d succeeded=%d failed=%d deferred=%d",
             counts.attempted, counts.succeeded, counts.failed, counts.deferred);
    s_batch_in_flight.store(false, std::memory_order_release);

    // Checked only once the in-flight flag is down, so a request or a Wi-Fi/Gemini event that
    // arrived during the batch isn't lost.
    if (s_queue_all_requested.load()) {
        (void)StartBatch();
    } else if (CanRetryNow()) {
        ArmRetryTimer();
    }
}

void RetryTaskEntry(void*)
{
    RunBatch();
    followup_task_config::LogStackLowWater(&s_lowest_free_stack);
    vTaskDelete(nullptr);
}

bool StartBatch()
{
    bool expected = false;
    if (!s_batch_in_flight.compare_exchange_strong(expected, true)) {
        return false;  // a batch is already running
    }

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.batch_in_flight = true;
        NotifyLocked();
    }

    const BaseType_t created = xTaskCreatePinnedToCore(
        RetryTaskEntry, kRetryTaskName, kRetryTaskStackBytes, nullptr,
        followup_task_config::kPriorityTranscriptionRetry, nullptr, followup_task_config::kAppCore);
    if (created != pdPASS) {
        ESP_LOGW(kTag, "Retry batch task creation failed");
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_snapshot.batch_in_flight = false;
            NotifyLocked();
        }
        s_batch_in_flight.store(false, std::memory_order_release);
        ArmRetryTimer();
        return false;
    }
    return true;
}

}  // namespace

esp_err_t Init()
{
    if (s_initialized.exchange(true)) {
        return ESP_OK;
    }
    std::lock_guard<std::mutex> lock(s_mutex);
    s_snapshot.initialized = true;
    return ESP_OK;
}

void SetEventHandler(EventHandler handler, void* context)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    s_event_handler = handler;
    s_event_context = context;
}

Snapshot GetSnapshot()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_snapshot;
}

void SetNetworkConnected(bool connected)
{
    const bool was_connected = s_network_connected.exchange(connected, std::memory_order_relaxed);
    if (connected && !was_connected) {
        (void)RetryPending();
    }
}

bool RetryPending()
{
    if (Init() != ESP_OK || !CanRetryNow()) {
        return false;
    }
    s_backoff_index.store(0);
    if (RemainingCrashHoldUs() > 0) {
        ArmRetryTimer();
        return false;
    }
    return StartBatch();
}

void ScheduleRetry()
{
    if (Init() != ESP_OK || s_batch_in_flight.load(std::memory_order_acquire) || !CanRetryNow()) {
        return;
    }
    ArmRetryTimer();
}

bool QueueAllAudioOnly()
{
    if (Init() != ESP_OK) {
        return false;
    }
    s_backoff_index.store(0);
    s_queue_all_requested.store(true);
    // A running batch picks the request up on its next pass.
    return StartBatch() || s_batch_in_flight.load(std::memory_order_acquire);
}

}  // namespace transcription_retry_service
