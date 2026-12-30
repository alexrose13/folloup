#ifndef TRANSCRIPTION_SERVICE_H_
#define TRANSCRIPTION_SERVICE_H_

#include <cstdint>
#include <functional>
#include <string>

#include "esp_err.h"
#include "recording_service.h"

namespace transcription_service {

struct Snapshot {
    bool initialized = false;
    bool provider_ready = false;
    bool request_in_flight = false;
    int last_http_status = 0;
    std::string last_status_message = {};
    std::string last_error_code = {};
    std::string last_error_message = {};
    // The last failure looked temporary (network, rate limit, server error), so the same clip may
    // well go through later.
    bool last_error_retryable = false;
    std::string last_transcript = {};
};

struct Event {
    Snapshot snapshot = {};
};

// Outcome of one request, handed to that request's own completion handler. Use this rather than the
// snapshot when more than one caller can be transcribing: the snapshot only holds the latest one.
struct Result {
    bool success = false;
    std::string transcript = {};
    std::string error_message = {};
    bool retryable = false;
};

using CompletionHandler = std::function<void(const Result& result)>;
using EventHandler = void (*)(const Event& event, void* context);

esp_err_t Init();
void SetEventHandler(EventHandler handler, void* context);
Snapshot GetSnapshot();
// Returns false, without calling on_complete, if the request can't start. on_complete runs on
// gemini_service's worker task and must not block.
bool BeginTranscription(recording_service::RecordedClipPtr clip,
                        CompletionHandler on_complete = {});

}  // namespace transcription_service

#endif  // TRANSCRIPTION_SERVICE_H_
