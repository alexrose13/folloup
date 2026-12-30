#include "book_service.h"

#include <algorithm>
#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <numeric>
#include <optional>
#include <strings.h>
#include <utility>

#include "book_storage.h"
#include "book_text/book_font.h"
#include "book_text/utf8.h"
#include "epub_engine/reading_session.h"
#include "esp_log.h"
#include "followup_stack_monitor.h"
#include "followup_task_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "storage_service.h"

namespace book_service {
namespace {

using epub_engine::Status;

constexpr const char* kTag = "BookService";
constexpr uint32_t kTaskStackBytes = 8192;
constexpr size_t kMaxBooks = 200;
constexpr size_t kMaxTitleLength = 80;
// Long enough that leafing through pages writes to the card once, not once a page.
constexpr TickType_t kSaveDelay = pdMS_TO_TICKS(3000);
constexpr int kDefaultTextSize = 1;
constexpr const char* kTitlesNote = "titles.txt";
constexpr const char* kSettingsNote = "settings.txt";

// What callers have asked for and the task has not picked up yet.
struct Requests {
    bool refresh_library = false;
    bool close_book = false;
    bool save = false;
    std::optional<std::string> open_file = std::nullopt;
    std::optional<int> chapter = std::nullopt;
    std::optional<int> text_size = std::nullopt;
    int turn = 0;
};

std::mutex s_mutex;  // guards everything down to the blank line
EventHandler s_handler = nullptr;
PageArea s_page_area = {};
TaskHandle_t s_task = nullptr;
Requests s_requests = {};
std::shared_ptr<const Library> s_library = std::make_shared<Library>();
Reading s_reading = {};
uint32_t s_page_serial = 0;  // books task only

// Owned by the task.
struct OpenedBook {
    epub_engine::ReadingSession session = {};
    std::string file_name = {};
    std::string position_note = {};
    std::shared_ptr<const TitleList> chapters = nullptr;
};
std::unique_ptr<OpenedBook> s_book;
bool s_settings_loaded = false;
int s_text_size = kDefaultTextSize;
std::string s_last_file;
// The last read book goes first. Resorting right after opening it, unseen, saves a redraw later.
bool s_library_order_stale = false;
bool s_position_unsaved = false;
bool s_settings_unsaved = false;

void Notify(Event event)
{
    EventHandler handler = nullptr;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        handler = s_handler;
    }
    if (handler != nullptr) {
        handler(event);
    }
}

void PublishLibrary(Library library)
{
    auto published = std::make_shared<const Library>(std::move(library));
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_library->state == published->state && s_library->titles == published->titles &&
            s_library->file_names == published->file_names) {
            return;
        }
        s_library = std::move(published);
    }
    Notify(Event::kLibraryChanged);
}

std::string DisplayTitle(std::string_view title, std::string_view file_name)
{
    std::string text = book_text::FoldToAscii(title);
    if (text.empty()) {
        text = book_text::FoldToAscii(file_name.substr(0, file_name.rfind('.')));
    }
    if (text.size() > kMaxTitleLength) {
        text.resize(kMaxTitleLength);
    }
    return text;
}

// Splits off the text up to `separator`, or all of it.
std::string_view TakeField(std::string_view* text, char separator)
{
    const size_t end = std::min(text->find(separator), text->size());
    const std::string_view field = text->substr(0, end);
    text->remove_prefix(std::min(end + 1, text->size()));
    return field;
}

void LoadSettings()
{
    if (s_settings_loaded) {
        return;
    }
    // Line 1 is the text size, line 2 the file last read.
    const std::string note = storage::ReadNote(kSettingsNote);
    std::string_view rest = note;
    const std::string size(TakeField(&rest, '\n'));
    if (!size.empty()) {
        s_text_size = std::clamp(std::atoi(size.c_str()), 0, book_text::kBookFontSizeCount - 1);
    }
    s_last_file = TakeField(&rest, '\n');
    s_settings_loaded = true;
}

void Save()
{
    if (s_position_unsaved && s_book != nullptr) {
        const epub_engine::Position at = s_book->session.position();
        char text[32];
        std::snprintf(text, sizeof(text), "%d %" PRIu32 "\n", at.section, at.offset);
        const esp_err_t err = storage::WriteNote(s_book->position_note, text);
        if (err != ESP_OK) {
            ESP_LOGW(kTag, "Saving the reading position failed: %s", esp_err_to_name(err));
        }
    }
    s_position_unsaved = false;
    if (s_settings_unsaved) {
        const esp_err_t err = storage::WriteNote(
            kSettingsNote, std::to_string(s_text_size) + "\n" + s_last_file + "\n");
        if (err != ESP_OK) {
            ESP_LOGW(kTag, "Saving the reader settings failed: %s", esp_err_to_name(err));
        }
    }
    s_settings_unsaved = false;
}

// Titles come from inside each book, which is slow, so they are kept in a note between visits:
// one "size<TAB>file name<TAB>title" line per book.
void ScanLibrary()
{
    s_library_order_stale = false;
    std::vector<storage::BookFile> files;
    const esp_err_t err = storage::ListBooks(kMaxBooks, &files);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "Listing books failed: %s", esp_err_to_name(err));
        PublishLibrary({.state = LibraryState::kNoCard});
        return;
    }
    LoadSettings();

    const std::string note = storage::ReadNote(kTitlesNote);
    std::vector<std::string> titles(files.size());
    std::vector<bool> known(files.size(), false);
    size_t kept = 0;
    size_t noted = 0;
    for (std::string_view rest = note; !rest.empty(); ++noted) {
        std::string_view line = TakeField(&rest, '\n');
        const std::string_view size = TakeField(&line, '\t');
        const std::string_view name = TakeField(&line, '\t');
        for (size_t index = 0; index < files.size(); ++index) {
            if (!known[index] && files[index].name == name &&
                std::to_string(files[index].size) == size) {
                titles[index] = line;
                known[index] = true;
                ++kept;
                break;
            }
        }
    }

    bool complete = true;
    for (size_t index = 0; index < files.size(); ++index) {
        if (known[index]) {
            continue;
        }
        epub_engine::ReadAtFn read_at;
        uint32_t size = 0;
        std::string title;
        if (storage::OpenForReading(files[index].name, &read_at, &size) != ESP_OK ||
            epub_engine::Book::ReadTitle(read_at, size, &title) == Status::kIoError) {
            complete = false;  // Listed by file name now, and read again next time.
            title.clear();
        }
        titles[index] = DisplayTitle(title, files[index].name);
    }

    std::vector<size_t> order(files.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const bool a_last_read = files[a].name == s_last_file;
        const bool b_last_read = files[b].name == s_last_file;
        if (a_last_read != b_last_read) {
            return a_last_read;
        }
        const int compared = strcasecmp(titles[a].c_str(), titles[b].c_str());
        return compared != 0 ? compared < 0 : files[a].name < files[b].name;
    });
    Library library = {.state = LibraryState::kReady};
    std::string new_note;
    for (const size_t index : order) {
        library.titles.Add(titles[index]);
        library.file_names.Add(files[index].name);
        new_note += std::to_string(files[index].size) + "\t" + files[index].name + "\t" +
                    titles[index] + "\n";
    }
    ESP_LOGI(kTag, "Library: books=%u newly_read=%u", static_cast<unsigned>(files.size()),
             static_cast<unsigned>(files.size() - kept));
    PublishLibrary(std::move(library));

    if (complete && (kept != files.size() || noted != kept)) {
        const esp_err_t save_err = storage::WriteNote(kTitlesNote, new_note);
        if (save_err != ESP_OK) {
            ESP_LOGW(kTag, "Saving book titles failed: %s", esp_err_to_name(save_err));
        }
    }
}

// Hashes the name because it can be longer than a file name plus our suffix may be.
std::string PositionNoteName(std::string_view file_name)
{
    uint32_t hash = 2166136261u;
    for (const char c : file_name) {
        hash = (hash ^ static_cast<uint8_t>(c)) * 16777619u;
    }
    char name[24];
    std::snprintf(name, sizeof(name), "%08" PRIx32 ".txt", hash);
    return name;
}

Event FailureEvent(Status status)
{
    switch (status) {
        case Status::kIoError:
            return Event::kCardError;
        case Status::kCopyProtected:
            return Event::kBookCopyProtected;
        case Status::kNotFound:
            return Event::kBookHasNoText;
        default:
            return Event::kBookDamaged;
    }
}

void PublishPage(Event event)
{
    const epub_engine::ReadingSession& session = s_book->session;
    Reading reading = {
        .content = std::make_shared<const book_text::PageContent>(session.BuildCurrentPage()),
        .chapters = s_book->chapters,
        .current_chapter = session.CurrentContents(),
        .page = session.page(),
        .page_count = session.page_count(),
        .percent = session.percent(),
        .text_size = session.size_index(),
        .serial = ++s_page_serial,
    };
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        // Closed, or another book chosen, while this one was loading.
        if (s_requests.close_book || s_requests.open_file.has_value()) {
            return;
        }
        s_reading = std::move(reading);
    }
    Notify(event);
}

void Close()
{
    Save();
    s_book.reset();
    std::lock_guard<std::mutex> lock(s_mutex);
    s_reading = {};
}

void Open(std::string file_name)
{
    Close();
    LoadSettings();
    epub_engine::ReadAtFn read_at;
    uint32_t size = 0;
    if (storage::OpenForReading(file_name, &read_at, &size) != ESP_OK) {
        Notify(Event::kCardError);
        return;
    }
    auto book = std::make_unique<OpenedBook>();
    book->position_note = PositionNoteName(file_name);
    epub_engine::Position start = {};
    (void)std::sscanf(storage::ReadNote(book->position_note).c_str(), "%d %" SCNu32,
                      &start.section, &start.offset);
    PageArea area = {};
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        area = s_page_area;
    }
    const Status status = book->session.Open(
        read_at, size, {area.width, area.height, s_text_size}, start);
    if (status != Status::kOk) {
        ESP_LOGW(kTag, "Book did not open: status=%d", static_cast<int>(status));
        Notify(FailureEvent(status));
        return;
    }

    auto chapters = std::make_shared<TitleList>();
    const epub_engine::Book& contents = book->session.book();
    for (const epub_engine::Book::ContentsEntry& entry : contents.contents()) {
        chapters->Add(std::string(static_cast<size_t>(entry.depth) * 2, ' ') +
                      DisplayTitle(contents.ContentsTitle(entry), "Untitled"));
    }
    ESP_LOGI(kTag, "Book open: sections=%d contents=%d", contents.section_count(),
             chapters->size());
    book->chapters = std::move(chapters);
    if (s_last_file != file_name) {
        s_last_file = file_name;
        s_settings_unsaved = true;
        s_library_order_stale = true;
    }
    book->file_name = std::move(file_name);
    s_book = std::move(book);
    PublishPage(Event::kBookOpened);
}

void Navigate(const Requests& requests)
{
    epub_engine::ReadingSession& session = s_book->session;
    const epub_engine::Position before = session.position();
    Status status = Status::kOk;
    bool resized = false;
    if (requests.text_size.has_value() && *requests.text_size != s_text_size) {
        s_text_size = *requests.text_size;
        session.SetSize(s_text_size);
        s_settings_unsaved = true;
        resized = true;
    }
    if (requests.chapter.has_value()) {
        status = session.GoToContents(*requests.chapter);
    }
    if (status == Status::kOk && requests.turn != 0) {
        status = session.Turn(requests.turn);
    }
    const epub_engine::Position after = session.position();
    const bool moved = after.section != before.section || after.offset != before.offset;
    if (moved || resized) {
        s_position_unsaved = true;
        PublishPage(Event::kPageChanged);
    }
    if (status != Status::kOk) {
        Notify(FailureEvent(status));
    }
}

void Task(void*)
{
    static std::atomic<uint32_t> s_lowest_free_stack{UINT32_MAX};
    while (true) {
        const bool unsaved = s_position_unsaved || s_settings_unsaved;
        const bool woken = ulTaskNotifyTake(pdTRUE, unsaved ? kSaveDelay : portMAX_DELAY) != 0;
        Requests requests = {};
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            requests = std::exchange(s_requests, {});
        }
        if (!woken || requests.save) {
            Save();
        }
        if (requests.close_book) {
            Close();
        }
        if (requests.open_file.has_value()) {
            Open(std::move(*requests.open_file));
        }
        if (s_book != nullptr) {
            Navigate(requests);
        }
        if (requests.refresh_library || s_library_order_stale) {
            ScanLibrary();
        }
        followup_task_config::LogStackLowWater(&s_lowest_free_stack);
    }
}

template <typename Change>
void Request(Change change)
{
    TaskHandle_t task = nullptr;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_task == nullptr) {
            return;
        }
        change(s_requests);
        task = s_task;
    }
    xTaskNotifyGive(task);
}

esp_err_t StartTask()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_task != nullptr) {
        return ESP_OK;
    }
    if (!storage::AllocateTransferBuffer() ||
        xTaskCreatePinnedToCore(Task, "books", kTaskStackBytes, nullptr,
                                followup_task_config::kPriorityBooks, &s_task,
                                followup_task_config::kAppCore) != pdPASS) {
        s_task = nullptr;
        ESP_LOGE(kTag, "Not enough internal memory to start the reader");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

}  // namespace

void Init(EventHandler handler, PageArea page_area)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    s_handler = handler;
    s_page_area = page_area;
}

esp_err_t RefreshLibrary()
{
    const esp_err_t err = StartTask();
    if (err == ESP_OK) {
        Request([](Requests& requests) { requests.refresh_library = true; });
    }
    return err;
}

std::shared_ptr<const Library> GetLibrary()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_library;
}

esp_err_t OpenBook(std::string_view file_name)
{
    const esp_err_t err = StartTask();
    if (err == ESP_OK) {
        Request([&](Requests& requests) {
            requests.open_file = std::string(file_name);
            requests.chapter.reset();
            requests.turn = 0;
        });
    }
    return err;
}

void CloseBook()
{
    Request([](Requests& requests) {
        requests.close_book = true;
        requests.open_file.reset();
        requests.chapter.reset();
        requests.turn = 0;
    });
}

void TurnPage(int delta)
{
    Request([&](Requests& requests) { requests.turn += delta; });
}

void GoToChapter(int index)
{
    Request([&](Requests& requests) {
        requests.chapter = index;
        requests.turn = 0;
    });
}

void SetTextSize(int size_index)
{
    Request([&](Requests& requests) {
        requests.text_size = std::clamp(size_index, 0, book_text::kBookFontSizeCount - 1);
    });
}

Reading GetReading()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_reading;
}

void SaveSoon()
{
    Request([](Requests& requests) { requests.save = true; });
}

}  // namespace book_service
