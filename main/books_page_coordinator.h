#ifndef BOOKS_PAGE_COORDINATOR_H_
#define BOOKS_PAGE_COORDINATOR_H_

#include "book_service.h"
#include "epaper_ui/books_page.h"
#include "page_navigation/navigation_model.h"
#include "page_navigation/roving_focus.h"

// Flat list of the books on the card, one focus item per row. Picking one opens the reader.
class BooksPageCoordinator {
public:
    void Show(int book_count);
    void Sync(int book_count);
    bool MoveFocus(int delta);
    bool SetFocusIndex(int index);
    bool IsRoleFocused(page_navigation::NavigationItemRole role) const;
    // Index into the library, or -1 when focus isn't on a book.
    int FocusedBookIndex() const;

    epaper_ui::BooksPageState BuildState(const book_service::Library& library) const;

    const page_navigation::NavigationModel& navigation_model() const { return navigation_model_; }
    const page_navigation::RovingFocus& focus() const { return focus_; }

private:
    page_navigation::NavigationModel navigation_model_ =
        page_navigation::BuildBooksPageNavigationModel(0);
    page_navigation::RovingFocus focus_{navigation_model_.item_count, 0};
};

#endif  // BOOKS_PAGE_COORDINATOR_H_
