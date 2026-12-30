#ifndef CLIP_TRANSCRIPTION_RUNTIME_H_
#define CLIP_TRANSCRIPTION_RUNTIME_H_

#include <string>

namespace clip_transcription_runtime {

// Transcribes an archived recording without blocking the caller. Reloading the WAV and starting
// the pipeline is far too stack-heavy for the input path that every caller here runs on, so it
// happens on a short-lived worker. The usual transcription toasts fire, and the transcript is
// saved to SD; app_shell re-syncs the page on screen when that happens.
//
// Returns false if the id is empty, another request is still starting, or the worker could not be
// started.
bool TranscribeAsync(const std::string& recording_id);

}  // namespace clip_transcription_runtime

#endif  // CLIP_TRANSCRIPTION_RUNTIME_H_
