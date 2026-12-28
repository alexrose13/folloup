#include "recording_service.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "followup_task_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "audio_codec.h"
#include "waveshare_board.h"
#include "storage_service.h"

namespace recording_service {
namespace {

constexpr const char* kTag = "RecordingService";
constexpr uint32_t kMaxRecordingMs = 10 * 60 * 1000;
constexpr size_t kCaptureChunkSamples = 480;
constexpr uint32_t kCaptureTaskStackWords = 4096;
// The writer also delivers the clip-ready event, whose handlers read the clip and drive UI.
constexpr uint32_t kWriterTaskStackWords = 8192;
constexpr size_t kWavHeaderBytes = 44;
constexpr const char* kTakeDirectory = "recordings";


// The ES8311 codec captures at a single duplex rate; recordings and the Gemini
// uplink are 16 kHz, so no resampling is needed.
constexpr uint32_t kSampleRateHz = 16000;

// Audio waiting to be written. SD cards can stall for a second or more while they erase, and
// capture must never wait for them, so this has to outlast the worst stall.
constexpr size_t kPendingCapacitySamples = kSampleRateHz * 8;
// Write about twice a second: rare enough to be cheap, often enough that losing power costs
// only the last moment of a take.
constexpr size_t kWriteBatchSamples = kSampleRateHz / 2;
constexpr size_t kReadBatchSamples = 16384;

// Owned by the board (waveshare_board::GetAudioCodec); the recording service only
// borrows it for input capture.
AudioCodec* s_codec = nullptr;

// Average-absolute level in percent, matching the previous mic service so the UI
// mic indicator behaves identically.
uint8_t CalculateInputLevelPercent(const int16_t* samples, size_t sample_count)
{
    if (samples == nullptr || sample_count == 0) {
        return 0;
    }
    uint64_t abs_sum = 0;
    for (size_t i = 0; i < sample_count; ++i) {
        const int32_t sample = samples[i];
        abs_sum += static_cast<uint32_t>(sample < 0 ? -sample : sample);
    }
    const uint32_t avg_abs = static_cast<uint32_t>(abs_sum / sample_count);
    return static_cast<uint8_t>(std::min<uint32_t>((avg_abs * 100U) / 32768U, 100U));
}

struct WavHeader {
    char riff[4];
    uint32_t chunk_size;
    char wave[4];
    char fmt[4];
    uint32_t subchunk1_size;
    uint16_t audio_format;
    uint16_t num_channels;
    uint32_t sample_rate;
    uint32_t byte_rate;
    uint16_t block_align;
    uint16_t bits_per_sample;
    char data[4];
    uint32_t data_size;
};

static_assert(sizeof(WavHeader) == 44, "WAV header must be 44 bytes");

static_assert(sizeof(WavHeader) == kWavHeaderBytes);

// Bounded FIFO between the capture task and the SD writer. Guarded by s_mutex.
class PcmFifo {
public:
    void Reset(size_t capacity_samples)
    {
        samples_.assign(capacity_samples, 0);
        Clear();
    }

    void Clear()
    {
        read_index_ = 0;
        size_ = 0;
    }

    size_t size() const { return size_; }

    // Returns how many samples fit; the rest are dropped.
    size_t Push(const int16_t* samples, size_t sample_count)
    {
        const size_t capacity = samples_.size();
        const size_t accepted = std::min(sample_count, capacity - size_);
        for (size_t done = 0; done < accepted;) {
            const size_t at = (read_index_ + size_) % capacity;
            const size_t run = std::min(accepted - done, capacity - at);
            std::copy_n(samples + done, run, samples_.data() + at);
            size_ += run;
            done += run;
        }
        return accepted;
    }

    size_t Pop(int16_t* out, size_t max_samples)
    {
        const size_t capacity = samples_.size();
        const size_t count = std::min(max_samples, size_);
        for (size_t done = 0; done < count;) {
            const size_t run = std::min(count - done, capacity - read_index_);
            std::copy_n(samples_.data() + read_index_, run, out + done);
            read_index_ = (read_index_ + run) % capacity;
            size_ -= run;
            done += run;
        }
        return count;
    }

private:
    PsramVector<int16_t> samples_;
    size_t read_index_ = 0;
    size_t size_ = 0;
};

// The writer task owns the take's file from Start() until it returns to kNone.
enum class TakeState : uint8_t {
    kNone = 0,
    kStreaming,
    kFinishing,
    kCanceling,
};

std::mutex s_mutex;
EventHandler s_event_handler = nullptr;
void* s_event_context = nullptr;
TaskHandle_t s_capture_task = nullptr;
// How long POWER must be held after arming before the mic shows its
// recording-preview state. Above the ~180ms tap / single-click ceiling
// (button_service kShortPressMs) so a tap never flashes the mic, and below the
// 300ms long-press (kLongPressMs) so the preview appears a little before
// recording actually engages.
constexpr int64_t kMicPreviewArmDelayUs = 220 * 1000;

bool s_initialized = false;
bool s_capture_armed = false;
bool s_recording = false;
// True once a hold has lasted past kMicPreviewArmDelayUs while armed (but before
// recording). Drives the mic indicator's "about to record" preview so it lights
// during the hold without flashing on quick taps.
bool s_capture_preview = false;
esp_timer_handle_t s_preview_timer = nullptr;
bool s_has_clip = false;
uint8_t s_input_level_percent = 0;
StopReason s_stop_reason = StopReason::kNone;
PcmFifo s_pending;
TakeState s_take_state = TakeState::kNone;
std::string s_take_path;
size_t s_captured_samples = 0;
size_t s_dropped_samples = 0;
TaskHandle_t s_writer_task = nullptr;
RecordedClipPtr s_last_clip;

size_t MaxRecordingSamples()
{
    return static_cast<size_t>(
        (static_cast<uint64_t>(kSampleRateHz) * kMaxRecordingMs) / 1000U);
}

State ResolveStateLocked()
{
    if (s_recording) {
        return State::kRecording;
    }
    if (s_capture_armed) {
        return State::kArmed;
    }
    if (s_has_clip) {
        return State::kClipReady;
    }
    return State::kIdle;
}

UiState BuildUiStateLocked()
{
    UiState state = {};
    state.initialized = s_initialized;
    state.armed = s_capture_armed;
    state.recording = s_recording;
    state.preview = s_capture_preview;
    state.has_clip = s_has_clip;
    state.saving = s_take_state == TakeState::kFinishing;
    state.recorded_samples = s_captured_samples;
    if (s_has_clip && s_last_clip) {
        state.recorded_samples = s_last_clip->sample_count();
    }
    state.duration_ms = static_cast<uint32_t>(
        (static_cast<uint64_t>(state.recorded_samples) * 1000U) /
        kSampleRateHz);
    state.max_recording_ms = kMaxRecordingMs;
    state.input_level_percent = s_input_level_percent;
    state.stop_reason = s_stop_reason;
    return state;
}

Event BuildEvent()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    Event event = {};
    event.state = ResolveStateLocked();
    event.ui_state = BuildUiStateLocked();
    return event;
}

WavHeader BuildWavHeader(uint32_t sample_rate_hz, size_t sample_count);

struct AppendContext {
    const char* path = nullptr;
    const int16_t* samples = nullptr;
    size_t sample_count = 0;
    size_t samples_before = 0;
};

// Writes one batch at an explicit offset (so a retry is harmless), then rewrites the header.
// The file is a complete, playable WAV after every batch, even if power is lost.
esp_err_t AppendToTake(const char* mount_point, void* context)
{
    const auto* append = static_cast<const AppendContext*>(context);
    if (append->samples_before == 0) {
        const std::string directory = std::string(mount_point) + "/" + kTakeDirectory;
        (void)mkdir(directory.c_str(), 0775);
    }

    FILE* file = std::fopen(append->path, append->samples_before == 0 ? "wb" : "r+b");
    if (file == nullptr) {
        ESP_LOGW(kTag, "Open take failed: %s errno=%d", append->path, errno);
        return ESP_FAIL;
    }

    const WavHeader header =
        BuildWavHeader(kSampleRateHz, append->samples_before + append->sample_count);
    const long data_offset =
        static_cast<long>(kWavHeaderBytes + append->samples_before * sizeof(int16_t));
    bool ok = true;
    if (append->samples_before == 0) {
        ok = std::fwrite(&header, sizeof(header), 1, file) == 1;
    } else {
        ok = std::fseek(file, data_offset, SEEK_SET) == 0;
    }
    ok = ok && std::fwrite(append->samples, sizeof(int16_t), append->sample_count, file) ==
                   append->sample_count;
    if (ok && append->samples_before != 0) {
        ok = std::fseek(file, 0, SEEK_SET) == 0 &&
             std::fwrite(&header, sizeof(header), 1, file) == 1;
    }
    // fclose flushes, so its result is part of whether the write worked.
    const bool closed = std::fclose(file) == 0;
    if (!ok || !closed) {
        ESP_LOGW(kTag, "Write take failed: %s errno=%d", append->path, errno);
        return ESP_FAIL;
    }
    return ESP_OK;
}

struct ReadContext {
    const char* path = nullptr;
    int16_t* samples = nullptr;
    size_t sample_count = 0;
    size_t first_sample = 0;
};

esp_err_t ReadFromClip(const char*, void* context)
{
    const auto* read = static_cast<const ReadContext*>(context);
    FILE* file = std::fopen(read->path, "rb");
    if (file == nullptr) {
        ESP_LOGW(kTag, "Open clip failed: %s errno=%d", read->path, errno);
        return ESP_FAIL;
    }
    const long offset =
        static_cast<long>(kWavHeaderBytes + read->first_sample * sizeof(int16_t));
    const bool ok = std::fseek(file, offset, SEEK_SET) == 0 &&
                    std::fread(read->samples, sizeof(int16_t), read->sample_count, file) ==
                        read->sample_count;
    std::fclose(file);
    return ok ? ESP_OK : ESP_FAIL;
}

esp_err_t UnlinkFile(const char*, void* context)
{
    const char* path = static_cast<const char*>(context);
    errno = 0;
    return unlink(path) == 0 || errno == ENOENT ? ESP_OK : ESP_FAIL;
}

void DeleteTakeFile(const std::string& path)
{
    const esp_err_t err =
        storage_service::RunStreamIo(UnlinkFile, const_cast<char*>(path.c_str()));
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "Delete take failed: %s (%s)", path.c_str(), esp_err_to_name(err));
    }
}

void WakeWriter()
{
    if (s_writer_task != nullptr) {
        xTaskNotifyGive(s_writer_task);
    }
}

void Notify()
{
    EventHandler handler = nullptr;
    void* context = nullptr;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        handler = s_event_handler;
        context = s_event_context;
    }

    if (handler != nullptr) {
        handler(BuildEvent(), context);
    }
}

void StopPreviewTimer()
{
    if (s_preview_timer != nullptr) {
        esp_timer_stop(s_preview_timer);
    }
}

// Fires kMicPreviewArmDelayUs after arming. If POWER is still held (armed, not
// yet recording), light the mic preview so it appears during the hold, a little
// before the long-press starts recording. A quick tap disarms before this fires,
// so the timer is stopped and the mic never flashes.
void ArmPreviewTimerCallback(void*)
{
    bool notify = false;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_capture_armed && !s_recording && !s_capture_preview) {
            s_capture_preview = true;
            notify = true;
        }
    }
    if (notify) {
        Notify();
    }
}

WavHeader BuildWavHeader(uint32_t sample_rate_hz, size_t sample_count)
{
    const uint32_t data_size = static_cast<uint32_t>(sample_count * sizeof(int16_t));
    WavHeader header = {};
    std::memcpy(header.riff, "RIFF", sizeof(header.riff));
    header.chunk_size = static_cast<uint32_t>(36U + data_size);
    std::memcpy(header.wave, "WAVE", sizeof(header.wave));
    std::memcpy(header.fmt, "fmt ", sizeof(header.fmt));
    header.subchunk1_size = 16;
    header.audio_format = 1;
    header.num_channels = 1;
    header.sample_rate = sample_rate_hz;
    header.byte_rate = sample_rate_hz * sizeof(int16_t);
    header.block_align = sizeof(int16_t);
    header.bits_per_sample = 16;
    std::memcpy(header.data, "data", sizeof(header.data));
    header.data_size = data_size;
    return header;
}

void CaptureTask(void*)
{
    std::vector<int16_t> samples(kCaptureChunkSamples, 0);

    while (true) {
        bool should_capture = false;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            should_capture = s_initialized && (s_capture_armed || s_recording);
        }

        if (!should_capture || s_codec == nullptr) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        // The codec read blocks until the chunk is filled (~30 ms at 16 kHz) and
        // returns 0 when input is disabled or on error.
        const int samples_read = s_codec->ReadInputSamples(samples);
        if (samples_read <= 0) {
            continue;
        }
        const size_t read_count = static_cast<size_t>(samples_read);

        bool reached_max = false;
        bool wake_writer = false;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_input_level_percent = CalculateInputLevelPercent(samples.data(), read_count);

            if (s_recording) {
                const size_t wanted =
                    std::min(read_count, MaxRecordingSamples() - s_captured_samples);
                const size_t accepted = s_pending.Push(samples.data(), wanted);
                s_captured_samples += accepted;
                s_dropped_samples += wanted - accepted;
                wake_writer = s_pending.size() >= kWriteBatchSamples;
                if (s_captured_samples >= MaxRecordingSamples()) {
                    s_recording = false;
                    s_capture_armed = false;
                    s_stop_reason = StopReason::kMaxDuration;
                    s_take_state = TakeState::kFinishing;
                    reached_max = true;
                }
            }
        }

        if (reached_max) {
            s_codec->EnableInput(false);
        }
        if (wake_writer || reached_max) {
            WakeWriter();
        }
    }
}

// Moves pending audio to SD, and closes out the take when it ends. Returns when there is
// nothing to do until the next wake.
void ServiceTake(PsramVector<int16_t>& batch, size_t* written_samples)
{
    while (true) {
        TakeState state = TakeState::kNone;
        std::string path;
        size_t count = 0;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            state = s_take_state;
            path = s_take_path;
            if (state == TakeState::kNone ||
                (state == TakeState::kStreaming && s_pending.size() < kWriteBatchSamples)) {
                return;
            }
            if (state != TakeState::kCanceling) {
                count = s_pending.Pop(batch.data(), batch.size());
            }
        }

        if (state == TakeState::kCanceling) {
            DeleteTakeFile(path);
            *written_samples = 0;
            std::lock_guard<std::mutex> lock(s_mutex);
            s_pending.Clear();
            s_take_state = TakeState::kNone;
            return;
        }

        if (count > 0) {
            AppendContext append = {
                .path = path.c_str(),
                .samples = batch.data(),
                .sample_count = count,
                .samples_before = *written_samples,
            };
            const esp_err_t err = storage_service::RunStreamIo(AppendToTake, &append);
            if (err == ESP_OK) {
                *written_samples += count;
                continue;
            }

            // Whatever reached the card stays there; it is a valid WAV up to this point.
            ESP_LOGE(kTag, "SD write failed after %u samples: %s",
                     static_cast<unsigned>(*written_samples), esp_err_to_name(err));
            *written_samples = 0;
            {
                std::lock_guard<std::mutex> lock(s_mutex);
                s_recording = false;
                s_capture_armed = false;
                s_stop_reason = StopReason::kError;
                s_pending.Clear();
                s_take_state = TakeState::kNone;
            }
            s_codec->EnableInput(false);
            Notify();
            return;
        }

        // Finishing, and everything captured is on the card.
        RecordedClipPtr clip;
        if (*written_samples > 0) {
            clip = std::make_shared<RecordedClip>(kSampleRateHz, *written_samples, path,
                                                  RecordedClip::FileOwnership::kTemporary);
        }
        *written_samples = 0;
        size_t dropped = 0;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            // Canceled while the last batch was being written: loop round to delete the file.
            // The clip must not also delete it, but doing so twice is harmless.
            if (s_take_state == TakeState::kCanceling) {
                continue;
            }
            dropped = s_dropped_samples;
            s_last_clip = clip;
            s_has_clip = clip != nullptr;
            s_take_state = TakeState::kNone;
        }
        if (dropped > 0) {
            ESP_LOGW(kTag, "SD card could not keep up: %u samples lost",
                     static_cast<unsigned>(dropped));
        }
        ESP_LOGI(kTag, "Take on SD: path=%s duration_ms=%u", path.c_str(),
                 clip ? static_cast<unsigned>(clip->duration_ms()) : 0U);
        Notify();
        return;
    }
}

void WriterTask(void*)
{
    PsramVector<int16_t> batch(kWriteBatchSamples, 0);
    size_t written_samples = 0;
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        ServiceTake(batch, &written_samples);
    }
}

}  // namespace

RecordedClip::RecordedClip(uint32_t sample_rate_hz, size_t sample_count, std::string path,
                           FileOwnership ownership)
    : sample_rate_hz_(sample_rate_hz),
      sample_count_(sample_count),
      path_(std::move(path)),
      ownership_(ownership)
{
}

RecordedClip::~RecordedClip()
{
    if (ownership_ == FileOwnership::kTemporary) {
        DeleteTakeFile(path_);
    }
}

void RecordedClip::MarkPersistent(std::string path)
{
    path_ = std::move(path);
    ownership_ = FileOwnership::kPersistent;
}

uint32_t RecordedClip::duration_ms() const
{
    if (sample_rate_hz_ == 0) {
        return 0;
    }
    return static_cast<uint32_t>((static_cast<uint64_t>(sample_count_) * 1000U) /
                                 sample_rate_hz_);
}

bool RecordedClip::ForEachChunk(
    const std::function<bool(const int16_t*, size_t)>& visitor) const
{
    if (!visitor) {
        return false;
    }
    // The card is only locked during each read, not while the visitor runs, so uploading a long
    // clip does not keep the rest of the app off the card.
    PsramVector<int16_t> batch(std::min(sample_count_, kReadBatchSamples), 0);
    for (size_t done = 0; done < sample_count_;) {
        const size_t count = std::min(sample_count_ - done, batch.size());
        ReadContext read = {
            .path = path_.c_str(),
            .samples = batch.data(),
            .sample_count = count,
            .first_sample = done,
        };
        if (storage_service::RunStreamIo(ReadFromClip, &read) != ESP_OK) {
            ESP_LOGW(kTag, "Read clip failed: %s at sample %u", path_.c_str(),
                     static_cast<unsigned>(done));
            return false;
        }
        if (!visitor(batch.data(), count)) {
            return false;
        }
        done += count;
    }
    return true;
}

esp_err_t Init()
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_initialized) {
            return ESP_OK;
        }
    }

    s_codec = waveshare_board::GetAudioCodec();
    if (s_codec == nullptr) {
        ESP_LOGE(kTag, "Audio codec unavailable; recording disabled");
        return ESP_ERR_NOT_FOUND;
    }
    s_codec->EnableInput(false);

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_pending.Reset(kPendingCapacitySamples);
        s_take_state = TakeState::kNone;
        s_last_clip.reset();
        s_has_clip = false;
        s_capture_armed = false;
        s_recording = false;
        s_stop_reason = StopReason::kNone;
        s_capture_preview = false;
        s_initialized = true;
    }

    if (s_preview_timer == nullptr) {
        const esp_timer_create_args_t timer_args = {
            .callback = &ArmPreviewTimerCallback,
            .arg = nullptr,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "mic_preview",
            .skip_unhandled_events = true,
        };
        const esp_err_t timer_err = esp_timer_create(&timer_args, &s_preview_timer);
        if (timer_err != ESP_OK) {
            s_preview_timer = nullptr;
            ESP_LOGW(kTag, "Mic preview timer create failed: %s", esp_err_to_name(timer_err));
        }
    }

    if (s_writer_task == nullptr) {
        const BaseType_t created = xTaskCreatePinnedToCore(
            WriterTask, "record_writer", kWriterTaskStackWords, nullptr,
            followup_task_config::kPriorityRecordWriter, &s_writer_task,
            followup_task_config::kAppCore);
        if (created != pdPASS) {
            s_writer_task = nullptr;
            std::lock_guard<std::mutex> lock(s_mutex);
            s_initialized = false;
            return ESP_ERR_NO_MEM;
        }
    }

    if (s_capture_task == nullptr) {
        const BaseType_t created = xTaskCreatePinnedToCore(
            CaptureTask,
            "record_capture",
            kCaptureTaskStackWords,
            nullptr,
            followup_task_config::kPriorityRecordCapture,
            &s_capture_task,
            followup_task_config::kAppCore);
        if (created != pdPASS) {
            s_capture_task = nullptr;
            std::lock_guard<std::mutex> lock(s_mutex);
            s_initialized = false;
            return ESP_ERR_NO_MEM;
        }
    }

    ESP_LOGI(kTag,
             "Recording service initialized: sample_rate=%lu max=%lums",
             static_cast<unsigned long>(kSampleRateHz),
             static_cast<unsigned long>(kMaxRecordingMs));
    Notify();
    return ESP_OK;
}

bool IsInitialized()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_initialized;
}

void SetEventHandler(EventHandler handler, void* context)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    s_event_handler = handler;
    s_event_context = context;
}

UiState GetUiState()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return BuildUiStateLocked();
}

esp_err_t Arm()
{
    esp_err_t err = Init();
    if (err != ESP_OK) {
        return err;
    }

    // Released outside the lock: dropping an unsaved clip deletes its file.
    RecordedClipPtr previous_clip;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_take_state != TakeState::kNone) {
            return ESP_ERR_INVALID_STATE;
        }
        previous_clip = std::move(s_last_clip);
        s_last_clip = nullptr;
        s_has_clip = false;
        s_capture_armed = true;
        s_recording = false;
        s_capture_preview = false;
        s_stop_reason = StopReason::kNone;
        s_input_level_percent = 0;
        s_captured_samples = 0;
    }
    s_codec->EnableInput(true);

    // Arm the mic-preview lead: if POWER is still held past the tap window, the
    // mic lights before recording engages (see kMicPreviewArmDelayUs).
    if (s_preview_timer != nullptr) {
        esp_timer_stop(s_preview_timer);
        (void)esp_timer_start_once(s_preview_timer, kMicPreviewArmDelayUs);
    }

    ESP_LOGI(kTag, "Recording armed");
    Notify();
    return ESP_OK;
}

esp_err_t Start()
{
    if (!storage_service::IsMounted()) {
        return ESP_ERR_NOT_FOUND;
    }

    char name[40] = {};
    std::snprintf(name, sizeof(name), "/take_%08lx.wav",
                  static_cast<unsigned long>(esp_random()));
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_initialized || !s_capture_armed || s_recording ||
            s_take_state != TakeState::kNone) {
            return ESP_ERR_INVALID_STATE;
        }

        s_take_path = std::string(storage_service::MountPoint()) + "/" + kTakeDirectory + name;
        s_pending.Clear();
        s_captured_samples = 0;
        s_dropped_samples = 0;
        s_take_state = TakeState::kStreaming;
        s_recording = true;
        s_capture_preview = false;
        s_stop_reason = StopReason::kNone;
    }

    StopPreviewTimer();
    ESP_LOGI(kTag, "Recording started");
    Notify();
    return ESP_OK;
}

esp_err_t Finish()
{
    bool had_recording = false;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_initialized || (!s_capture_armed && !s_recording)) {
            return ESP_ERR_INVALID_STATE;
        }

        had_recording = s_recording;
        s_recording = false;
        s_capture_armed = false;
        s_capture_preview = false;
        s_stop_reason = StopReason::kFinished;
        if (had_recording) {
            s_take_state = TakeState::kFinishing;
        }
    }

    StopPreviewTimer();
    if (s_codec != nullptr) {
        s_codec->EnableInput(false);
    }
    ESP_LOGI(kTag, "Recording finished: had_recording=%d", had_recording ? 1 : 0);
    Notify();
    // Woken only after the event above, so listeners see "saving" before "clip ready".
    if (had_recording) {
        WakeWriter();
    }
    return ESP_OK;
}

esp_err_t Cancel()
{
    RecordedClipPtr previous_clip;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_initialized) {
            return ESP_ERR_INVALID_STATE;
        }
        s_capture_armed = false;
        s_recording = false;
        s_capture_preview = false;
        s_stop_reason = StopReason::kCanceled;
        if (s_take_state != TakeState::kNone) {
            s_take_state = TakeState::kCanceling;
        }
        previous_clip = std::move(s_last_clip);
        s_last_clip = nullptr;
        s_has_clip = false;
        s_captured_samples = 0;
    }

    WakeWriter();
    StopPreviewTimer();
    if (s_codec != nullptr) {
        s_codec->EnableInput(false);
    }
    ESP_LOGI(kTag, "Recording canceled");
    Notify();
    return ESP_OK;
}

void DiscardClip()
{
    RecordedClipPtr previous_clip;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        previous_clip = std::move(s_last_clip);
        s_last_clip = nullptr;
        s_has_clip = false;
        s_capture_preview = false;
        s_captured_samples = 0;
        if (!s_capture_armed && !s_recording) {
            s_stop_reason = StopReason::kNone;
        }
    }
    previous_clip.reset();
    StopPreviewTimer();
    Notify();
}

RecordedClipPtr GetRecordedClip()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_last_clip;
}

void LogDebugStatus()
{
    const UiState state = GetUiState();
    ESP_LOGI(kTag,
             "status: initialized=%d armed=%d recording=%d has_clip=%d saving=%d exporting=%d samples=%u duration_ms=%lu level=%u stop_reason=%u",
             state.initialized ? 1 : 0,
             state.armed ? 1 : 0,
             state.recording ? 1 : 0,
             state.has_clip ? 1 : 0,
             state.saving ? 1 : 0,
             state.exporting ? 1 : 0,
             static_cast<unsigned>(state.recorded_samples),
             static_cast<unsigned long>(state.duration_ms),
             static_cast<unsigned>(state.input_level_percent),
             static_cast<unsigned>(state.stop_reason));
}

}  // namespace recording_service
