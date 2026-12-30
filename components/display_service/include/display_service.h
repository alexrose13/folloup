#ifndef DISPLAY_SERVICE_H_
#define DISPLAY_SERVICE_H_

#include "epaper_ui/lock_screen.h"
#include "epaper_ui/global_footer.h"
#include "epaper_ui/keyboard.h"
#include "epaper_ui/settings_page.h"
#include "epaper_ui/settings_storage_page.h"
#include "epaper_ui/settings_todos_page.h"
#include "epaper_ui/settings_topics_page.h"
#include "epaper_ui/topics_browse_page.h"
#include "epaper_ui/books_page.h"
#include "epaper_ui/reader_page.h"
#include "epaper_ui/topic_entries_page.h"
#include "epaper_ui/card_modal.h"
#include "epaper_ui/select_modal.h"
#include "epaper_ui/dashboard_page.h"
#include "epaper_ui/status_bar.h"
#include "epaper_ui/time_page.h"
#include "epaper_ui/details_page.h"
#include "epaper_ui/follow_up_page.h"
#include "epaper_ui/notes_page.h"
#include "epaper_ui/onboarding_page.h"
#include "epaper_ui/sticky_note.h"
#include "epaper_ui/summarize_page.h"
#include "epaper_ui/todos_page.h"
#include "epaper_ui/toast.h"
#include "epaper_ui/wifi_page.h"
#include "esp_err.h"

namespace display_service {

enum class ScreenId {
    kHome,
    kSettings,
    kWifi,
    kTime,
    kSettingsStorage,
    kSettingsTodos,
    kSettingsTopics,
    kTopicsBrowse,
    kTopicEntries,
    kSummarize,
    kNotes,
    kTodos,
    kFollowUp,
    kDetails,
    kOnboarding,
    kLockScreen,
    kBooks,
    kReader,
};

// Declared weakest to strongest: MergeRefreshMode keeps the larger value.
enum class RefreshMode {
    // Moves only the pixels that changed, with no flash.
    kPartial,
    // A screen change. Same flash-free update as kPartial until enough of them have run
    // for contrast to fade, then a clean with a single flash. Use this for navigation,
    // lock/unlock and wake.
    kTransition,
    // Full-screen redraw on the panel's fast OTP waveform. Noticeably quicker than kFull
    // but clears accumulated ghosting less thoroughly, so kFull remains the right choice
    // for a thorough clean.
    kFast,
    // The slow factory waveform, which flashes many times over a few seconds. Reserved for
    // boot, shutdown, light-sleep entry and an explicit user request.
    kFull,
};

enum class RefreshScope {
    kScreen,
    kRegion,
};

struct RefreshRequest {
    RefreshMode refresh_mode = RefreshMode::kPartial;
    RefreshScope scope = RefreshScope::kScreen;
};

// The user's choice of how the screen refreshes. The first three change how often it cleans
// itself, not how fast one update runs. Values are persisted; do not renumber.
enum class RefreshProfile : uint8_t {
    kFast = 0,      // fewest flashes, most ghosting
    kBalanced = 1,  // default
    kCrisp = 2,     // cleans on every kTransition refresh
    // Quicker partial updates from a custom panel waveform. Cleans more often than kBalanced.
    kExperimental = 3,
};

enum class OverlayRefreshPolicy {
    // Rebuild the underlay from the current screen with a PARTIAL refresh. Used
    // for overlay show/move and for dismissing SMALL overlays (card modals,
    // toasts). Partial is enough here: the underlay is redrawn and the small
    // overlay region settles cleanly without a full flash.
    kRebuildUnderlay,
    // Rebuild the underlay as a kTransition refresh. Used only when dismissing a LARGE
    // overlay (keyboard, select list), which leaves more ghosting behind than a small
    // one, so it is a point where the periodic clean may run.
    // This is centrally decided in DetermineOverlayRefreshPolicy by overlay type,
    // and made authoritative (see MergeOverlayRefreshPolicy + the UI-refresh
    // promotion) so a page's own partial dismiss refresh cannot downgrade it.
    kRebuildUnderlayTransition,
    // Recomposite overlays over the cached underlay snapshot (partial). Used for
    // in-overlay updates that don't change which overlays are visible.
    kReuseUnderlaySnapshot,
};

// Coalescing helpers, shared by the in-task command queue (display_service) and the
// keyed UI-refresh queue (ui_refresh_runtime) so both merge identically.
RefreshMode MergeRefreshMode(RefreshMode lhs, RefreshMode rhs);
RefreshRequest MergeRefreshRequest(const RefreshRequest& lhs, const RefreshRequest& rhs);
OverlayRefreshPolicy MergeOverlayRefreshPolicy(OverlayRefreshPolicy lhs,
                                               OverlayRefreshPolicy rhs);

esp_err_t Init();
bool IsInitialized();
RefreshProfile GetRefreshProfile();
// Applies from the next refresh and persists to NVS. On a save error the profile still applies
// until restart.
esp_err_t SetRefreshProfile(RefreshProfile profile);
int PortraitWidth();
int PortraitHeight();
ScreenId GetCurrentScreen();
esp_err_t SetStatusBarState(const epaper_ui::StatusBarState& state);
esp_err_t SetGlobalFooterState(const epaper_ui::GlobalFooterState& state);
esp_err_t SetSettingsPageState(const epaper_ui::SettingsPageState& state);
esp_err_t SetSettingsStoragePageState(const epaper_ui::SettingsStoragePageState& state);
esp_err_t SetSettingsTodosPageState(const epaper_ui::SettingsTodosPageState& state);
esp_err_t SetSettingsTopicsPageState(const epaper_ui::SettingsTopicsPageState& state);
esp_err_t SetWifiPageState(const epaper_ui::WifiPageState& state);
esp_err_t SetTimePageState(const epaper_ui::TimePageState& state);
esp_err_t SetDashboardPageState(const epaper_ui::DashboardPageState& state);
esp_err_t SetTopicsBrowsePageState(const epaper_ui::TopicsBrowsePageState& state);
esp_err_t SetBooksPageState(const epaper_ui::BooksPageState& state);
esp_err_t SetReaderPageState(const epaper_ui::ReaderPageState& state);
esp_err_t SetTopicEntriesPageState(const epaper_ui::TopicEntriesPageState& state);
esp_err_t SetSummarizePageState(const epaper_ui::SummarizePageState& state);
esp_err_t SetNotesPageState(const epaper_ui::NotesPageState& state);
esp_err_t SetTodosPageState(const epaper_ui::TodosPageState& state);
esp_err_t SetFollowUpPageState(const epaper_ui::FollowUpPageState& state);
esp_err_t SetDetailsPageState(const epaper_ui::DetailsPageState& state);
esp_err_t SetOnboardingPageState(const epaper_ui::OnboardingPageState& state);
esp_err_t SetLockScreenState(const epaper_ui::LockScreenState& state);
esp_err_t SetKeyboardState(const epaper_ui::KeyboardState& state);
esp_err_t SetCardModalState(const epaper_ui::CardModalState& state);
esp_err_t SetSelectModalState(const epaper_ui::SelectModalState& state);
esp_err_t SetToastState(const epaper_ui::ToastState& state);
esp_err_t SetStickyNoteState(const epaper_ui::StickyNoteState& state);
// The optional `source` tag names what invoked the refresh; it is echoed in the
// "Display command requested" log to make refresh provenance traceable.
esp_err_t SetCurrentScreen(ScreenId screen,
                           RefreshMode refresh_mode = RefreshMode::kPartial,
                           const char* source = "?");
esp_err_t RequestOverlayRefresh(
    OverlayRefreshPolicy policy = OverlayRefreshPolicy::kRebuildUnderlay,
    const char* source = "?");
esp_err_t RequestRefreshCurrentScreen(
    const RefreshRequest& refresh_request, const char* source = "?");
esp_err_t RequestRefreshCurrentScreen(RefreshMode refresh_mode = RefreshMode::kPartial,
                                      const char* source = "?");
esp_err_t RefreshCurrentScreen(const RefreshRequest& refresh_request);
esp_err_t RefreshCurrentScreen(RefreshMode refresh_mode = RefreshMode::kPartial);
// Puts the panel to sleep with its image on the glass. With `unattended` (nobody is likely to be
// looking), it first runs the slow full waveform if the panel is due for one.
esp_err_t EnterDisplaySleep(bool unattended);
esp_err_t EnterLightSleep();
esp_err_t WakeDisplay();
// Wakes the panel directly into `screen`, in one refresh, instead of the panel's
// pre-sleep screen. Setting the current screen before waking (the way `SetCurrentScreen`
// does) would race against this call: the async display command queue and this direct,
// mutex-guarded wake path are two different subsystems, and there's no ordering
// guarantee between "queue a screen change" and "wake and refresh now" -- a losing race
// draws the pre-sleep screen first and the intended one a moment later as a second,
// redundant refresh. This does both atomically under the same lock.
esp_err_t WakeDisplayToScreen(ScreenId screen,
                              RefreshMode refresh_mode = RefreshMode::kTransition);
esp_err_t RecoverAfterLightSleep();
bool IsRefreshInProgress();
// `page_serial` of the last reader page the panel finished showing. Lets a held rocker wait for
// each page to be readable before it asks for the next.
uint32_t ShownReaderPage();

}  // namespace display_service

#endif  // DISPLAY_SERVICE_H_
