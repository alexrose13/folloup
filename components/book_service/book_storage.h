#ifndef BOOK_SERVICE_BOOK_STORAGE_H_
#define BOOK_SERVICE_BOOK_STORAGE_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "epub_engine/zip_archive.h"
#include "esp_err.h"

// Card access for the book service. Every call locks the card only for its own duration and
// closes what it opens, so recording can carry on while a book loads.
namespace book_service::storage {

struct BookFile {
    std::string name = {};
    uint32_t size = 0;
};

// Internal memory the card can transfer to directly. Must succeed before OpenForReading().
bool AllocateTransferBuffer();

// Creates the books folder if it is missing.
esp_err_t ListBooks(size_t max_count, std::vector<BookFile>* files);
// The returned function reads the file a piece at a time and may be used from one task only.
esp_err_t OpenForReading(std::string_view name, epub_engine::ReadAtFn* read_at, uint32_t* size);

// Small text files the service keeps for itself, in a hidden folder inside the books folder.
// Empty when the file does not exist.
std::string ReadNote(std::string_view name);
esp_err_t WriteNote(std::string_view name, std::string_view text);

}  // namespace book_service::storage

#endif  // BOOK_SERVICE_BOOK_STORAGE_H_
