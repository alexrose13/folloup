#include "book_storage.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "book_service.h"
#include "esp_heap_caps.h"
#include "storage_service.h"

namespace book_service::storage {
namespace {

constexpr const char* kNotesFolder = "/.folloup";
constexpr const char* kDraftSuffix = ".tmp";
constexpr size_t kSectorSize = 512;
constexpr size_t kTransferSize = 16 * kSectorSize;
// Longest stretch read in one hold of the card lock, about 10 ms, so a recording in progress
// never waits long to write.
constexpr size_t kMaxLockedRead = 64 * 1024;
constexpr size_t kMaxNoteSize = 128 * 1024;

uint8_t* s_transfer = nullptr;

// ESP_FAIL makes storage_service remount the card and try once more; a missing file or a full card
// is not worth that.
esp_err_t ErrorFromErrno()
{
    switch (errno) {
        case ENOENT:
            return ESP_ERR_NOT_FOUND;
        case ENOSPC:
            return ESP_ERR_NO_MEM;
        default:
            return ESP_FAIL;
    }
}

std::string BooksPath(const char* mount_point)
{
    return std::string(mount_point) + "/" + kBooksFolderName;
}

// The notes folder itself when `name` is empty.
std::string NotePath(const std::string& books_path, std::string_view name)
{
    std::string path = books_path + kNotesFolder;
    return name.empty() ? path : (path += '/').append(name);
}

class File {
public:
    File(const std::string& path, int flags) : fd_(open(path.c_str(), flags, 0666)) {}
    ~File()
    {
        if (fd_ >= 0) {
            close(fd_);
        }
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    bool is_open() const { return fd_ >= 0; }
    int fd() const { return fd_; }
    bool Close()
    {
        const int fd = fd_;
        fd_ = -1;
        return close(fd) == 0;
    }

private:
    int fd_;
};

// Goes through the transfer buffer, keeping whole sectors aligned in it: the card driver can't
// transfer into PSRAM and falls back to one sector at a time for anything it can't use directly.
esp_err_t ReadRange(int fd, uint32_t offset, uint8_t* out, size_t length)
{
    if (lseek(fd, static_cast<off_t>(offset), SEEK_SET) < 0) {
        return ErrorFromErrno();
    }
    while (length > 0) {
        const size_t lead = offset % kSectorSize;
        const size_t count = std::min(length, kTransferSize - lead);
        const ssize_t got = read(fd, s_transfer + lead, count);
        if (got < 0) {
            return ErrorFromErrno();
        }
        if (got == 0) {
            return ESP_ERR_INVALID_SIZE;
        }
        std::memcpy(out, s_transfer + lead, static_cast<size_t>(got));
        out += got;
        offset += static_cast<uint32_t>(got);
        length -= static_cast<size_t>(got);
    }
    return ESP_OK;
}

template <typename Work>
esp_err_t WithCard(Work work)
{
    return storage_service::RunStreamIo(
        [](const char* mount_point, void* context) {
            return (*static_cast<Work*>(context))(mount_point);
        },
        &work);
}

bool IsBookName(const char* name)
{
    // macOS leaves "._name" companions beside the files it copies. ".epu" is how a file shows up
    // when its name can't be represented and the short form is listed instead.
    const char* extension = std::strrchr(name, '.');
    return name[0] != '.' && extension != nullptr &&
           (strcasecmp(extension, ".epub") == 0 || strcasecmp(extension, ".epu") == 0);
}

}  // namespace

bool AllocateTransferBuffer()
{
    if (s_transfer == nullptr) {
        s_transfer = static_cast<uint8_t*>(
            heap_caps_malloc(kTransferSize, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    }
    return s_transfer != nullptr;
}

esp_err_t ListBooks(size_t max_count, std::vector<BookFile>* files)
{
    return WithCard([&](const char* mount_point) -> esp_err_t {
        files->clear();
        const std::string folder = BooksPath(mount_point);
        (void)mkdir(folder.c_str(), 0777);
        DIR* dir = opendir(folder.c_str());
        if (dir == nullptr) {
            return ErrorFromErrno();
        }
        while (files->size() < max_count) {
            const dirent* entry = readdir(dir);
            if (entry == nullptr) {
                break;
            }
            struct stat info = {};
            if (IsBookName(entry->d_name) &&
                stat((folder + "/" + entry->d_name).c_str(), &info) == 0 &&
                S_ISREG(info.st_mode)) {
                files->push_back({entry->d_name, static_cast<uint32_t>(info.st_size)});
            }
        }
        closedir(dir);
        return ESP_OK;
    });
}

esp_err_t OpenForReading(std::string_view name, epub_engine::ReadAtFn* read_at, uint32_t* size)
{
    const auto path = std::make_shared<const std::string>("/" + std::string(name));
    const esp_err_t err = WithCard([&](const char* mount_point) -> esp_err_t {
        struct stat info = {};
        if (stat((BooksPath(mount_point) + *path).c_str(), &info) != 0) {
            return ErrorFromErrno();
        }
        *size = static_cast<uint32_t>(info.st_size);
        return ESP_OK;
    });
    if (err != ESP_OK) {
        return err;
    }
    *read_at = [path](uint32_t offset, void* out, size_t length) {
        auto* target = static_cast<uint8_t*>(out);
        while (length > 0) {
            const size_t count = std::min(length, kMaxLockedRead);
            const esp_err_t read_err = WithCard([&](const char* mount_point) -> esp_err_t {
                const File file(BooksPath(mount_point) + *path, O_RDONLY);
                return file.is_open() ? ReadRange(file.fd(), offset, target, count)
                                      : ErrorFromErrno();
            });
            if (read_err != ESP_OK) {
                return false;
            }
            target += count;
            offset += static_cast<uint32_t>(count);
            length -= count;
        }
        return true;
    };
    return ESP_OK;
}

std::string ReadNote(std::string_view name)
{
    std::string text;
    const esp_err_t err = WithCard([&](const char* mount_point) -> esp_err_t {
        const std::string path = NotePath(BooksPath(mount_point), name);
        struct stat info = {};
        // Power lost between WriteNote's last two steps leaves only the finished draft.
        const std::string existing = stat(path.c_str(), &info) == 0 ? path : path + kDraftSuffix;
        if (stat(existing.c_str(), &info) != 0) {
            return ErrorFromErrno();
        }
        const File file(existing, O_RDONLY);
        if (!file.is_open()) {
            return ErrorFromErrno();
        }
        text.resize(std::min(static_cast<size_t>(info.st_size), kMaxNoteSize));
        return ReadRange(file.fd(), 0, reinterpret_cast<uint8_t*>(text.data()), text.size());
    });
    return err == ESP_OK ? text : std::string();
}

esp_err_t WriteNote(std::string_view name, std::string_view text)
{
    return WithCard([&](const char* mount_point) -> esp_err_t {
        const std::string books = BooksPath(mount_point);
        (void)mkdir(books.c_str(), 0777);
        (void)mkdir(NotePath(books, "").c_str(), 0777);
        const std::string path = NotePath(books, name);
        const std::string draft = path + kDraftSuffix;
        {
            File file(draft, O_WRONLY | O_CREAT | O_TRUNC);
            if (!file.is_open()) {
                return ErrorFromErrno();
            }
            for (size_t done = 0; done < text.size();) {
                const size_t count = std::min(text.size() - done, kTransferSize);
                std::memcpy(s_transfer, text.data() + done, count);
                if (write(file.fd(), s_transfer, count) != static_cast<ssize_t>(count)) {
                    return ErrorFromErrno();
                }
                done += count;
            }
            if (!file.Close()) {
                return ErrorFromErrno();
            }
        }
        // FAT can't rename over an existing file.
        (void)unlink(path.c_str());
        return rename(draft.c_str(), path.c_str()) == 0 ? ESP_OK : ErrorFromErrno();
    });
}

}  // namespace book_service::storage
