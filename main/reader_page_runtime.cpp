#include "reader_page_runtime.h"

#include <algorithm>
#include <atomic>
#include <iterator>
#include <utility>

#include "device_sleep_runtime.h"
#include "display_service.h"
#include "epaper_ui/reader_page.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "input_callback_dispatcher.h"
#include "overlay_runtime.h"
#include "ui_refresh_runtime.h"
#include "waveshare_board_config.h"

namespace reader_page_runtime {
namespace {

constexpr const char* kTag = "ReaderPage";

// How soon after a page is on the panel, or the rocker is let go, a held rocker notices.
constexpr uint64_t kHoldPollUs = 20 * 1000;

constexpr const char* kTextSizeLabels[] = {"Small", "Medium", "Large", "Extra large"};
static_assert(std::size(kTextSizeLabels) == book_service::kTextSizeCount);

// The menu copies every label several times on its way to the screen, so a book with hundreds of
// chapters is shown a stretch at a time.
constexpr int kChaptersPerMenu = 40;

enum class Menu { kNone, kMain, kChapters, kTextSize };
enum class MainMenuItem { kChapters, kTextSize, kBack };

std::atomic<bool> s_opening{false};
std::atomic<bool> s_recording{false};
std::atomic<bool> s_pending_back{false};

// Menus are opened and answered on the input task; closing one can come from elsewhere.
std::atomic<Menu> s_menu{Menu::kNone};
bool s_menu_has_chapters = false;
int s_first_chapter = 0;

esp_timer_handle_t s_hold_timer = nullptr;
std::atomic<bool> s_holding{false};
std::atomic<button_service::ButtonId> s_held_button{button_service::ButtonId::kDown};
// The page that was open when the last turn was asked for.
std::atomic<uint32_t> s_turned_from{0};

void PollHeldButton(void*)
{
    if (!s_holding.load()) {
        return;
    }
    const button_service::ButtonId button = s_held_button.load();
    const bool reading =
        display_service::GetCurrentScreen() == display_service::ScreenId::kReader &&
        !overlay_runtime::IsInputCaptured();
    if (!reading || !button_service::IsPressed(button)) {
        s_holding.store(false);
        (void)esp_timer_stop(s_hold_timer);
        if (reading) {
            // Run the clean that was put off, if one is due.
            SyncPage();
        }
        return;
    }
    // At either end of the book no new page comes, so this waits for the release.
    const uint32_t page = book_service::GetReading().serial;
    if (page == s_turned_from.load() || page != display_service::ShownReaderPage()) {
        return;
    }
    TurnPage(button == button_service::ButtonId::kUp ? -1 : 1);
    // A hold sends no further button events, so keep the screen awake from here.
    InputCallbackDispatcher::GetInstance().Dispatch(
        []() { device_sleep_runtime::NotifyUserActivity(); });
}

void ShowMenuModal(Menu menu, epaper_ui::SelectModalState state)
{
    state.visible = true;
    s_menu.store(menu);
    const esp_err_t err = overlay_runtime::ShowSelectModal(state);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        s_menu.store(Menu::kNone);
        ESP_LOGW(kTag, "Show reader menu failed: %s", esp_err_to_name(err));
    }
}

// Lists the stretch of chapters that contains `selected`.
void ShowChapters(int selected)
{
    const book_service::Reading reading = book_service::GetReading();
    const int count = reading.chapters != nullptr ? reading.chapters->size() : 0;
    if (count == 0) {
        return;
    }
    selected = std::clamp(selected, 0, count - 1);
    s_first_chapter = selected - selected % kChaptersPerMenu;
    const int end = std::min(count, s_first_chapter + kChaptersPerMenu);

    epaper_ui::SelectModalState state = {};
    state.title_text = "Chapters";
    if (s_first_chapter > 0) {
        state.items.push_back({.label_text = "Earlier chapters..."});
    }
    state.selected_index = static_cast<int>(state.items.size()) + selected - s_first_chapter;
    for (int index = s_first_chapter; index < end; ++index) {
        state.items.push_back({.label_text = std::string((*reading.chapters)[index]),
                               .checked = index == reading.current_chapter});
    }
    if (end < count) {
        state.items.push_back({.label_text = "Later chapters..."});
    }
    ShowMenuModal(Menu::kChapters, std::move(state));
}

void ChooseChapter(int selected_index)
{
    const int chapter = s_first_chapter + selected_index - (s_first_chapter > 0 ? 1 : 0);
    if (chapter < s_first_chapter || chapter >= s_first_chapter + kChaptersPerMenu) {
        ShowChapters(chapter);
        return;
    }
    book_service::GoToChapter(chapter);
}

void ShowTextSizes()
{
    const int current = book_service::GetReading().text_size;
    epaper_ui::SelectModalState state = {};
    state.title_text = "Text size";
    state.selected_index = current;
    for (int index = 0; index < static_cast<int>(std::size(kTextSizeLabels)); ++index) {
        state.items.push_back({.label_text = kTextSizeLabels[index], .checked = index == current});
    }
    ShowMenuModal(Menu::kTextSize, std::move(state));
}

void ChooseMainMenuItem(int selected_index)
{
    switch (static_cast<MainMenuItem>(selected_index + (s_menu_has_chapters ? 0 : 1))) {
        case MainMenuItem::kChapters:
            ShowChapters(book_service::GetReading().current_chapter);
            break;
        case MainMenuItem::kTextSize:
            ShowTextSizes();
            break;
        case MainMenuItem::kBack:
            RequestBack();
            break;
    }
}

}  // namespace

void Init(book_service::EventHandler handler)
{
    // Portrait: the panel's long side is the page's height.
    const epaper_ui::UiRect area =
        epaper_ui::ReaderTextArea(WAVESHARE_EPD_HEIGHT, WAVESHARE_EPD_WIDTH);
    book_service::Init(handler, {area.width, area.height});

    const esp_timer_create_args_t timer = {
        .callback = &PollHeldButton,
        .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "reader_hold",
        .skip_unhandled_events = true,
    };
    const esp_err_t err = esp_timer_create(&timer, &s_hold_timer);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "Hold timer unavailable: %s", esp_err_to_name(err));
    }
}

void OpenBook(const std::string& file_name)
{
    if (file_name.empty()) {
        return;
    }
    s_opening.store(book_service::OpenBook(file_name) == ESP_OK);
}

bool ConsumeOpened()
{
    return s_opening.exchange(false);
}

bool IsOpening()
{
    return s_opening.load();
}

void Leave()
{
    s_opening.store(false);
    book_service::CloseBook();
}

esp_err_t UpdateDisplayState()
{
    const book_service::Reading reading = book_service::GetReading();
    epaper_ui::ReaderPageState state = {};
    if (reading.content != nullptr) {
        state.content = reading.content;
        state.position_text = s_recording.load()
                                  ? std::string("Recording")
                                  : "Page " + std::to_string(reading.page + 1) + " of " +
                                        std::to_string(reading.page_count);
        state.percent_text = std::to_string(reading.percent) + "%";
        state.page_serial = reading.serial;
    }
    return display_service::SetReaderPageState(state);
}

void SyncPage()
{
    if (display_service::GetCurrentScreen() != display_service::ScreenId::kReader) {
        (void)UpdateDisplayState();
        return;
    }
    // Text left over from earlier pages builds up, and a transition cleans it off when due.
    // While pages run past, that waits for the release so the flash doesn't break the run.
    (void)ui_refresh_runtime::Schedule(ui_refresh_runtime::SurfaceKey::kReaderPage,
                                       &UpdateDisplayState,
                                       s_holding.load()
                                           ? display_service::RefreshMode::kPartial
                                           : display_service::RefreshMode::kTransition);
}

void TurnPage(int delta)
{
    s_turned_from.store(book_service::GetReading().serial);
    book_service::TurnPage(delta);
}

void TurnPagesWhileHeld(button_service::ButtonId button)
{
    if (s_hold_timer == nullptr) {
        return;
    }
    s_held_button.store(button);
    s_holding.store(true);
    // Fails harmlessly if it is still running for the other direction.
    (void)esp_timer_start_periodic(s_hold_timer, kHoldPollUs);
}

void SetRecording(bool recording)
{
    if (s_recording.exchange(recording) == recording ||
        display_service::GetCurrentScreen() != display_service::ScreenId::kReader) {
        return;
    }
    (void)ui_refresh_runtime::Schedule(
        ui_refresh_runtime::SurfaceKey::kReaderPage, &UpdateDisplayState,
        display_service::RefreshRequest{
            .refresh_mode = display_service::RefreshMode::kPartial,
            .scope = display_service::RefreshScope::kRegion,
        });
}

void ShowMenu()
{
    const book_service::Reading reading = book_service::GetReading();
    s_menu_has_chapters = reading.chapters != nullptr && reading.chapters->size() > 0;
    epaper_ui::SelectModalState state = {};
    state.title_text = "Book menu";
    if (s_menu_has_chapters) {
        state.items.push_back({.label_text = "Chapters"});
    }
    state.items.push_back({.label_text = "Text size"});
    state.items.push_back({.label_text = "Back to Books"});
    ShowMenuModal(Menu::kMain, std::move(state));
}

bool HandleSelectModalSubmit(int selected_index)
{
    const Menu menu = s_menu.exchange(Menu::kNone);
    if (menu == Menu::kNone) {
        return false;
    }
    if (selected_index < 0) {
        return true;
    }
    switch (menu) {
        case Menu::kMain:
            ChooseMainMenuItem(selected_index);
            break;
        case Menu::kChapters:
            ChooseChapter(selected_index);
            break;
        case Menu::kTextSize:
            book_service::SetTextSize(selected_index);
            break;
        case Menu::kNone:
            break;
    }
    return true;
}

void ClearPendingSelectModal()
{
    s_menu.store(Menu::kNone);
}

void RequestBack()
{
    s_pending_back.store(true);
}

bool ConsumePendingBack()
{
    return s_pending_back.exchange(false);
}

}  // namespace reader_page_runtime
