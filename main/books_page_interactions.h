#ifndef BOOKS_PAGE_INTERACTIONS_H_
#define BOOKS_PAGE_INTERACTIONS_H_

#include <cstdint>
#include <functional>

#include "page_action_result.h"
#include "books_page_coordinator.h"

namespace books_page_interactions {

enum class ActivateIntent : uint8_t {
    kNone = 0,
    kShowHome,
    // Opens the focused book.
    kOpenBook,
};

struct ActivateResult {
    ActivateIntent intent = ActivateIntent::kNone;
    bool handled = false;
    bool play_activate_cue = false;
};

using FocusMoveResult = page_actions::FocusMoveOutcome;

struct ActivateCallbacks {
    std::function<void()> show_home;
    std::function<void()> open_book;
};

ActivateResult HandlePrimaryActivate(const BooksPageCoordinator& coordinator);
void ApplyPrimaryActivateResult(const ActivateResult& result, const ActivateCallbacks& callbacks);
FocusMoveResult HandleMoveFocus(BooksPageCoordinator& coordinator, int delta);

}  // namespace books_page_interactions

#endif  // BOOKS_PAGE_INTERACTIONS_H_
