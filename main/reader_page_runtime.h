#ifndef READER_PAGE_RUNTIME_H_
#define READER_PAGE_RUNTIME_H_

#include <string>

#include "book_service.h"
#include "button_service.h"
#include "esp_err.h"

// The open book's page and its menu. Unlike the other pages there is nothing to move focus
// between: the rocker turns pages, its press opens the menu and Record goes back to Books.
namespace reader_page_runtime {

// Hands the page's dimensions and the event handler to book_service.
void Init(book_service::EventHandler handler);

// Starts opening a book. The screen changes once its page is ready (see ConsumeOpened).
void OpenBook(const std::string& file_name);
// True once, when the book asked for last has finished opening and is still wanted.
bool ConsumeOpened();
bool IsOpening();
// Closes the book, or stops waiting for one that is still opening.
void Leave();

esp_err_t UpdateDisplayState();
// Shows the page book_service now has, if the reader is on screen.
void SyncPage();
void TurnPage(int delta);
// Keeps turning pages, each once the last is on the panel, until UP or DOWN is let go.
void TurnPagesWhileHeld(button_service::ButtonId button);
// Shown on the page because the footer's microphone isn't there to show it.
void SetRecording(bool recording);

void ShowMenu();
// Returns true if one of the reader's menus was the open select modal.
bool HandleSelectModalSubmit(int selected_index);
void ClearPendingSelectModal();

void RequestBack();
bool ConsumePendingBack();

}  // namespace reader_page_runtime

#endif  // READER_PAGE_RUNTIME_H_
