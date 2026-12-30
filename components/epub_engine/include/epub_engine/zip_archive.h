#ifndef EPUB_ENGINE_ZIP_ARCHIVE_H_
#define EPUB_ENGINE_ZIP_ARCHIVE_H_

#include <cstdint>
#include <functional>
#include <string_view>

#include "epub_engine/buffer.h"
#include "epub_engine/status.h"

namespace epub_engine {

// Reads exactly `length` bytes at `offset`; false on any failure.
using ReadAtFn = std::function<bool(uint32_t offset, void* out, size_t length)>;

struct ZipEntry {
    uint32_t header_offset = 0;
    uint32_t compressed_size = 0;
    uint32_t size = 0;
    uint16_t method = 0;
    uint16_t flags = 0;
};

// Read-only ZIP access. Holds only the central directory in memory.
class ZipArchive {
public:
    Status Open(ReadAtFn read_at, uint32_t file_size);
    bool Find(std::string_view name, ZipEntry* entry) const;
    // Fails with kTooLarge when the entry unpacks to more than max_size.
    Status Extract(const ZipEntry& entry, size_t max_size, Buffer* out) const;
    Status Extract(std::string_view name, size_t max_size, Buffer* out) const;

private:
    ReadAtFn read_at_ = {};
    uint32_t file_size_ = 0;
    Buffer directory_ = {};
};

}  // namespace epub_engine

#endif  // EPUB_ENGINE_ZIP_ARCHIVE_H_
