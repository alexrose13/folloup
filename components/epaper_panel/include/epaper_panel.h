#ifndef EPAPER_PANEL_H_
#define EPAPER_PANEL_H_

#include <atomic>
#include <cstdint>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"

#ifndef GPIO_NUM_NC
#define GPIO_NUM_NC ((gpio_num_t)-1)
#endif

struct EpaperPanelMetrics {
    int64_t panel_busy_us = 0;
    int64_t spi_transfer_us = 0;
    int64_t reset_sequence_us = 0;
    int64_t trigger_us = 0;
    int64_t init_ready_us = 0;
};

enum class EpaperPanelState : uint8_t {
    kUninitialized,
    kActive,
    kDeepSleep,
};

struct EpaperPanelConfig {
    spi_host_device_t spi_host = SPI2_HOST;
    gpio_num_t cs = GPIO_NUM_NC;
    gpio_num_t dc = GPIO_NUM_NC;
    gpio_num_t rst = GPIO_NUM_NC;
    gpio_num_t busy = GPIO_NUM_NC;
    gpio_num_t mosi = GPIO_NUM_NC;
    gpio_num_t miso = GPIO_NUM_NC;
    gpio_num_t sck = GPIO_NUM_NC;
    bool external_spi_bus = false;
    int buffer_len = 0;
    uint32_t busy_timeout_ms = 10000;
    uint16_t reset_low_ms = 2;
    uint16_t reset_high_ms = 50;
    uint8_t busy_level = 1;
};

// How far ghosting may build up before the panel cleans itself. Counts are partial updates of
// any kind, so moving a selection uses the budget just as a screen change does.
struct EpaperCleanPolicy {
    // Soft budget: once this many partials have run, the next RefreshTransition() cleans, so the
    // flash lands on a screen change rather than mid-navigation or while the user is reading.
    // 0 cleans on every transition.
    int partials_before_clean = 8;
    // Hard backstop, enforced inline by RefreshPartialFullScreen(): bounds ghosting under
    // continuous input on a single screen.
    int max_partials = 20;
    // The single-flash clean is gentler than the mode-1 waveform, so the latter still has to
    // run now and then. The panel never runs it by itself, because it flashes for seconds:
    // past this count FullCleanDue() is true, and the caller picks a moment nobody is watching.
    int quick_cleans_before_full = 10;
};

inline constexpr EpaperCleanPolicy kEpaperDefaultCleanPolicy = {};

// A waveform for partial updates, sent to the controller's volatile waveform register instead of
// using the one stored in the panel. It holds switching patterns and timing only: the drive
// voltages stay the panel's own.
struct EpaperPartialWaveform {
    uint8_t table[105];
};

// Runs the partial update's 17 frames at a higher frame rate. Fixed timing: unlike the panel's
// built-in waveform it does not adapt to temperature.
extern const EpaperPartialWaveform kEpaperQuickPartialWaveform;

class EpaperPanel {
public:
    EpaperPanel(int width, int height, const EpaperPanelConfig& config);
    ~EpaperPanel();

    EpaperPanel(const EpaperPanel&) = delete;
    EpaperPanel& operator=(const EpaperPanel&) = delete;

    esp_err_t Initialize();
    esp_err_t RefreshFull();
    esp_err_t RefreshFullBase();
    // Full-screen redraw on the panel's fast OTP waveform: quicker than
    // RefreshFullBase, but clears accumulated ghosting less thoroughly.
    esp_err_t RefreshFastBase();
    // Redraw for a screen change. Normally one flash-free partial update; once the
    // ghosting budget is spent it becomes RefreshQuickClean.
    esp_err_t RefreshTransition();
    // Restore contrast with a single flash: drive the glass to the inverse of the new
    // frame, then to the new frame, both with the partial waveform.
    esp_err_t RefreshQuickClean();
    // One flash-free update that moves only the changed pixels. Drives nothing, and leaves the
    // metrics at zero, when the frame already matches the glass.
    esp_err_t RefreshPartialFullScreen();
    esp_err_t Sleep();
    void Clear(bool white = true);
    // `policy` must outlive the panel. Safe to call from any task, also during a refresh; it
    // applies from the next one.
    void SetCleanPolicy(const EpaperCleanPolicy& policy)
    {
        clean_policy_.store(&policy, std::memory_order_relaxed);
    }
    // Waveform for single partial updates; nullptr (the default) uses the panel's own. Cleans
    // and full refreshes always use the panel's own, and so does the first partial after a
    // panel reset. Same lifetime and threading rules as SetCleanPolicy.
    void SetPartialWaveform(const EpaperPartialWaveform* waveform)
    {
        partial_waveform_.store(waveform, std::memory_order_relaxed);
    }
    void ResetMetrics();

    uint8_t* framebuffer() { return framebuffer_; }
    const EpaperPanelMetrics& metrics() const { return metrics_; }
    EpaperPanelState state() const { return state_; }
    bool base_image_initialized() const { return base_image_initialized_; }
    bool wake_refresh_pending() const { return wake_refresh_pending_; }
    int partial_refresh_count() const { return partial_refresh_count_; }
    bool RequiresBaseRefresh() const;
    bool CanPartialRefresh(int max_partial_refreshes) const;
    // True once the consecutive-partial-refresh soft budget is reached and the panel's
    // contrast has started to fade. RefreshTransition() acts on it.
    bool NeedsGhostingFlush() const;
    // True if anything has been drawn with the partial waveform since the last full one.
    bool HasUpdatesSinceFull() const;
    // True once the clean policy's quick_cleans_before_full is reached.
    bool FullCleanDue() const;

private:
    esp_err_t InitSpiPort();
    esp_err_t InitGpio();
    esp_err_t HardwareReset();
    esp_err_t ReadBusy();
    esp_err_t TransmitBytes(const uint8_t* data, int len, bool invert = false);
    esp_err_t SendCommand(uint8_t command);
    esp_err_t SendData(uint8_t data);
    esp_err_t SendCommandWithData(uint8_t command, const uint8_t* data, int len);
    esp_err_t WriteBytes(const uint8_t* data, int len, bool invert = false);
    esp_err_t SetWindow(uint16_t x_start, uint16_t y_start, uint16_t x_end, uint16_t y_end);
    esp_err_t SetCursor(uint16_t x_start, uint16_t y_start);
    esp_err_t RefreshFullBaseInternal(bool fast);
    esp_err_t InitFull(bool fast);
    esp_err_t InitPartial();
    esp_err_t DisplayFullBase();
    esp_err_t ResumeFromSleep();
    // One partial drive from previous_image to current_image. A null waveform means the
    // panel's built-in one.
    esp_err_t DrivePartial(const uint8_t* previous_image, bool invert_previous,
                           const uint8_t* current_image, bool invert_current,
                           const EpaperPartialWaveform* waveform);
    esp_err_t SelectPartialWaveform(const EpaperPartialWaveform* waveform);
    esp_err_t TurnOnDisplay();
    esp_err_t TurnOnDisplayFast();
    esp_err_t TurnOnDisplayPart(bool custom_waveform);
    void CopyFramebufferToPrevious();
    void SetCs(int level);
    void SetDc(int level);
    void SetRst(int level);

    const int width_;
    const int height_;
    const EpaperPanelConfig config_;
    spi_device_handle_t spi_ = nullptr;
    bool spi_bus_initialized_here_ = false;
    uint8_t* framebuffer_ = nullptr;
    uint8_t* previous_framebuffer_ = nullptr;
    uint8_t* spi_tx_buffer_ = nullptr;
    int spi_tx_buffer_len_ = 0;
    EpaperPanelState state_ = EpaperPanelState::kUninitialized;
    bool base_image_initialized_ = false;
    bool wake_refresh_pending_ = false;
    int partial_refresh_count_ = 0;
    int quick_clean_count_ = 0;
    std::atomic<const EpaperCleanPolicy*> clean_policy_{&kEpaperDefaultCleanPolicy};
    std::atomic<const EpaperPartialWaveform*> partial_waveform_{nullptr};
    // The custom waveform now in the controller, or nullptr. A reset clears it.
    const EpaperPartialWaveform* loaded_waveform_ = nullptr;
    // A built-in partial has run since the last reset. It leaves the panel's own partial drive
    // voltages in the controller, which a custom waveform then relies on.
    bool built_in_partial_ran_ = false;
    // previous_framebuffer_ matches what the glass shows. Survives panel deep sleep (the
    // image and PSRAM both persist), which is what lets a wake skip the full waveform.
    bool glass_image_known_ = false;
    EpaperPanelMetrics metrics_ = {};
};

#endif  // EPAPER_PANEL_H_
