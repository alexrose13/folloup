#include "recording_session_service.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <string>

#include "esp_log.h"
#include "gemini_service.h"
#include "storage_service.h"
#include "system_sound_service.h"
#include "topic_service.h"

namespace recording_session_service {
namespace {

constexpr const char* kTag = "RecordingSession";
constexpr const char* kIdleStatus = "Hold POWER to record";
constexpr const char* kArmedStatus = "Keep holding to record";
constexpr const char* kRecordingStatus = "Recording";
constexpr const char* kStartCueStatus = "Starting recording";
constexpr const char* kStopCueStatus = "Finishing recording";
constexpr const char* kChooseTagStatus = "Choose recording type";
constexpr const char* kSavingStatus = "Saving recording";
constexpr const char* kTranscribingStatus = "Transcribing recording";
constexpr const char* kSavedWithoutTranscriptStatus =
    "Recording saved without transcription";
constexpr const char* kDiscardedStatus = "Recording discarded";
constexpr const char* kAddingTopicStatus = "Adding topic";
constexpr uint32_t kMinTranscriptionDurationMs = 500;
constexpr uint32_t kFallbackAudioSampleRateHz = 24000;
constexpr size_t kSignalWindowSamples = 240;
constexpr int32_t kSpeechPeakThreshold = 700;
constexpr size_t kMinSpeechWindows = 3;

constexpr std::array<TagOption, 5> kTagOptions = {{
    {.tag = recording_archive_service::RecordingTag::kNote, .label_text = "Note"},
    {.tag = recording_archive_service::RecordingTag::kTask, .label_text = "Task"},
    {.tag = recording_archive_service::RecordingTag::kIdea, .label_text = "Idea"},
    {.label_text = "Topic", .is_topic = true},
    {.label_text = "Discard", .is_discard = true},
}};

struct GuardrailResult {
    bool accepted = false;
    const char* error_code = "";
    const char* status_message = "";
};

std::mutex s_mutex;
EventHandler s_event_handler = nullptr;
void* s_event_context = nullptr;
bool s_initialized = false;
Snapshot s_snapshot = {};
std::string s_pending_recording_id = {};

// Cue tokens make a late callback harmless: every cue we queue bumps the token, so a
// result that arrives after the session has moved on (cancel, failure, a new recording)
// no longer matches and is dropped instead of driving a stale transition.
uint32_t s_cue_token = 0;
// Live Wi-Fi connectivity, pushed in from app_shell (mirrors gemini_service/timezone_service's
// SetNetworkState/SetNetworkConnected hooks). gemini_service's `ready` flag alone reflects
// "configured and has authenticated at some point" -- it does not reset on a later
// disconnect -- so it has to be combined with this to actually mean "reachable right now".
std::atomic<bool> s_network_connected{false};
// Set when BOOT is released before the start cue finishes; consumed by HandleStartCueResult.
bool s_finish_pending_after_start_cue = false;

uint32_t ResolveClipDurationMs(const recording_service::RecordedClip& clip, uint32_t duration_ms)
{
    if (duration_ms > 0) {
        return duration_ms;
    }
    return clip.sample_rate_hz() > 0
               ? clip.duration_ms()
               : static_cast<uint32_t>((clip.sample_count() * 1000ULL) /
                                       kFallbackAudioSampleRateHz);
}

GuardrailResult ValidateClip(const recording_service::RecordedClip& clip, uint32_t duration_ms)
{
    if (clip.empty()) {
        return {
            .accepted = false,
            .error_code = "empty_audio",
            .status_message = "Recording too short",
        };
    }

    const uint32_t resolved_duration_ms = ResolveClipDurationMs(clip, duration_ms);
    if (resolved_duration_ms < kMinTranscriptionDurationMs) {
        return {
            .accepted = false,
            .error_code = "recording_too_short",
            .status_message = "Recording too short",
        };
    }

    size_t speech_windows = 0;
    size_t window_fill = 0;
    int32_t window_peak = 0;
    auto finish_window = [&]() -> bool {
        if (window_fill == 0) {
            return false;
        }
        if (window_peak >= kSpeechPeakThreshold) {
            ++speech_windows;
            if (speech_windows >= kMinSpeechWindows) {
                return true;
            }
        }
        window_fill = 0;
        window_peak = 0;
        return false;
    };

    bool accepted = false;
    const bool read_all = clip.ForEachChunk([&](const int16_t* chunk_data, size_t chunk_size) {
        for (size_t index = 0; index < chunk_size; ++index) {
            int32_t amplitude = chunk_data[index];
            if (amplitude < 0) {
                amplitude = -amplitude;
            }
            window_peak = std::max(window_peak, amplitude);
            ++window_fill;
            if (window_fill >= kSignalWindowSamples && finish_window()) {
                accepted = true;
                return false;
            }
        }
        return true;
    });
    if (!accepted && !read_all) {
        return {
            .accepted = false,
            .error_code = "clip_read_failed",
            .status_message = "Couldn't read SD card",
        };
    }
    if (!accepted && finish_window()) {
        accepted = true;
    }

    if (accepted) {
        return {
            .accepted = true,
            .error_code = "",
            .status_message = "",
        };
    }

    return {
        .accepted = false,
        .error_code = "recording_too_quiet",
        .status_message = "No speech detected",
    };
}

BlockedReason EvaluateBlockedReason(const Context& context)
{
    if (context.lock_screen_active) {
        return BlockedReason::kLockScreenActive;
    }
    if (context.overlay_visible) {
        return BlockedReason::kOverlayVisible;
    }
    if (storage_service::IsWriteBusy()) {
        return BlockedReason::kStorageBusy;
    }
    if (!recording_service::IsInitialized()) {
        return BlockedReason::kRecorderUnavailable;
    }
    // Only a transcription this session is tracking blocks a new take. A background retry doesn't:
    // the queue can take minutes, and a take that finds the slot busy is queued behind it.
    if (transcription_service::GetSnapshot().request_in_flight) {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_snapshot.phase == Phase::kTranscribing) {
            return BlockedReason::kTranscriptionInFlight;
        }
    }
    return BlockedReason::kNone;
}

const char* BlockedReasonStatusMessage(BlockedReason reason)
{
    switch (reason) {
        case BlockedReason::kLockScreenActive:
            return "Unlock to record";
        case BlockedReason::kOverlayVisible:
            return "Close the current dialog";
        case BlockedReason::kStorageBusy:
            return "Wait for SD activity to finish";
        case BlockedReason::kRecorderUnavailable:
            return "Recorder unavailable";
        case BlockedReason::kTranscriptionInFlight:
            return "Wait for transcription to finish";
        case BlockedReason::kNone:
        default:
            return "";
    }
}

void ResetToIdleLocked()
{
    s_snapshot.allowed = true;
    s_snapshot.blocked_reason = BlockedReason::kNone;
    s_snapshot.phase = Phase::kIdle;
    s_snapshot.has_clip = false;
    s_snapshot.clip_saved = false;
    s_snapshot.transcript_saved = false;
    s_snapshot.last_topic_action = TopicActionState::kNone;
    s_snapshot.request_in_flight = false;
    s_snapshot.recorded_samples = 0;
    s_snapshot.duration_ms = 0;
    s_snapshot.input_level_percent = 0;
    s_snapshot.stop_reason = recording_service::StopReason::kNone;
    s_snapshot.last_saved_recording_id.clear();
    s_snapshot.last_saved_recording_path.clear();
    s_snapshot.last_saved_transcript_path.clear();
    s_snapshot.last_transcript.clear();
    s_snapshot.last_error_code.clear();
    s_snapshot.last_error_message.clear();
    s_snapshot.last_status_message = kIdleStatus;
    s_pending_recording_id.clear();
    // Invalidate any cue callback still in flight, so a late result cannot resurrect a
    // session that was just cancelled.
    ++s_cue_token;
    s_finish_pending_after_start_cue = false;
}

void SyncRecordingStateLocked(const recording_service::UiState& state)
{
    s_snapshot.initialized = state.initialized;
    s_snapshot.recorded_samples = state.recorded_samples;
    s_snapshot.duration_ms = state.duration_ms;
    s_snapshot.max_recording_ms = state.max_recording_ms;
    s_snapshot.input_level_percent = state.input_level_percent;
    s_snapshot.stop_reason = state.stop_reason;
    s_snapshot.has_clip = state.has_clip;
}

void NotifyLocked()
{
    EventHandler handler = s_event_handler;
    void* context = s_event_context;
    if (handler == nullptr) {
        return;
    }

    const Event event = {
        .snapshot = s_snapshot,
    };
    handler(event, context);
}

// Every route out of the stop cue lands here, whether it played or not. The take is on the card
// but not yet in the archive, so the tag menu's Discard option is what throws away a bad one.
void AdvanceToTagSelection(const char* reason)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_snapshot.phase != Phase::kStopCue) {
        return;
    }
    ESP_LOGI(kTag, "Advancing to tag selection (%s)", reason);
    s_snapshot.phase = Phase::kAwaitingTagSelection;
    s_snapshot.last_status_message = kChooseTagStatus;
    s_snapshot.last_error_code.clear();
    s_snapshot.last_error_message.clear();
    NotifyLocked();
}

void HandleStopCueResult(uint32_t token, SoundCuePlaybackResult result)
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (token != s_cue_token || s_snapshot.phase != Phase::kStopCue) {
            return;
        }
    }
    AdvanceToTagSelection(result == SoundCuePlaybackResult::kCompleted
                              ? "stop cue finished"
                              : "stop cue did not complete");
}

void HandleStartCueResult(uint32_t token, SoundCuePlaybackResult)
{
    bool finish_now = false;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        // The cue is cosmetic: capture is already running underneath it, so even a failed
        // cue just moves the UI on rather than aborting the take.
        if (token != s_cue_token || s_snapshot.phase != Phase::kStartCue) {
            return;
        }
        finish_now = s_finish_pending_after_start_cue;
        s_finish_pending_after_start_cue = false;
        if (finish_now) {
            s_snapshot.phase = Phase::kSaving;
            s_snapshot.last_status_message = "Preparing recording";
        } else {
            s_snapshot.phase = Phase::kRecording;
            s_snapshot.last_status_message = kRecordingStatus;
        }
        NotifyLocked();
    }

    if (finish_now) {
        (void)recording_service::Finish();
    }
}

void MarkBlockedLocked(BlockedReason reason)
{
    s_snapshot.allowed = false;
    s_snapshot.blocked_reason = reason;
    s_snapshot.last_status_message = BlockedReasonStatusMessage(reason);
    s_snapshot.last_error_code.clear();
    s_snapshot.last_error_message.clear();
}

std::string TrimWhitespace(const std::string& text)
{
    const size_t start = text.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) {
        return {};
    }
    const size_t end = text.find_last_not_of(" \t\r\n");
    return text.substr(start, end - start + 1);
}

// Distills a spoken transcript ("this one's for the kitchen renovation project") into a short
// topic name via a second, cheap Gemini call -- falls back to the raw transcript if that call
// fails, since a slightly verbose name beats an empty one.
std::string ExtractTopicName(const std::string& transcript)
{
    const std::string prompt =
        "Extract a short topic or project name from this spoken phrase, using as few words as "
        "possible -- if the phrase is already just one or two words, use exactly those words "
        "and do not add any others. Never invent or infer additional words that weren't said. "
        "At most 4 words, title case, no punctuation. Respond with only the name, nothing "
        "else.\n\n" +
        transcript;
    const gemini_service::TextResult result = gemini_service::GenerateText(prompt);
    if (result.success && !result.text.empty()) {
        return TrimWhitespace(result.text);
    }
    return TrimWhitespace(transcript);
}

// Runs on gemini_service's shared worker task, queued by SubmitTagSelection's is_topic branch.
void ProcessTopicFromRecording(recording_service::RecordedClipPtr clip)
{
    std::string name;
    if (clip && !clip->empty()) {
        const gemini_service::TranscriptionResult transcription =
            gemini_service::Transcribe(*clip);
        if (transcription.success && !transcription.transcript.empty()) {
            name = ExtractTopicName(transcription.transcript);
        }
    }
    clip.reset();

    const std::string created_id = name.empty() ? std::string() : topic_service::Create(name);

    std::lock_guard<std::mutex> lock(s_mutex);
    if (!created_id.empty()) {
        s_snapshot.last_topic_action = TopicActionState::kSucceeded;
        s_snapshot.last_status_message = "Added as topic: " + name;
    } else {
        s_snapshot.last_topic_action = TopicActionState::kFailed;
        s_snapshot.last_status_message = "Couldn't catch a topic name";
    }
    NotifyLocked();
}

}  // namespace

esp_err_t Init()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_initialized) {
        return ESP_OK;
    }

    s_initialized = true;
    s_snapshot.initialized = recording_service::IsInitialized();
    s_snapshot.max_recording_ms = recording_service::GetUiState().max_recording_ms;
    ResetToIdleLocked();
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
    s_network_connected.store(connected, std::memory_order_relaxed);
}

const std::array<TagOption, 5>& TagOptions()
{
    return kTagOptions;
}

ArchivedTranscriptionStart BeginArchivedTranscription(const std::string& recording_id)
{
    if (Init() != ESP_OK || recording_id.empty()) {
        return ArchivedTranscriptionStart::kFailed;
    }

    const auto queue = [&recording_id]() {
        return recording_archive_service::QueueTranscription(recording_id)
                   ? ArchivedTranscriptionStart::kQueued
                   : ArchivedTranscriptionStart::kFailed;
    };

    // A recording or another re-transcribe is already running, or this could only fail right now.
    // Don't touch the phase: it may belong to the take that is being transcribed.
    if (transcription_service::GetSnapshot().request_in_flight ||
        (gemini_service::HasApiKey() &&
         (!s_network_connected.load(std::memory_order_relaxed) ||
          !gemini_service::GetSnapshot().runtime.ready))) {
        return queue();
    }

    // Reuse the recording->transcription pipeline for an already-archived clip: load its WAV
    // back into memory, hand it to the same transcription service, and let the existing
    // HandleTranscriptionEvent path save the transcript and drive the toasts.
    recording_service::RecordedClipPtr clip = recording_archive_service::LoadClip(recording_id);
    if (!clip || clip->empty()) {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.phase = Phase::kFailed;
        s_snapshot.request_in_flight = false;
        s_snapshot.last_status_message = "Couldn't load recording audio";
        s_snapshot.last_error_code = "clip_load_failed";
        s_snapshot.last_error_message = "Failed to read WAV from SD";
        NotifyLocked();
        return ArchivedTranscriptionStart::kFailed;
    }

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.clip_saved = true;  // the recording already lives on SD
        s_snapshot.transcript_saved = false;
        s_snapshot.last_topic_action = TopicActionState::kNone;
        s_snapshot.last_saved_recording_id.clear();  // not a new take
        s_pending_recording_id = recording_id;
    }

    (void)recording_archive_service::MarkTranscriptionStarted(
        recording_id, recording_archive_service::AttemptOrigin::kUser);
    if (transcription_service::BeginTranscription(clip)) {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.phase = Phase::kTranscribing;
        s_snapshot.request_in_flight = true;
        s_snapshot.last_status_message = kTranscribingStatus;
        s_snapshot.last_error_code.clear();
        s_snapshot.last_error_message.clear();
        NotifyLocked();
        return ArchivedTranscriptionStart::kStarted;
    }

    const transcription_service::Snapshot ts = transcription_service::GetSnapshot();
    if (ts.request_in_flight) {
        return queue();  // something else took the slot in the meantime
    }
    // Couldn't start (e.g. no API key): surface the reason.
    (void)recording_archive_service::MarkTranscriptionNotRun(recording_id);
    std::lock_guard<std::mutex> lock(s_mutex);
    s_snapshot.phase = Phase::kFailed;
    s_snapshot.request_in_flight = false;
    s_snapshot.last_status_message =
        ts.last_error_message.empty() ? "Transcription unavailable" : ts.last_error_message;
    s_snapshot.last_error_code = ts.last_error_code;
    s_snapshot.last_error_message = ts.last_error_message;
    s_pending_recording_id.clear();
    NotifyLocked();
    return ArchivedTranscriptionStart::kFailed;
}

bool HandlePowerPressDown(const Context& context)
{
    if (Init() != ESP_OK) {
        return false;
    }

    // Evaluated before taking s_mutex; see HandleRecordingEvent on lock order.
    const BlockedReason blocked_reason = EvaluateBlockedReason(context);
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        // No new take while the previous one is still being cued, written out, or resolved.
        if (s_snapshot.phase == Phase::kStartCue || s_snapshot.phase == Phase::kStopCue ||
            s_snapshot.phase == Phase::kSaving ||
            s_snapshot.phase == Phase::kAwaitingTagSelection ||
            s_snapshot.phase == Phase::kTranscribing) {
            return false;
        }

        if (blocked_reason != BlockedReason::kNone) {
            MarkBlockedLocked(blocked_reason);
            NotifyLocked();
            return false;
        }
    }

    const esp_err_t err = recording_service::Arm();
    std::lock_guard<std::mutex> lock(s_mutex);
    if (err != ESP_OK) {
        s_snapshot.phase = Phase::kFailed;
        s_snapshot.allowed = false;
        s_snapshot.blocked_reason = BlockedReason::kRecorderUnavailable;
        s_snapshot.last_status_message = "Recorder unavailable";
        s_snapshot.last_error_code = "record_arm_failed";
        s_snapshot.last_error_message = esp_err_to_name(err);
        NotifyLocked();
        return false;
    }

    ResetToIdleLocked();
    s_snapshot.phase = Phase::kArmed;
    s_snapshot.allowed = true;
    s_snapshot.last_status_message = kArmedStatus;
    NotifyLocked();
    return true;
}

bool HandlePowerLongPressStart(const Context& context)
{
    if (Init() != ESP_OK) {
        return false;
    }

    const BlockedReason blocked_reason = EvaluateBlockedReason(context);
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (blocked_reason != BlockedReason::kNone) {
            MarkBlockedLocked(blocked_reason);
            NotifyLocked();
            return false;
        }
        if (s_snapshot.phase != Phase::kArmed) {
            return false;
        }
    }

    // Capture starts before the cue, not after it: waiting for the cue to finish would
    // swallow the first word. The cue overlaps the opening moments of the take.
    const esp_err_t err = recording_service::Start();
    if (err != ESP_OK) {
        (void)recording_service::Cancel();  // disarm the microphone
    }
    uint32_t cue_token = 0;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (err != ESP_OK) {
            s_snapshot.phase = Phase::kFailed;
            s_snapshot.last_status_message =
                err == ESP_ERR_NOT_FOUND ? "Insert an SD card to record"
                                         : "Recording failed to start";
            s_snapshot.last_error_code = "record_start_failed";
            s_snapshot.last_error_message = esp_err_to_name(err);
            NotifyLocked();
            return false;
        }

        cue_token = ++s_cue_token;
        s_snapshot.phase = Phase::kStartCue;
        s_snapshot.last_status_message = kStartCueStatus;
        s_snapshot.last_error_code.clear();
        s_snapshot.last_error_message.clear();
        NotifyLocked();
    }

    SystemSoundService::GetInstance().PlayCue(
        SoundCue::kSpeaking, [cue_token](SoundCuePlaybackResult result) {
            HandleStartCueResult(cue_token, result);
        });
    return true;
}

bool HandlePowerPressUp(const Context&)
{
    if (Init() != ESP_OK) {
        return false;
    }

    bool cancel = false;
    {
        // One lock for the check and the change: the start cue can end at any moment, and a release
        // that falls between the two would be lost and leave the take running.
        std::lock_guard<std::mutex> lock(s_mutex);
        switch (s_snapshot.phase) {
            case Phase::kArmed:
                cancel = true;
                break;
            case Phase::kStartCue:
                // Capture is already running, but the cue owns the transition out of kStartCue.
                // Defer the finish rather than dropping it, otherwise a hold barely longer than
                // the cue would record forever.
                s_finish_pending_after_start_cue = true;
                return true;
            case Phase::kRecording:
                s_snapshot.phase = Phase::kSaving;
                s_snapshot.last_status_message = "Preparing recording";
                NotifyLocked();
                break;
            default:
                return false;
        }
    }

    // Outside the lock: recording_service reports back through HandleRecordingEvent, which takes it.
    if (cancel) {
        (void)recording_service::Cancel();
        std::lock_guard<std::mutex> lock(s_mutex);
        ResetToIdleLocked();
        NotifyLocked();
        return true;
    }
    (void)recording_service::Finish();
    return true;
}

bool IsAwaitingTagSelection()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_snapshot.phase == Phase::kAwaitingTagSelection;
}

bool SaveWaitingTakeAsNote()
{
    if (!IsAwaitingTagSelection()) {
        return false;
    }
    for (size_t index = 0; index < kTagOptions.size(); ++index) {
        const TagOption& option = kTagOptions[index];
        if (!option.is_discard && !option.is_topic &&
            option.tag == recording_archive_service::RecordingTag::kNote) {
            return SubmitTagSelection(static_cast<int>(index));
        }
    }
    return false;
}

bool SubmitTagSelection(int selected_index)
{
    if (Init() != ESP_OK) {
        return false;
    }

    if (selected_index < 0 || selected_index >= static_cast<int>(kTagOptions.size())) {
        return false;
    }

    ESP_LOGI(kTag,
             "Recording tag selection submitted: index=%d label=%.*s",
             selected_index,
             static_cast<int>(kTagOptions[static_cast<size_t>(selected_index)].label_text.size()),
             kTagOptions[static_cast<size_t>(selected_index)].label_text.data());

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_snapshot.phase != Phase::kAwaitingTagSelection) {
            return false;
        }
    }

    if (kTagOptions[static_cast<size_t>(selected_index)].is_discard) {
        recording_service::DiscardClip();
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.phase = Phase::kComplete;
        s_snapshot.has_clip = false;
        s_snapshot.clip_saved = false;
        s_snapshot.transcript_saved = false;
        s_snapshot.last_status_message = kDiscardedStatus;
        s_snapshot.last_error_code.clear();
        s_snapshot.last_error_message.clear();
        NotifyLocked();
        return true;
    }

    if (kTagOptions[static_cast<size_t>(selected_index)].is_topic) {
        // Never archived -- transcribed from the temporary take and distilled into a
        // topic name on gemini_service's worker task (Transcribe/GenerateText are blocking HTTP
        // calls and must not run on the caller's task). The clip is handed to the worker job and
        // released by recording_service immediately after (the file is deleted once the job drops
        // the last reference), same as the normal transcribe path
        // does right after transcription_service::BeginTranscription accepts a clip.
        recording_service::RecordedClipPtr clip = recording_service::GetRecordedClip();
        recording_service::DiscardClip();
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_snapshot.phase = Phase::kComplete;
            s_snapshot.has_clip = false;
            s_snapshot.clip_saved = false;
            s_snapshot.transcript_saved = false;
            s_snapshot.last_topic_action = TopicActionState::kInProgress;
            s_snapshot.last_status_message = kAddingTopicStatus;
            s_snapshot.last_error_code.clear();
            s_snapshot.last_error_message.clear();
            NotifyLocked();
        }
        gemini_service::RunOnWorker(
            [clip]() mutable { ProcessTopicFromRecording(std::move(clip)); });
        return true;
    }

    recording_service::RecordedClipPtr clip = recording_service::GetRecordedClip();
    if (!clip || clip->empty()) {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.phase = Phase::kFailed;
        s_snapshot.last_status_message = "Save failed";
        s_snapshot.last_error_code = "recording_missing";
        s_snapshot.last_error_message = "Recording clip was not available";
        NotifyLocked();
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.phase = Phase::kSaving;
        s_snapshot.last_status_message = kSavingStatus;
        s_snapshot.last_error_code.clear();
        s_snapshot.last_error_message.clear();
        NotifyLocked();
    }

    recording_archive_service::SaveOptions options = {};
    options.tag = kTagOptions[static_cast<size_t>(selected_index)].tag;
    const bool gemini_ready = s_network_connected.load(std::memory_order_relaxed) &&
                              gemini_service::GetSnapshot().runtime.ready;
    options.pending_transcription = !gemini_ready;
    options.transcription_started = gemini_ready;
    ESP_LOGI(kTag,
             "Starting archive save: tag=%s samples=%u duration_ms=%lu",
             recording_archive_service::TagName(options.tag),
             static_cast<unsigned>(clip->sample_count()),
             static_cast<unsigned long>(clip->duration_ms()));
    const recording_archive_service::SaveResult save_result =
        recording_archive_service::SaveClip(*clip, options);
    ESP_LOGI(kTag,
             "Archive save result: success=%d clip_saved=%d metadata_saved=%d id=%s wav=%s metadata=%s error=%s",
             save_result.success ? 1 : 0,
             save_result.clip_saved ? 1 : 0,
             save_result.metadata_saved ? 1 : 0,
             save_result.recording_id.empty() ? "<none>" : save_result.recording_id.c_str(),
             save_result.recording_path.empty() ? "<none>" : save_result.recording_path.c_str(),
             save_result.metadata_path.empty() ? "<none>" : save_result.metadata_path.c_str(),
             save_result.error_code.empty() ? "<none>" : save_result.error_code.c_str());

    const bool should_transcribe = save_result.clip_saved && gemini_ready;
    ESP_LOGI(kTag,
             "Transcription decision: clip_saved=%d gemini_ready=%d should_transcribe=%d",
             save_result.clip_saved ? 1 : 0,
             gemini_ready ? 1 : 0,
             should_transcribe ? 1 : 0);

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.clip_saved = save_result.clip_saved;
        s_snapshot.transcript_saved = false;
        s_snapshot.last_saved_recording_id = save_result.recording_id;
        s_snapshot.last_saved_recording_path = save_result.recording_path;
        s_snapshot.last_saved_transcript_path = save_result.transcript_path;
        s_pending_recording_id = save_result.recording_id;
    }

    if (!save_result.clip_saved) {
        // Don't let the clip take its audio with it: the WAV stays where it was recorded, so it
        // can still be copied off the card.
        clip->MarkPersistent(clip->path());
    }

    if (should_transcribe && transcription_service::BeginTranscription(clip)) {
        recording_service::DiscardClip();
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.phase = Phase::kTranscribing;
        s_snapshot.request_in_flight = true;
        s_snapshot.last_status_message = kTranscribingStatus;
        s_snapshot.last_error_code.clear();
        s_snapshot.last_error_message.clear();
        NotifyLocked();
        return true;
    }

    if (should_transcribe) {
        ESP_LOGW(kTag,
                 "Transcription did not start after save: id=%s",
                 save_result.recording_id.empty() ? "<none>" : save_result.recording_id.c_str());
        // Usually the slot is taken by a background retry. Queue it so it isn't left audio-only.
        (void)recording_archive_service::QueueTranscription(save_result.recording_id);
    }

    recording_service::DiscardClip();
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.request_in_flight = false;
        s_snapshot.phase = save_result.clip_saved ? Phase::kComplete : Phase::kFailed;
        s_snapshot.last_status_message = save_result.clip_saved
                                             ? kSavedWithoutTranscriptStatus
                                             : (save_result.status_message.empty()
                                                    ? "Save failed"
                                                    : save_result.status_message);
        s_snapshot.last_error_code = save_result.error_code;
        s_snapshot.last_error_message = save_result.error_message;
        if (save_result.clip_saved && !save_result.error_code.empty()) {
            // Keep the saved result but surface the archive warning.
            s_snapshot.last_error_message = save_result.error_message;
        } else if (save_result.clip_saved) {
            s_snapshot.last_error_code.clear();
            s_snapshot.last_error_message.clear();
        }
        NotifyLocked();
    }
    return save_result.clip_saved;
}

void HandleRecordingEvent(const recording_service::Event& event)
{
    if (Init() != ESP_OK) {
        return;
    }

    recording_service::RecordedClipPtr clip = nullptr;
    bool should_show_tag_selection = false;
    GuardrailResult guardrail = {};
    bool discard_invalid_clip = false;
    bool queue_stop_cue = false;
    uint32_t cue_token = 0;
    // Read before taking s_mutex: transcription_service calls into this service with its own
    // lock held, so taking the two in the other order could deadlock.
    const bool transcription_in_flight = transcription_service::GetSnapshot().request_in_flight;

    if (event.state == recording_service::State::kClipReady && event.ui_state.has_clip) {
        clip = recording_service::GetRecordedClip();
        if (clip) {
            guardrail = ValidateClip(*clip, event.ui_state.duration_ms);
            should_show_tag_selection = guardrail.accepted;
        }
    }

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        SyncRecordingStateLocked(event.ui_state);
        s_snapshot.request_in_flight = transcription_in_flight;

        if (event.state == recording_service::State::kArmed && s_snapshot.phase == Phase::kIdle) {
            s_snapshot.phase = Phase::kArmed;
            s_snapshot.last_status_message = kArmedStatus;
        } else if (event.state == recording_service::State::kRecording) {
            // Leave kStartCue alone -- HandleStartCueResult owns that transition, and
            // overwriting it here would drop the cue phase the moment capture engages.
            if (s_snapshot.phase != Phase::kStartCue) {
                s_snapshot.phase = Phase::kRecording;
                s_snapshot.last_status_message = kRecordingStatus;
            }
        } else if (event.state == recording_service::State::kClipReady) {
            if (should_show_tag_selection) {
                // Stop cue first, then the tag menu. HandleStopCueResult
                // drives the rest; queue_stop_cue defers the PlayCue call until the lock
                // is released so the callback cannot deadlock on a fast cue.
                cue_token = ++s_cue_token;
                queue_stop_cue = true;
                s_snapshot.phase = Phase::kStopCue;
                s_snapshot.last_status_message = kStopCueStatus;
                s_snapshot.last_error_code.clear();
                s_snapshot.last_error_message.clear();
            } else {
                discard_invalid_clip = true;
                s_snapshot.phase = Phase::kFailed;
                s_snapshot.has_clip = false;
                s_snapshot.last_status_message = guardrail.status_message;
                s_snapshot.last_error_code = guardrail.error_code;
                s_snapshot.last_error_message = guardrail.status_message;
            }
        } else if (event.state == recording_service::State::kIdle && !event.ui_state.saving &&
                   (s_snapshot.phase == Phase::kStartCue ||
                    s_snapshot.phase == Phase::kRecording ||
                    s_snapshot.phase == Phase::kSaving) &&
                   (event.ui_state.stop_reason == recording_service::StopReason::kError ||
                    event.ui_state.stop_reason == recording_service::StopReason::kFinished)) {
            // The take ended without a clip: the card failed, or nothing was captured.
            const bool card_failed =
                event.ui_state.stop_reason == recording_service::StopReason::kError;
            s_snapshot.phase = Phase::kFailed;
            s_snapshot.last_status_message =
                card_failed ? "SD card error, recording stopped" : "Recording too short";
            s_snapshot.last_error_code = card_failed ? "record_write_failed" : "empty_audio";
            s_snapshot.last_error_message = s_snapshot.last_status_message;
        }

        NotifyLocked();
    }
    if (discard_invalid_clip) {
        if (guardrail.error_code == std::string_view("clip_read_failed")) {
            clip->MarkPersistent(clip->path());  // unreadable now is not the same as worthless
        }
        recording_service::DiscardClip();
    }
    if (queue_stop_cue) {
        SystemSoundService::GetInstance().PlayCue(
            SoundCue::kInterrupt, [cue_token](SoundCuePlaybackResult result) {
                HandleStopCueResult(cue_token, result);
            });
    }
}

void HandleTranscriptionEvent(const transcription_service::Event& event)
{
    if (Init() != ESP_OK) {
        return;
    }

    bool should_attach_transcript = false;
    std::string pending_recording_id;
    std::string transcript_text;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.request_in_flight = event.snapshot.request_in_flight;
        if (s_snapshot.phase == Phase::kTranscribing && !event.snapshot.request_in_flight &&
            !event.snapshot.last_transcript.empty() && !s_pending_recording_id.empty()) {
            should_attach_transcript = true;
            pending_recording_id = s_pending_recording_id;
            transcript_text = event.snapshot.last_transcript;
        }
    }

    if (should_attach_transcript) {
        ESP_LOGI(kTag,
                 "Attaching transcript to saved recording: id=%s chars=%u",
                 pending_recording_id.c_str(),
                 static_cast<unsigned>(transcript_text.size()));
        const recording_archive_service::SaveResult save_result =
            recording_archive_service::SaveTranscript(pending_recording_id, transcript_text);
        ESP_LOGI(kTag,
                 "Transcript save result: success=%d transcript_saved=%d metadata_saved=%d transcript=%s metadata=%s error=%s",
                 save_result.success ? 1 : 0,
                 save_result.transcript_saved ? 1 : 0,
                 save_result.metadata_saved ? 1 : 0,
                 save_result.transcript_path.empty() ? "<none>" : save_result.transcript_path.c_str(),
                 save_result.metadata_path.empty() ? "<none>" : save_result.metadata_path.c_str(),
                 save_result.error_code.empty() ? "<none>" : save_result.error_code.c_str());
        if (!save_result.transcript_saved) {
            // A transcript came back from Gemini but saving it failed (e.g. SD write) --
            // persist that as the recording's failure reason. SD I/O, so done here, outside
            // any lock.
            (void)recording_archive_service::SaveTranscriptionFailure(
                pending_recording_id, save_result.error_message, true,
                recording_archive_service::AttemptOrigin::kUser);
        }
        std::lock_guard<std::mutex> lock(s_mutex);
        s_snapshot.transcript_saved = save_result.transcript_saved;
        s_snapshot.last_saved_transcript_path = save_result.transcript_path;
        s_snapshot.last_transcript = transcript_text;
        s_snapshot.phase = Phase::kComplete;
        s_snapshot.request_in_flight = false;
        s_snapshot.last_status_message = save_result.transcript_saved
                                             ? "Transcript saved to SD"
                                             : kSavedWithoutTranscriptStatus;
        if (save_result.transcript_saved) {
            s_snapshot.last_error_code = save_result.error_code;
            s_snapshot.last_error_message = save_result.error_message;
        } else {
            s_snapshot.last_error_code = event.snapshot.last_error_code;
            s_snapshot.last_error_message = event.snapshot.last_error_message;
        }
        s_pending_recording_id.clear();
        NotifyLocked();
        return;
    }

    std::string failed_recording_id;
    std::string failure_message;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_snapshot.phase != Phase::kTranscribing || event.snapshot.request_in_flight) {
            NotifyLocked();
            return;
        }
        failed_recording_id = s_pending_recording_id;
        failure_message = event.snapshot.last_error_message.empty()
                              ? "Transcription failed"
                              : event.snapshot.last_error_message;
        s_pending_recording_id.clear();
    }

    // The recording was already saved to SD with no transcript -- persist why, so it's visible
    // later instead of only in a transient toast. SD I/O, so done here, outside the lock, and
    // before the phase change so the toast can say whether it will be retried.
    recording_archive_service::FailureResult failure = {};
    if (!failed_recording_id.empty()) {
        failure = recording_archive_service::SaveTranscriptionFailure(
            failed_recording_id, failure_message, event.snapshot.last_error_retryable,
            recording_archive_service::AttemptOrigin::kUser);
    }

    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_snapshot.phase != Phase::kTranscribing) {
        return;  // a new take has started since
    }
    s_snapshot.phase = s_snapshot.clip_saved ? Phase::kComplete : Phase::kFailed;
    s_snapshot.last_status_message =
        s_snapshot.clip_saved ? kSavedWithoutTranscriptStatus : "Transcription failed";
    s_snapshot.last_error_code = event.snapshot.last_error_code;
    s_snapshot.last_error_message = event.snapshot.last_error_message;
    s_snapshot.will_retry_transcription = failure.still_pending;
    NotifyLocked();
}

const char* PhaseName(Phase phase)
{
    switch (phase) {
        case Phase::kArmed:
            return "armed";
        case Phase::kStartCue:
            return "start_cue";
        case Phase::kRecording:
            return "recording";
        case Phase::kStopCue:
            return "stop_cue";
        case Phase::kAwaitingTagSelection:
            return "awaiting_tag_selection";
        case Phase::kSaving:
            return "saving";
        case Phase::kTranscribing:
            return "transcribing";
        case Phase::kComplete:
            return "complete";
        case Phase::kFailed:
            return "failed";
        case Phase::kIdle:
        default:
            return "idle";
    }
}

}  // namespace recording_session_service
