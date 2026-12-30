#include "books_page_coordinator.h"

#include <algorithm>
#include <string>

namespace {

using page_navigation::NavigationItemRole;

// Rows handed to the page on each side of the focused one, more than fit on screen. Building a
// label for every book in a large library would cost internal RAM for rows nobody can see.
constexpr int kRowsAround = 16;

}  // namespace

void BooksPageCoordinator::Show(int book_count)
{
    navigation_model_ = page_navigation::BuildBooksPageNavigationModel(book_count);
    focus_.Configure(navigation_model_.item_count, 0);
}

void BooksPageCoordinator::Sync(int book_count)
{
    // An empty list has focus on the footer; the first books to arrive take it over.
    const int index = navigation_model_.IndexOfRole(NavigationItemRole::kBooksPageRow) >= 0
                          ? focus_.index()
                          : 0;
    navigation_model_ = page_navigation::BuildBooksPageNavigationModel(book_count);
    focus_.Configure(navigation_model_.item_count, index);
}

bool BooksPageCoordinator::MoveFocus(int delta)
{
    return focus_.Move(delta);
}

bool BooksPageCoordinator::SetFocusIndex(int index)
{
    return focus_.SetIndex(index);
}

bool BooksPageCoordinator::IsRoleFocused(NavigationItemRole role) const
{
    return navigation_model_.IsRoleSelected(focus_.index(), role);
}

int BooksPageCoordinator::FocusedBookIndex() const
{
    const page_navigation::NavigationItemDescriptor* item = navigation_model_.ItemAt(focus_.index());
    if (item == nullptr || item->role != NavigationItemRole::kBooksPageRow) {
        return -1;
    }
    return item->item_index;
}

epaper_ui::BooksPageState BooksPageCoordinator::BuildState(
    const book_service::Library& library) const
{
    epaper_ui::BooksPageState state = {};
    const int count = library.titles.size();
    if (count == 0) {
        switch (library.state) {
            case book_service::LibraryState::kLoading:
                state.message_title = "Looking for books...";
                state.message_body = "The first time takes longer, about a second a book.";
                break;
            case book_service::LibraryState::kNoCard:
                state.message_title = "Can't read the SD card";
                state.message_body = "Check that the card is in place, then open Books again.";
                break;
            case book_service::LibraryState::kReady:
                state.message_title = "No books yet";
                state.message_body =
                    "Copy .epub files into the \"books\" folder on the SD card. To reach the card "
                    "from a computer, connect the USB cable and choose Settings > Storage > "
                    "Enable OTG.";
                break;
        }
        return state;
    }

    const int focused_index = FocusedBookIndex();
    const int center = std::max(focused_index, 0);
    const int first = std::max(0, center - kRowsAround);
    const int end = std::min(count, center + kRowsAround + 1);
    for (int index = first; index < end; ++index) {
        state.books_list.items.push_back({.label_text = std::string(library.titles[index])});
    }
    state.books_list.focused = focused_index >= 0;
    state.books_list.active = focused_index >= 0;
    state.books_list.selected_item_index =
        focused_index >= 0 ? focused_index - first : epaper_ui::kSelectListNoSelection;
    return state;
}
