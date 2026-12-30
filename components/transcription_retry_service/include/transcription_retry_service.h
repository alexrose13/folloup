#ifndef TRANSCRIPTION_RETRY_SERVICE_H_
#define TRANSCRIPTION_RETRY_SERVICE_H_

#include <cstdint>

#include "esp_err.h"

namespace transcription_retry_service {

// Snapshot of the last (or currently running) retry batch. A "batch" works through every archived
// recording flagged pending_transcription, one at a time.
struct Snapshot {
    bool initialized = false;
    bool batch_in_flight = false;
    int last_batch_attempted = 0;
    int last_batch_succeeded = 0;
    // Given up on: only a manual Transcribe will try these again.
    int last_batch_failed = 0;
    // Hit a temporary error; still pending, and retried later.
    int last_batch_deferred = 0;
    // Bumped once per completed batch so subscribers can edge-detect "a batch just finished"
    // instead of re-firing on every unrelated snapshot read.
    uint32_t last_batch_generation = 0;

    // Outcome of the last QueueAllAudioOnly() request.
    bool last_queue_ok = false;
    int last_queue_count = 0;
    // Whether the queued recordings can be sent right away.
    bool last_queue_online = false;
    uint32_t last_queue_generation = 0;
};

struct Event {
    Snapshot snapshot = {};
};

using EventHandler = void (*)(const Event& event, void* context);

esp_err_t Init();
void SetEventHandler(EventHandler handler, void* context);
Snapshot GetSnapshot();

// gemini_service's `ready` flag stays true across a Wi-Fi drop, so connectivity is tracked here
// separately. A connect starts a batch; a disconnect stops one between recordings.
void SetNetworkConnected(bool connected);

// Starts a background batch now. No-op (returns false) if one is running, nothing is pending, or
// Wi-Fi or the API key is missing. For the first minutes after a crash it only schedules the batch.
bool RetryPending();

// Makes sure a retry is due soon if anything is pending. Unlike RetryPending this leaves a delay,
// so a recording that has just failed is not resent straight away.
void ScheduleRetry();

// Flags every audio-only recording that still has its audio for transcription, then starts a
// batch. Works offline: the recordings stay queued. The result is reported through the event
// handler (last_queue_*).
bool QueueAllAudioOnly();

}  // namespace transcription_retry_service

#endif  // TRANSCRIPTION_RETRY_SERVICE_H_
