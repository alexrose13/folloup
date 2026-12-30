#ifndef BOOKS_PAGE_RUNTIME_H_
#define BOOKS_PAGE_RUNTIME_H_

#include <string>

#include "app_interaction_target.h"
#include "books_page_interactions.h"
#include "display_service.h"
#include "esp_err.h"
#include "footer_runtime.h"
#include "page_action_result.h"

namespace books_page_runtime {

esp_err_t UpdateDisplayState();
esp_err_t UpdateDisplayStateAndRequestRefresh(
    display_service::RefreshMode refresh_mode = display_service::RefreshMode::kPartial);
esp_err_t UpdateDisplayStateAndRequestRefresh(
    const display_service::RefreshRequest& refresh_request);
page_actions::FocusMoveOutcome MoveFocus(int delta);
books_page_interactions::ActivateResult ActivateFocusedItem();

footer_runtime::ProjectionState BuildFooterProjectionState();
page_actions::FocusUpdateOutcome FocusFooterItem(footer_runtime::FooterFocusItem item);
void ResetFocus();
// Picks up a changed library, and repaints if this page is the one on screen.
esp_err_t SyncFromLibrary(bool request_refresh_if_active);

// File name of the focused book. Empty when focus isn't on a book.
std::string FocusedBookFile();

}  // namespace books_page_runtime

#endif  // BOOKS_PAGE_RUNTIME_H_
