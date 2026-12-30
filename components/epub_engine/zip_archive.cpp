#include "epub_engine/zip_archive.h"

#include <algorithm>
#include <cstring>

#include "inflate.h"

namespace epub_engine {
namespace {

constexpr uint32_t kEndSignature = 0x06054B50;
constexpr uint32_t kDirectorySignature = 0x02014B50;
constexpr uint32_t kLocalSignature = 0x04034B50;
constexpr size_t kEndSize = 22;
constexpr size_t kDirectoryEntrySize = 46;
constexpr size_t kLocalHeaderSize = 30;
constexpr size_t kMaxCommentSize = 0xFFFF;
constexpr size_t kMaxDirectorySize = 1024 * 1024;
constexpr uint16_t kFlagEncrypted = 1;
constexpr uint16_t kMethodStored = 0;
constexpr uint16_t kMethodDeflated = 8;

uint16_t Read16(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t Read32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

}  // namespace

Status ZipArchive::Open(ReadAtFn read_at, uint32_t file_size)
{
    read_at_ = std::move(read_at);
    file_size_ = file_size;
    directory_.Free();
    if (file_size < kEndSize) {
        return Status::kDamaged;
    }

    // Almost every archive has no comment, so try the last few bytes before the full range.
    for (const size_t comment_size : {size_t{0}, kMaxCommentSize}) {
        const uint32_t tail_size =
            static_cast<uint32_t>(std::min<size_t>(file_size, kEndSize + comment_size));
        const uint32_t tail_offset = file_size - tail_size;
        Buffer tail;
        if (!tail.Allocate(tail_size)) {
            return Status::kTooLarge;
        }
        if (!read_at_(tail_offset, tail.data(), tail_size)) {
            return Status::kIoError;
        }
        for (size_t pos = tail_size - kEndSize + 1; pos-- > 0;) {
            const uint8_t* end = tail.data() + pos;
            if (Read32(end) != kEndSignature) {
                continue;
            }
            const uint32_t size = Read32(end + 12);
            const uint32_t offset = Read32(end + 16);
            if (size == 0 || offset > file_size || size > file_size - offset) {
                continue;
            }
            if (size > kMaxDirectorySize || !directory_.Allocate(size)) {
                return Status::kTooLarge;
            }
            return read_at_(offset, directory_.data(), size) ? Status::kOk : Status::kIoError;
        }
    }
    return Status::kDamaged;
}

bool ZipArchive::Find(std::string_view name, ZipEntry* entry) const
{
    size_t pos = 0;
    while (pos + kDirectoryEntrySize <= directory_.size()) {
        const uint8_t* p = directory_.data() + pos;
        if (Read32(p) != kDirectorySignature) {
            return false;
        }
        const size_t name_size = Read16(p + 28);
        const size_t next =
            pos + kDirectoryEntrySize + name_size + Read16(p + 30) + Read16(p + 32);
        if (pos + kDirectoryEntrySize + name_size > directory_.size()) {
            return false;
        }
        if (name_size == name.size() &&
            std::memcmp(p + kDirectoryEntrySize, name.data(), name_size) == 0) {
            entry->flags = Read16(p + 8);
            entry->method = Read16(p + 10);
            entry->compressed_size = Read32(p + 20);
            entry->size = Read32(p + 24);
            entry->header_offset = Read32(p + 42);
            return true;
        }
        pos = next;
    }
    return false;
}

Status ZipArchive::Extract(const ZipEntry& entry, size_t max_size, Buffer* out) const
{
    if ((entry.flags & kFlagEncrypted) != 0) {
        return Status::kCopyProtected;
    }
    if (entry.size > max_size || entry.compressed_size > max_size) {
        return Status::kTooLarge;
    }
    if (entry.header_offset > file_size_ || file_size_ - entry.header_offset < kLocalHeaderSize) {
        return Status::kDamaged;
    }
    uint8_t header[kLocalHeaderSize];
    if (!read_at_(entry.header_offset, header, sizeof(header))) {
        return Status::kIoError;
    }
    if (Read32(header) != kLocalSignature) {
        return Status::kDamaged;
    }
    const uint64_t data_offset = static_cast<uint64_t>(entry.header_offset) + kLocalHeaderSize +
                                 Read16(header + 26) + Read16(header + 28);
    if (data_offset + entry.compressed_size > file_size_) {
        return Status::kDamaged;
    }

    Buffer packed;
    if (!packed.Allocate(entry.compressed_size)) {
        return Status::kTooLarge;
    }
    if (entry.compressed_size > 0 &&
        !read_at_(static_cast<uint32_t>(data_offset), packed.data(), entry.compressed_size)) {
        return Status::kIoError;
    }
    if (entry.method == kMethodStored) {
        if (entry.size != entry.compressed_size) {
            return Status::kDamaged;
        }
        *out = std::move(packed);
        return Status::kOk;
    }
    if (entry.method != kMethodDeflated) {
        return Status::kDamaged;
    }
    if (!out->Allocate(entry.size)) {
        return Status::kTooLarge;
    }
    return Inflate(packed.data(), packed.size(), out->data(), out->size()) ? Status::kOk
                                                                           : Status::kDamaged;
}

Status ZipArchive::Extract(std::string_view name, size_t max_size, Buffer* out) const
{
    ZipEntry entry = {};
    return Find(name, &entry) ? Extract(entry, max_size, out) : Status::kNotFound;
}

}  // namespace epub_engine
