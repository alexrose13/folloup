#ifndef RECORDING_SERVICE_H_
#define RECORDING_SERVICE_H_

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "esp_err.h"
#include "esp_heap_caps.h"

namespace recording_service {

enum class State : uint8_t {
    kIdle = 0,
    kArmed,
    kRecording,
    kClipReady,
};

enum class StopReason : uint8_t {
    kNone = 0,
    kFinished,
    kCanceled,
    kMaxDuration,
    kError,
};

struct UiState {
    bool initialized = false;
    bool armed = false;
    bool recording = false;
    // Held-past-tap preview: armed long enough that recording is imminent. Drives
    // the mic indicator so it lights a little before recording engages, without
    // flashing on quick taps.
    bool preview = false;
    bool has_clip = false;
    bool saving = false;
    bool exporting = false;
    size_t recorded_samples = 0;
    uint32_t duration_ms = 0;
    uint32_t max_recording_ms = 0;
    uint8_t input_level_percent = 0;
    StopReason stop_reason = StopReason::kNone;
};

struct Event {
    State state = State::kIdle;
    UiState ui_state = {};
};

template <typename T>
class PsramAllocator {
public:
    using value_type = T;

    PsramAllocator() noexcept = default;

    template <typename U>
    PsramAllocator(const PsramAllocator<U>&) noexcept
    {
    }

    [[nodiscard]] T* allocate(std::size_t count)
    {
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
            std::abort();
        }

        void* memory = heap_caps_malloc(count * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (memory == nullptr) {
            memory = heap_caps_malloc(count * sizeof(T), MALLOC_CAP_8BIT);
        }
        if (memory == nullptr) {
            std::abort();
        }
        return static_cast<T*>(memory);
    }

    void deallocate(T* pointer, std::size_t) noexcept
    {
        heap_caps_free(pointer);
    }

    template <typename U>
    bool operator==(const PsramAllocator<U>&) const noexcept
    {
        return true;
    }

    template <typename U>
    bool operator!=(const PsramAllocator<U>&) const noexcept
    {
        return false;
    }
};

template <typename T>
using PsramVector = std::vector<T, PsramAllocator<T>>;

// A mono PCM16 WAV on the SD card. Samples are read from the card on demand and never held in
// RAM as a whole, so a clip's length is not bounded by PSRAM.
class RecordedClip {
public:
    enum class FileOwnership : uint8_t {
        // An unsaved take: the file is deleted when the last reference goes away.
        kTemporary = 0,
        // An archived recording: the file outlives the clip.
        kPersistent,
    };

    RecordedClip(uint32_t sample_rate_hz, size_t sample_count, std::string path,
                 FileOwnership ownership);
    ~RecordedClip();

    RecordedClip(const RecordedClip&) = delete;
    RecordedClip& operator=(const RecordedClip&) = delete;

    uint32_t sample_rate_hz() const { return sample_rate_hz_; }
    size_t sample_count() const { return sample_count_; }
    size_t pcm16_byte_count() const { return sample_count_ * sizeof(int16_t); }
    size_t wav_byte_count() const { return pcm16_byte_count() + 44; }
    bool empty() const { return sample_count_ == 0; }
    uint32_t duration_ms() const;
    const std::string& path() const { return path_; }

    // Records that the file now lives at `path` and must be kept.
    void MarkPersistent(std::string path);

    // Reads the clip from SD in order. The visitor returns false to stop early. Returns true
    // only if every sample was delivered.
    bool ForEachChunk(const std::function<bool(const int16_t*, size_t)>& visitor) const;

private:
    uint32_t sample_rate_hz_ = 0;
    size_t sample_count_ = 0;
    std::string path_;
    FileOwnership ownership_ = FileOwnership::kTemporary;
};

using RecordedClipPtr = std::shared_ptr<RecordedClip>;
using EventHandler = void (*)(const Event& event, void* context);

esp_err_t Init();
bool IsInitialized();
void SetEventHandler(EventHandler handler, void* context);
UiState GetUiState();

esp_err_t Arm();
// Starts streaming to a temporary WAV on SD. Returns ESP_ERR_NOT_FOUND when no card is mounted.
esp_err_t Start();
// Stops capture. The last audio is flushed on the writer task, so the clip is announced by a
// kClipReady event shortly after this returns (UiState::saving is true until then). If the card
// failed, the event is kIdle with StopReason::kError instead.
esp_err_t Finish();
esp_err_t Cancel();
void DiscardClip();
RecordedClipPtr GetRecordedClip();

void LogDebugStatus();

}  // namespace recording_service

#endif  // RECORDING_SERVICE_H_
